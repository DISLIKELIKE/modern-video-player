#pragma once

// D3D11 renderer internals (device probing, diagnostics, colour/HDR helpers); private to the d3d11_*.cpp files.
#include "render/d3d11_video_renderer.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <cstring>
#include <iomanip>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if __has_include(<SDL2/SDL.h>)
#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>
#elif __has_include(<SDL.h>)
#include <SDL.h>
#include <SDL_syswm.h>
#else
#error "SDL2 headers not found"
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <d3d11.h>
#include <d3d11_1.h>
#include <d3d11_3.h>
#include <d3d11_4.h>
#include <d2d1_1.h>
#include <d2d1helper.h>
#include <d3dcompiler.h>
#include <dwrite.h>
#include <dwrite_1.h>
#include <dxgi1_2.h>
#include <dxgi1_4.h>
#include <dxgi1_5.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

extern "C" {
#include <libavutil/hwcontext_d3d11va.h>
#include <libavutil/mastering_display_metadata.h>
#include <libavutil/pixdesc.h>
}

#include "logger.h"
#include "platform/env.h"
#include "platform/sdl_subsystem.h"
#include "subtitle/subtitle_font_registry.h"
#include "renderer_common.h"
#include "d2d_subtitle_geometry.h"
#include "dxgi_helpers.h"
#include "d2d_subtitle_painter.h"

namespace vp::render {

using namespace detail;
using Microsoft::WRL::ComPtr;

namespace d3d11_detail {

constexpr int kControlPanelInset = 8;
constexpr int kControlPanelHeight = 44;
constexpr int kControlPadding = 10;
constexpr int kControlGap = 14;
constexpr int kMinProgressBarWidth = 80;
constexpr float kSubtitleShadowOffset = 2.0f;

inline const char* dxgiFormatName(DXGI_FORMAT format) {
    switch (format) {
    case DXGI_FORMAT_NV12:
        return "NV12";
    case DXGI_FORMAT_P010:
        return "P010";
    case DXGI_FORMAT_P016:
        return "P016";
    case DXGI_FORMAT_B8G8R8A8_UNORM:
        return "B8G8R8A8_UNORM";
    case DXGI_FORMAT_R10G10B10A2_UNORM:
        return "R10G10B10A2_UNORM";
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
        return "R16G16B16A16_FLOAT";
    default:
        return "UNKNOWN";
    }
}

inline const char* featureLevelName(D3D_FEATURE_LEVEL level) {
    switch (level) {
    case D3D_FEATURE_LEVEL_11_1:
        return "11_1";
    case D3D_FEATURE_LEVEL_11_0:
        return "11_0";
    case D3D_FEATURE_LEVEL_10_1:
        return "10_1";
    case D3D_FEATURE_LEVEL_10_0:
        return "10_0";
    default:
        return "unknown";
    }
}

inline const char* swapEffectName(DXGI_SWAP_EFFECT effect) {
    switch (effect) {
    case DXGI_SWAP_EFFECT_DISCARD:
        return "DISCARD";
    case DXGI_SWAP_EFFECT_SEQUENTIAL:
        return "SEQUENTIAL";
    case DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL:
        return "FLIP_SEQUENTIAL";
    case DXGI_SWAP_EFFECT_FLIP_DISCARD:
        return "FLIP_DISCARD";
    default:
        return "UNKNOWN";
    }
}

inline const char* alphaModeName(DXGI_ALPHA_MODE mode) {
    switch (mode) {
    case DXGI_ALPHA_MODE_UNSPECIFIED:
        return "UNSPECIFIED";
    case DXGI_ALPHA_MODE_PREMULTIPLIED:
        return "PREMULTIPLIED";
    case DXGI_ALPHA_MODE_STRAIGHT:
        return "STRAIGHT";
    case DXGI_ALPHA_MODE_IGNORE:
        return "IGNORE";
    default:
        return "UNKNOWN";
    }
}

inline uint64_t bytesToMiB(SIZE_T bytes) {
    return static_cast<uint64_t>(bytes / (1024ull * 1024ull));
}

inline std::string adapterDriverVersionString(IDXGIAdapter* adapter) {
    if (!adapter) {
        return "unknown";
    }

    LARGE_INTEGER version{};
    if (FAILED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &version))) {
        return "unknown";
    }

    std::ostringstream oss;
    oss << HIWORD(version.HighPart) << '.'
        << LOWORD(version.HighPart) << '.'
        << HIWORD(version.LowPart) << '.'
        << LOWORD(version.LowPart);
    return oss.str();
}

inline bool guidEquals(const GUID& lhs, const GUID& rhs) {
    return std::memcmp(&lhs, &rhs, sizeof(GUID)) == 0;
}

struct D3D11DeviceProbeContext {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Device3> device3;
    D3D_FEATURE_LEVEL feature_level{D3D_FEATURE_LEVEL_11_0};
    bool debug_layer_enabled{false};
    bool multithread_protected{false};
    HRESULT create_device_hr{E_FAIL};
};

struct NativeDirectBlacklistRule {
    const char* rule_name;
    std::optional<UINT> vendor_id;
    std::optional<UINT> device_id;
    const char* adapter_name_substring;
    const char* driver_version_prefix;
    const char* reason;
};

constexpr NativeDirectBlacklistRule kNativeDirectBlacklistRules[] = {
    {"microsoft-basic-render-driver",
     0x1414u,
     std::nullopt,
     "Microsoft Basic Render Driver",
     nullptr,
     "software/basic adapters are excluded from D3D11 native direct video surfaces"},
};

const GUID kDecoderProfileH264VldNoFgt =
    {0x1b81be68, 0xa0c7, 0x11d3, {0xb9, 0x84, 0x00, 0xc0, 0x4f, 0x2e, 0x73, 0xc5}};
const GUID kDecoderProfileH264VldFgt =
    {0x1b81be69, 0xa0c7, 0x11d3, {0xb9, 0x84, 0x00, 0xc0, 0x4f, 0x2e, 0x73, 0xc5}};
const GUID kDecoderProfileHevcMain =
    {0x5b11d51b, 0x2f4c, 0x4452, {0xbc, 0xc3, 0x09, 0xf2, 0xa1, 0x16, 0x0c, 0xc0}};
const GUID kDecoderProfileHevcMain10 =
    {0x107af0e0, 0xef1a, 0x4d19, {0xab, 0xa8, 0x67, 0xa1, 0x63, 0x07, 0x3d, 0x13}};
const GUID kDecoderProfileVp9Profile0 =
    {0x463707f8, 0xa1d0, 0x4585, {0x87, 0x6d, 0x83, 0xaa, 0x6d, 0x60, 0xb8, 0x9e}};
const GUID kDecoderProfileVp9Profile2_10Bit =
    {0xa4c749ef, 0x6ecf, 0x48aa, {0x84, 0x48, 0x50, 0xa7, 0xa1, 0x16, 0x5f, 0xf7}};
const GUID kDecoderProfileAv1Profile0 =
    {0xb8be4ccb, 0xcf53, 0x46ba, {0x8d, 0x59, 0xd6, 0xb8, 0xa6, 0xda, 0x5d, 0x2a}};
const GUID kDecoderProfileAv1Profile1 =
    {0x6936ff0f, 0x45b1, 0x4163, {0x9c, 0xc1, 0x64, 0x6e, 0xf6, 0x94, 0x61, 0x08}};
const GUID kDecoderProfileAv1Profile2 =
    {0x0c5f2aa1, 0xe541, 0x4089, {0xbb, 0x7b, 0x98, 0x11, 0x0a, 0x19, 0xd7, 0xc8}};
const GUID kDecoderProfileAv1Profile2_12Bit =
    {0x17127009, 0xa00f, 0x4ce1, {0x99, 0x4e, 0xbf, 0x40, 0x81, 0xf6, 0xf3, 0xf0}};
const GUID kDecoderProfileAv1Profile2_12Bit420 =
    {0x2d80bed6, 0x9cac, 0x4835, {0x9e, 0x91, 0x32, 0x7b, 0xbc, 0x4f, 0x9e, 0xe8}};

inline D3D11FormatSupportSnapshot queryFormatSupport(ID3D11Device* device, DXGI_FORMAT format) {
    D3D11FormatSupportSnapshot snapshot;
    if (!device) {
        snapshot.check_hr = static_cast<long>(E_POINTER);
        return snapshot;
    }

    UINT support = 0;
    const HRESULT hr = device->CheckFormatSupport(format, &support);
    snapshot.check_hr = static_cast<long>(hr);
    if (FAILED(hr)) {
        return snapshot;
    }

    snapshot.check_succeeded = true;
    snapshot.raw_support = support;
    snapshot.texture2d = (support & D3D11_FORMAT_SUPPORT_TEXTURE2D) != 0;
    snapshot.shader_sample = (support & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE) != 0;
    snapshot.shader_load = (support & D3D11_FORMAT_SUPPORT_SHADER_LOAD) != 0;
    snapshot.decoder_output = (support & D3D11_FORMAT_SUPPORT_DECODER_OUTPUT) != 0;
    return snapshot;
}

inline std::string formatSupportSummary(DXGI_FORMAT format, const D3D11FormatSupportSnapshot& snapshot) {
    std::ostringstream oss;
    oss << dxgiFormatName(format);
    if (!snapshot.check_succeeded) {
        oss << "{check_failed_hr=" << snapshot.check_hr << '}';
        return oss.str();
    }

    oss << "{raw=0x" << std::hex << std::uppercase << snapshot.raw_support << std::dec
        << " texture2d=" << boolName(snapshot.texture2d)
        << " shader_sample=" << boolName(snapshot.shader_sample)
        << " shader_load=" << boolName(snapshot.shader_load)
        << " decoder_output=" << boolName(snapshot.decoder_output)
        << '}';
    return oss.str();
}

inline D3D11DecoderProfileSupport probeDecoderProfiles(ID3D11VideoDevice* video_device) {
    D3D11DecoderProfileSupport snapshot;
    if (!video_device) {
        return snapshot;
    }

    snapshot.enumeration_succeeded = true;
    snapshot.enumerated_profile_count = video_device->GetVideoDecoderProfileCount();
    for (UINT i = 0; i < snapshot.enumerated_profile_count; ++i) {
        GUID profile{};
        if (FAILED(video_device->GetVideoDecoderProfile(i, &profile))) {
            continue;
        }

        if (guidEquals(profile, kDecoderProfileH264VldNoFgt)) {
            snapshot.h264_vld_nofgt = true;
            continue;
        }
        if (guidEquals(profile, kDecoderProfileH264VldFgt)) {
            snapshot.h264_vld_fgt = true;
            continue;
        }
        if (guidEquals(profile, kDecoderProfileHevcMain)) {
            snapshot.hevc_main = true;
            continue;
        }
        if (guidEquals(profile, kDecoderProfileHevcMain10)) {
            snapshot.hevc_main10 = true;
            continue;
        }
        if (guidEquals(profile, kDecoderProfileVp9Profile0)) {
            snapshot.vp9_profile0 = true;
            continue;
        }
        if (guidEquals(profile, kDecoderProfileVp9Profile2_10Bit)) {
            snapshot.vp9_profile2_10bit = true;
            continue;
        }
        if (guidEquals(profile, kDecoderProfileAv1Profile0)) {
            snapshot.av1_profile0 = true;
            continue;
        }
        if (guidEquals(profile, kDecoderProfileAv1Profile1)) {
            snapshot.av1_profile1 = true;
            continue;
        }
        if (guidEquals(profile, kDecoderProfileAv1Profile2)) {
            snapshot.av1_profile2 = true;
            continue;
        }
        if (guidEquals(profile, kDecoderProfileAv1Profile2_12Bit)) {
            snapshot.av1_profile2_12bit = true;
            continue;
        }
        if (guidEquals(profile, kDecoderProfileAv1Profile2_12Bit420)) {
            snapshot.av1_profile2_12bit_420 = true;
            continue;
        }
    }

    return snapshot;
}

inline void applyNativeDirectStartupPolicy(D3D11DiagnosticsSnapshot& snapshot) {
    snapshot.native_direct_allowed = true;
    snapshot.native_direct_startup_disabled = false;
    snapshot.native_direct_disable_rule = "none";
    snapshot.native_direct_disable_reason.clear();

    if (!snapshot.probe_succeeded) {
        snapshot.native_direct_allowed = false;
        snapshot.native_direct_startup_disabled = true;
        snapshot.native_direct_disable_rule = "device_create_failed";
        snapshot.native_direct_disable_reason = "D3D11 device creation failed";
        return;
    }

    if (snapshot.software_adapter) {
        snapshot.native_direct_allowed = false;
        snapshot.native_direct_startup_disabled = true;
        snapshot.native_direct_disable_rule = "software_adapter";
        snapshot.native_direct_disable_reason =
            "software adapter is not a stable target for native direct D3D11 video surfaces";
        return;
    }

    if (!snapshot.has_device3) {
        snapshot.native_direct_allowed = false;
        snapshot.native_direct_startup_disabled = true;
        snapshot.native_direct_disable_rule = "missing_device3";
        snapshot.native_direct_disable_reason =
            "ID3D11Device3 is required for plane-sliced CreateShaderResourceView1";
        return;
    }

    if (!snapshot.has_video_device || !snapshot.has_video_context) {
        snapshot.native_direct_allowed = false;
        snapshot.native_direct_startup_disabled = true;
        snapshot.native_direct_disable_rule = "missing_video_interfaces";
        snapshot.native_direct_disable_reason =
            "D3D11 video decode interfaces are incomplete on this adapter/driver";
        return;
    }

    const bool nv12_ready = snapshot.nv12_support.check_succeeded &&
                            snapshot.nv12_support.texture2d &&
                            snapshot.nv12_support.shader_sample &&
                            snapshot.nv12_support.decoder_output;
    if (!nv12_ready) {
        snapshot.native_direct_allowed = false;
        snapshot.native_direct_startup_disabled = true;
        snapshot.native_direct_disable_rule = "nv12_capability_gap";
        snapshot.native_direct_disable_reason =
            "NV12 lacks texture2d/shader_sample/decoder_output support for native direct";
        return;
    }

    for (const NativeDirectBlacklistRule& rule : kNativeDirectBlacklistRules) {
        if (rule.vendor_id && snapshot.vendor_id != *rule.vendor_id) {
            continue;
        }
        if (rule.device_id && snapshot.device_id != *rule.device_id) {
            continue;
        }
        if (!stringContainsCaseInsensitive(snapshot.adapter_name, rule.adapter_name_substring)) {
            continue;
        }
        if (!stringStartsWith(snapshot.driver_version, rule.driver_version_prefix)) {
            continue;
        }
        snapshot.native_direct_allowed = false;
        snapshot.native_direct_startup_disabled = true;
        snapshot.native_direct_disable_rule = rule.rule_name;
        snapshot.native_direct_disable_reason = rule.reason;
        return;
    }
}

inline D3D11HdrOutputSnapshot probeD3D11HdrOutput(const D3D11DiagnosticsSnapshot& d3d11,
                                           const wchar_t* preferred_device_name = nullptr) {
    D3D11HdrOutputSnapshot snapshot;
    if (!d3d11.probe_succeeded) {
        snapshot.probe_error = "d3d11 diagnostics did not succeed";
        return snapshot;
    }

    ComPtr<IDXGIFactory1> factory;
    const HRESULT factory_hr = CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf()));
    if (FAILED(factory_hr) || !factory) {
        snapshot.probe_error = "CreateDXGIFactory1 failed";
        return snapshot;
    }

    for (UINT adapter_index = 0;; ++adapter_index) {
        ComPtr<IDXGIAdapter1> adapter;
        const HRESULT adapter_hr = factory->EnumAdapters1(adapter_index, adapter.GetAddressOf());
        if (adapter_hr == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        if (FAILED(adapter_hr) || !adapter) {
            continue;
        }

        DXGI_ADAPTER_DESC1 adapter_desc{};
        if (FAILED(adapter->GetDesc1(&adapter_desc)) ||
            !matchesD3D11DiagnosticsAdapter(adapter_desc, d3d11)) {
            continue;
        }

        snapshot.adapter_matched = true;
        snapshot.adapter_index = adapter_index;

        ComPtr<IDXGIOutput> first_output;
        UINT first_output_index = 0;
        ComPtr<IDXGIOutput> matched_output;
        UINT matched_output_index = 0;
        for (UINT output_index = 0;; ++output_index) {
            ComPtr<IDXGIOutput> output;
            const HRESULT output_hr = adapter->EnumOutputs(output_index, output.GetAddressOf());
            if (output_hr == DXGI_ERROR_NOT_FOUND) {
                break;
            }
            if (FAILED(output_hr) || !output) {
                continue;
            }

            DXGI_OUTPUT_DESC output_desc{};
            if (FAILED(output->GetDesc(&output_desc))) {
                continue;
            }
            if (!first_output) {
                first_output = output;
                first_output_index = output_index;
            }
            if (preferred_device_name &&
                preferred_device_name[0] != L'\0' &&
                std::wcscmp(output_desc.DeviceName, preferred_device_name) == 0) {
                matched_output = output;
                matched_output_index = output_index;
                break;
            }
            if (!preferred_device_name && output_desc.AttachedToDesktop) {
                matched_output = output;
                matched_output_index = output_index;
                break;
            }
        }

        if (!matched_output) {
            matched_output = first_output;
            matched_output_index = first_output_index;
        }
        if (!matched_output) {
            snapshot.probe_succeeded = true;
            snapshot.probe_error = "matched adapter has no DXGI outputs";
            return snapshot;
        }

        snapshot.output_found = true;
        snapshot.output_index = matched_output_index;

        DXGI_OUTPUT_DESC output_desc{};
        if (SUCCEEDED(matched_output->GetDesc(&output_desc))) {
            snapshot.output_name = utf8FromWide(output_desc.DeviceName);
            snapshot.output_device_name = utf8FromWide(output_desc.DeviceName);
            snapshot.output_attached_to_desktop = output_desc.AttachedToDesktop;
        }

        ComPtr<IDXGIOutput6> output6;
        if (SUCCEEDED(matched_output.As(&output6)) && output6) {
            snapshot.has_output6 = true;
            DXGI_OUTPUT_DESC1 output_desc1{};
            if (SUCCEEDED(output6->GetDesc1(&output_desc1))) {
                snapshot.output_name = utf8FromWide(output_desc1.DeviceName);
                snapshot.output_device_name = utf8FromWide(output_desc1.DeviceName);
                snapshot.output_attached_to_desktop = output_desc1.AttachedToDesktop;
                snapshot.color_space = dxgiColorSpaceName(output_desc1.ColorSpace);
                snapshot.advanced_color_active = dxgiColorSpaceAdvancedColorActive(output_desc1.ColorSpace);
                snapshot.hdr_active = dxgiColorSpaceHdrActive(output_desc1.ColorSpace);
                snapshot.bits_per_color = output_desc1.BitsPerColor;
                snapshot.min_luminance_nits = static_cast<double>(output_desc1.MinLuminance);
                snapshot.max_luminance_nits = static_cast<double>(output_desc1.MaxLuminance);
                snapshot.max_full_frame_luminance_nits =
                    static_cast<double>(output_desc1.MaxFullFrameLuminance);
            }
        } else {
            snapshot.probe_error = "IDXGIOutput6 unavailable; HDR output capability details are limited";
        }

        snapshot.probe_succeeded = true;
        return snapshot;
    }

    snapshot.probe_error = "no DXGI adapter matched the D3D11 diagnostics adapter";
    return snapshot;
}

inline D3D11DiagnosticsSnapshot buildD3D11DiagnosticsSnapshot(const D3D11DeviceProbeContext& probe) {
    D3D11DiagnosticsSnapshot snapshot;
    snapshot.create_device_hr = static_cast<long>(probe.create_device_hr);
    snapshot.probe_succeeded = SUCCEEDED(probe.create_device_hr) && probe.device && probe.context;
    snapshot.feature_level = featureLevelName(probe.feature_level);
    snapshot.debug_layer_enabled = probe.debug_layer_enabled;
    snapshot.multithread_protected = probe.multithread_protected;
    snapshot.has_device3 = probe.device3 != nullptr;

    if (!snapshot.probe_succeeded) {
        applyNativeDirectStartupPolicy(snapshot);
        return snapshot;
    }

    ComPtr<IDXGIDevice> dxgi_device;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIAdapter1> adapter1;
    if (SUCCEEDED(probe.device->QueryInterface(IID_PPV_ARGS(dxgi_device.GetAddressOf()))) &&
        dxgi_device &&
        SUCCEEDED(dxgi_device->GetAdapter(adapter.GetAddressOf())) &&
        adapter) {
        snapshot.driver_version = adapterDriverVersionString(adapter.Get());
        if (SUCCEEDED(adapter.As(&adapter1)) && adapter1) {
            DXGI_ADAPTER_DESC1 desc1{};
            if (SUCCEEDED(adapter1->GetDesc1(&desc1))) {
                snapshot.adapter_name = utf8FromWide(desc1.Description);
                snapshot.vendor_id = desc1.VendorId;
                snapshot.device_id = desc1.DeviceId;
                snapshot.subsystem_id = desc1.SubSysId;
                snapshot.revision = desc1.Revision;
                snapshot.dedicated_video_mib = bytesToMiB(desc1.DedicatedVideoMemory);
                snapshot.dedicated_system_mib = bytesToMiB(desc1.DedicatedSystemMemory);
                snapshot.shared_system_mib = bytesToMiB(desc1.SharedSystemMemory);
                snapshot.software_adapter = (desc1.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
            }
        } else {
            DXGI_ADAPTER_DESC desc{};
            if (SUCCEEDED(adapter->GetDesc(&desc))) {
                snapshot.adapter_name = utf8FromWide(desc.Description);
                snapshot.vendor_id = desc.VendorId;
                snapshot.device_id = desc.DeviceId;
                snapshot.subsystem_id = desc.SubSysId;
                snapshot.revision = desc.Revision;
                snapshot.dedicated_video_mib = bytesToMiB(desc.DedicatedVideoMemory);
                snapshot.dedicated_system_mib = bytesToMiB(desc.DedicatedSystemMemory);
                snapshot.shared_system_mib = bytesToMiB(desc.SharedSystemMemory);
            }
        }
    }

    ComPtr<ID3D11VideoDevice> video_device;
    ComPtr<ID3D11VideoContext> video_context;
    snapshot.has_video_device =
        SUCCEEDED(probe.device->QueryInterface(IID_PPV_ARGS(video_device.GetAddressOf()))) && video_device;
    snapshot.has_video_context =
        SUCCEEDED(probe.context->QueryInterface(IID_PPV_ARGS(video_context.GetAddressOf()))) && video_context;
    snapshot.nv12_support = queryFormatSupport(probe.device.Get(), DXGI_FORMAT_NV12);
    snapshot.p010_support = queryFormatSupport(probe.device.Get(), DXGI_FORMAT_P010);
    snapshot.p016_support = queryFormatSupport(probe.device.Get(), DXGI_FORMAT_P016);
    snapshot.decoder_profiles = probeDecoderProfiles(video_device.Get());
    applyNativeDirectStartupPolicy(snapshot);
    snapshot.hdr_output = probeD3D11HdrOutput(snapshot);
    return snapshot;
}

inline std::string decoderProfileSummary(const D3D11DecoderProfileSupport& snapshot) {
    std::ostringstream oss;
    oss << "[diag:d3d11-init] decoder_profiles"
        << " enumeration_succeeded=" << boolName(snapshot.enumeration_succeeded)
        << " enumerated_profile_count=" << snapshot.enumerated_profile_count
        << " h264_vld_nofgt=" << boolName(snapshot.h264_vld_nofgt)
        << " h264_vld_fgt=" << boolName(snapshot.h264_vld_fgt)
        << " hevc_main=" << boolName(snapshot.hevc_main)
        << " hevc_main10=" << boolName(snapshot.hevc_main10)
        << " vp9_profile0=" << boolName(snapshot.vp9_profile0)
        << " vp9_profile2_10bit=" << boolName(snapshot.vp9_profile2_10bit)
        << " av1_profile0=" << boolName(snapshot.av1_profile0)
        << " av1_profile1=" << boolName(snapshot.av1_profile1)
        << " av1_profile2=" << boolName(snapshot.av1_profile2)
        << " av1_profile2_12bit=" << boolName(snapshot.av1_profile2_12bit)
        << " av1_profile2_12bit_420=" << boolName(snapshot.av1_profile2_12bit_420);
    return oss.str();
}

inline void logD3D11StartupDiagnostics(const D3D11DiagnosticsSnapshot& snapshot) {
    std::ostringstream adapter_log;
    adapter_log << "[diag:d3d11-init] adapter=\"" << snapshot.adapter_name
                << "\" vendor_id=0x" << std::hex << std::uppercase << snapshot.vendor_id
                << " device_id=0x" << snapshot.device_id
                << " subsystem_id=0x" << snapshot.subsystem_id
                << std::dec << " revision=" << snapshot.revision
                << " driver_version=" << snapshot.driver_version
                << " software_adapter=" << boolName(snapshot.software_adapter)
                << " dedicated_video_mib=" << snapshot.dedicated_video_mib
                << " dedicated_system_mib=" << snapshot.dedicated_system_mib
                << " shared_system_mib=" << snapshot.shared_system_mib;
    LOG_INFO(adapter_log.str());

    std::ostringstream device_log;
    device_log << "[diag:d3d11-init] device feature_level=" << snapshot.feature_level
               << " debug_layer=" << boolName(snapshot.debug_layer_enabled)
               << " multithread_protected=" << boolName(snapshot.multithread_protected)
               << " device3=" << boolName(snapshot.has_device3)
               << " video_device=" << boolName(snapshot.has_video_device)
               << " video_context=" << boolName(snapshot.has_video_context);
    LOG_INFO(device_log.str());

    LOG_INFO(std::string("[diag:d3d11-init] format_support ") +
             formatSupportSummary(DXGI_FORMAT_NV12, snapshot.nv12_support) + " " +
             formatSupportSummary(DXGI_FORMAT_P010, snapshot.p010_support) + " " +
             formatSupportSummary(DXGI_FORMAT_P016, snapshot.p016_support));
    LOG_INFO(decoderProfileSummary(snapshot.decoder_profiles));

    std::ostringstream native_direct_log;
    native_direct_log << "[diag:d3d11-init] native_direct startup_allowed="
                      << boolName(snapshot.native_direct_allowed)
                      << " startup_disabled=" << boolName(snapshot.native_direct_startup_disabled)
                      << " rule=" << snapshot.native_direct_disable_rule;
    if (!snapshot.native_direct_disable_reason.empty()) {
        native_direct_log << " reason=\"" << snapshot.native_direct_disable_reason << '"';
    }
    if (!snapshot.native_direct_allowed) {
        native_direct_log << " fallback=copyback-to-software";
        LOG_WARNING(native_direct_log.str());
    } else {
        LOG_INFO(native_direct_log.str());
    }

    std::ostringstream hdr_log;
    hdr_log << "[diag:d3d11-hdr] probe_succeeded=" << boolName(snapshot.hdr_output.probe_succeeded)
            << " adapter_matched=" << boolName(snapshot.hdr_output.adapter_matched)
            << " output_found=" << boolName(snapshot.hdr_output.output_found)
            << " output=\"" << snapshot.hdr_output.output_name << "\""
            << " color_space=" << snapshot.hdr_output.color_space
            << " advanced_color_active=" << boolName(snapshot.hdr_output.advanced_color_active)
            << " hdr_active=" << boolName(snapshot.hdr_output.hdr_active)
            << " bits_per_color=" << snapshot.hdr_output.bits_per_color
            << " min_luminance_nits=" << snapshot.hdr_output.min_luminance_nits
            << " max_luminance_nits=" << snapshot.hdr_output.max_luminance_nits
            << " max_full_frame_luminance_nits=" << snapshot.hdr_output.max_full_frame_luminance_nits;
    if (!snapshot.hdr_output.probe_error.empty()) {
        hdr_log << " note=\"" << snapshot.hdr_output.probe_error << '"';
    }
    LOG_INFO(hdr_log.str());
}

inline D3D11DeviceProbeContext createD3D11DeviceProbeContext() {
    D3D11DeviceProbeContext probe;
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#if defined(DEBUG_MODE)
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
    const D3D_FEATURE_LEVEL requested_levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    probe.feature_level = D3D_FEATURE_LEVEL_11_0;
    probe.create_device_hr = D3D11CreateDevice(nullptr,
                                               D3D_DRIVER_TYPE_HARDWARE,
                                               nullptr,
                                               flags,
                                               requested_levels,
                                               2u,
                                               D3D11_SDK_VERSION,
                                               probe.device.GetAddressOf(),
                                               &probe.feature_level,
                                               probe.context.GetAddressOf());
#if defined(DEBUG_MODE)
    if (FAILED(probe.create_device_hr)) {
        flags &= ~D3D11_CREATE_DEVICE_DEBUG;
        probe.create_device_hr = D3D11CreateDevice(nullptr,
                                                   D3D_DRIVER_TYPE_HARDWARE,
                                                   nullptr,
                                                   flags,
                                                   requested_levels,
                                                   2u,
                                                   D3D11_SDK_VERSION,
                                                   probe.device.ReleaseAndGetAddressOf(),
                                                   &probe.feature_level,
                                                   probe.context.ReleaseAndGetAddressOf());
    }
#endif
    probe.debug_layer_enabled = (flags & D3D11_CREATE_DEVICE_DEBUG) != 0;
    if (FAILED(probe.create_device_hr) || !probe.device || !probe.context) {
        return probe;
    }

    probe.device.As(&probe.device3);
    ComPtr<ID3D11Multithread> multithread;
    if (SUCCEEDED(probe.context.As(&multithread)) && multithread) {
        multithread->SetMultithreadProtected(TRUE);
        probe.multithread_protected = true;
    }
    return probe;
}

inline void logD3D11SwapChainDiagnostics(const DXGI_SWAP_CHAIN_DESC1& desc) {
    std::ostringstream oss;
    oss << "[diag:d3d11-init] swap_chain width=" << desc.Width
        << " height=" << desc.Height
        << " format=" << dxgiFormatName(desc.Format)
        << " buffer_count=" << desc.BufferCount
        << " sample_count=" << desc.SampleDesc.Count
        << " swap_effect=" << swapEffectName(desc.SwapEffect)
        << " alpha_mode=" << alphaModeName(desc.AlphaMode)
        << " usage=0x" << std::hex << std::uppercase << desc.BufferUsage;
    LOG_INFO(oss.str());
}

struct VideoVertex {
    float x;
    float y;
    float u;
    float v;
};

struct ColorVertex {
    float x;
    float y;
    float r;
    float g;
    float b;
    float a;
};

struct Color {
    float r;
    float g;
    float b;
    float a;
};

enum class D3D11HdrPresentMode {
    Auto = 0,
    Off = 1,
    Force = 2,
};

inline const char* transferName(AVColorTransferCharacteristic transfer) {
    switch (transfer) {
    case AVCOL_TRC_SMPTE2084:
        return "smpte2084";
    case AVCOL_TRC_ARIB_STD_B67:
        return "arib-std-b67";
    case AVCOL_TRC_BT709:
        return "bt709";
    case AVCOL_TRC_BT2020_10:
        return "bt2020-10";
    case AVCOL_TRC_BT2020_12:
        return "bt2020-12";
    default:
        return "unspecified";
    }
}

inline ColorMatrixConstants buildColorMatrix(const AVFrame* frame,
                                      bool high_bit_depth,
                                      bool hdr_output_active) {
    const bool limited = isLimitedRange(frame ? frame->color_range : AVCOL_RANGE_UNSPECIFIED);
    const float y_bias = limited ? (high_bit_depth ? (-64.0f / 1023.0f) : (-16.0f / 255.0f)) : 0.0f;
    const float uv_bias = limited ? (high_bit_depth ? (-512.0f / 1023.0f) : (-128.0f / 255.0f)) : -0.5f;
    const float y_scale = limited ? (high_bit_depth ? (1023.0f / 876.0f) : (255.0f / 219.0f)) : 1.0f;
    float rv = 1.792741f;
    float gu = -0.213249f;
    float gv = -0.532909f;
    float bu = 2.112402f;
    switch (colorMatrixKind(frame ? frame->colorspace : AVCOL_SPC_UNSPECIFIED)) {
    case ColorMatrixKind::Bt601:
        rv = 1.596027f;
        gu = -0.391762f;
        gv = -0.812968f;
        bu = 2.017232f;
        break;
    case ColorMatrixKind::Bt2020:
        rv = 1.474600f;
        gu = -0.164553f;
        gv = -0.571353f;
        bu = 1.881400f;
        break;
    case ColorMatrixKind::Bt709:
    default:
        break;
    }

    ColorMatrixConstants constants{};
    constants.coeff_r[0] = y_scale;
    constants.coeff_r[2] = rv;
    constants.coeff_r[3] = y_scale * y_bias + rv * uv_bias;
    constants.coeff_g[0] = y_scale;
    constants.coeff_g[1] = gu;
    constants.coeff_g[2] = gv;
    constants.coeff_g[3] = y_scale * y_bias + (gu + gv) * uv_bias;
    constants.coeff_b[0] = y_scale;
    constants.coeff_b[1] = bu;
    constants.coeff_b[3] = y_scale * y_bias + bu * uv_bias;
    constants.color_config0[0] = isPqTransfer(frame ? frame->color_trc : AVCOL_TRC_UNSPECIFIED)
                                     ? static_cast<float>(ColorTransferMode::Pq)
                                     : (isHlgTransfer(frame ? frame->color_trc : AVCOL_TRC_UNSPECIFIED)
                                            ? static_cast<float>(ColorTransferMode::Hlg)
                                            : static_cast<float>(ColorTransferMode::Sdr));
    constants.color_config0[1] = useBt2020GamutMapping(frame ? frame->colorspace : AVCOL_SPC_UNSPECIFIED, frame ? frame->color_primaries : AVCOL_PRI_UNSPECIFIED)
                                     ? static_cast<float>(ColorGamutMode::Bt2020ToBt709)
                                     : static_cast<float>(ColorGamutMode::Disabled);
    constants.color_config0[2] = hdr_output_active ? 1.0f : 0.0f;
    return constants;
}

using platform::readEnvVar;

inline D3D11HdrPresentMode readD3D11HdrPresentMode() {
    const auto value = readEnvVar("MVP_D3D11_HDR_OUTPUT_MODE");
    if (!value) {
        return D3D11HdrPresentMode::Auto;
    }
    const std::string normalized = toLowerAscii(*value);
    if (normalized == "0" || normalized == "off" || normalized == "false" ||
        normalized == "disable" || normalized == "disabled" || normalized == "sdr") {
        return D3D11HdrPresentMode::Off;
    }
    if (normalized == "1" || normalized == "on" || normalized == "true" ||
        normalized == "force" || normalized == "forced" || normalized == "hdr") {
        return D3D11HdrPresentMode::Force;
    }
    return D3D11HdrPresentMode::Auto;
}

inline const char* d3d11HdrPresentModeName(D3D11HdrPresentMode value) {
    switch (value) {
    case D3D11HdrPresentMode::Off:
        return "off";
    case D3D11HdrPresentMode::Force:
        return "force";
    case D3D11HdrPresentMode::Auto:
    default:
        return "auto";
    }
}

inline uint16_t encodeChromaticityCoordinate(const AVRational& value) {
    const double normalized = av_q2d(value);
    const long encoded = std::lround(std::clamp(normalized, 0.0, 1.0) * 50000.0);
    return static_cast<uint16_t>(std::clamp<long>(encoded, 0, 50000));
}

inline uint32_t encodeHdr10MaxLuminance(const AVRational& value) {
    const double nits = av_q2d(value);
    const long long encoded = std::llround(std::max(0.0, nits));
    return static_cast<uint32_t>(std::min<long long>(encoded, std::numeric_limits<uint32_t>::max()));
}

inline uint32_t encodeHdr10MinLuminance(const AVRational& value) {
    const double nits = av_q2d(value);
    const long long encoded = std::llround(std::max(0.0, nits) * 10000.0);
    return static_cast<uint32_t>(std::min<long long>(encoded, std::numeric_limits<uint32_t>::max()));
}

inline bool extractHdr10Metadata(const AVFrame* frame,
                          DXGI_HDR_METADATA_HDR10& out_metadata,
                          std::string& source) {
    std::memset(&out_metadata, 0, sizeof(out_metadata));
    source = "none";
    if (!frame) {
        return false;
    }

    const AVFrameSideData* mastering_side_data =
        av_frame_get_side_data(frame, AV_FRAME_DATA_MASTERING_DISPLAY_METADATA);
    const AVFrameSideData* content_light_side_data =
        av_frame_get_side_data(frame, AV_FRAME_DATA_CONTENT_LIGHT_LEVEL);
    const auto* mastering = mastering_side_data
        ? reinterpret_cast<const AVMasteringDisplayMetadata*>(mastering_side_data->data)
        : nullptr;
    const auto* content_light = content_light_side_data
        ? reinterpret_cast<const AVContentLightMetadata*>(content_light_side_data->data)
        : nullptr;

    bool any_metadata = false;
    if (mastering && mastering->has_primaries) {
        out_metadata.RedPrimary[0] = encodeChromaticityCoordinate(mastering->display_primaries[0][0]);
        out_metadata.RedPrimary[1] = encodeChromaticityCoordinate(mastering->display_primaries[0][1]);
        out_metadata.GreenPrimary[0] = encodeChromaticityCoordinate(mastering->display_primaries[1][0]);
        out_metadata.GreenPrimary[1] = encodeChromaticityCoordinate(mastering->display_primaries[1][1]);
        out_metadata.BluePrimary[0] = encodeChromaticityCoordinate(mastering->display_primaries[2][0]);
        out_metadata.BluePrimary[1] = encodeChromaticityCoordinate(mastering->display_primaries[2][1]);
        out_metadata.WhitePoint[0] = encodeChromaticityCoordinate(mastering->white_point[0]);
        out_metadata.WhitePoint[1] = encodeChromaticityCoordinate(mastering->white_point[1]);
        any_metadata = true;
    }
    if (mastering && mastering->has_luminance) {
        out_metadata.MaxMasteringLuminance = encodeHdr10MaxLuminance(mastering->max_luminance);
        out_metadata.MinMasteringLuminance = encodeHdr10MinLuminance(mastering->min_luminance);
        any_metadata = true;
    }
    if (content_light) {
        out_metadata.MaxContentLightLevel = static_cast<UINT16>(std::min<unsigned int>(content_light->MaxCLL, 0xFFFFu));
        out_metadata.MaxFrameAverageLightLevel =
            static_cast<UINT16>(std::min<unsigned int>(content_light->MaxFALL, 0xFFFFu));
        any_metadata = true;
    }

    if (any_metadata) {
        source = "frame-side-data";
    }
    return any_metadata;
}

inline HRESULT compileShader(const char* source, const char* entry, const char* profile, ComPtr<ID3DBlob>& blob) {
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(DEBUG_MODE)
    flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#endif
    ComPtr<ID3DBlob> errors;
    const HRESULT hr = D3DCompile(source, std::strlen(source), nullptr, nullptr, nullptr, entry, profile, flags, 0,
                                  blob.GetAddressOf(), errors.GetAddressOf());
    if (FAILED(hr) && errors) {
        LOG_ERROR("D3D11 shader compile failed: " << static_cast<const char*>(errors->GetBufferPointer()));
    }
    return hr;
}

inline size_t countUtf16CodeUnits(const std::string& text) {
    size_t count = 0;
    for (size_t i = 0; i < text.size();) {
        const unsigned char ch = static_cast<unsigned char>(text[i]);
        uint32_t codepoint = 0;
        size_t sequence_length = 1;

        if ((ch & 0x80u) == 0) {
            codepoint = ch;
        } else if ((ch & 0xE0u) == 0xC0u && i + 1 < text.size()) {
            codepoint = (static_cast<uint32_t>(ch & 0x1Fu) << 6u) |
                        static_cast<uint32_t>(static_cast<unsigned char>(text[i + 1]) & 0x3Fu);
            sequence_length = 2;
        } else if ((ch & 0xF0u) == 0xE0u && i + 2 < text.size()) {
            codepoint = (static_cast<uint32_t>(ch & 0x0Fu) << 12u) |
                        (static_cast<uint32_t>(static_cast<unsigned char>(text[i + 1]) & 0x3Fu) << 6u) |
                        static_cast<uint32_t>(static_cast<unsigned char>(text[i + 2]) & 0x3Fu);
            sequence_length = 3;
        } else if ((ch & 0xF8u) == 0xF0u && i + 3 < text.size()) {
            codepoint = (static_cast<uint32_t>(ch & 0x07u) << 18u) |
                        (static_cast<uint32_t>(static_cast<unsigned char>(text[i + 1]) & 0x3Fu) << 12u) |
                        (static_cast<uint32_t>(static_cast<unsigned char>(text[i + 2]) & 0x3Fu) << 6u) |
                        static_cast<uint32_t>(static_cast<unsigned char>(text[i + 3]) & 0x3Fu);
            sequence_length = 4;
        } else {
            codepoint = 0xFFFDu;
        }

        count += codepoint > 0xFFFFu ? 2u : 1u;
        i += sequence_length;
    }
    return count;
}

inline subtitle::SubtitleStyle makePlainSubtitleStyle() {
    subtitle::SubtitleStyle style;
    style.style_name = "plain";
    style.font_family = "Microsoft YaHei UI";
    style.font_size = 36.0;
    style.bold = true;
    style.primary_color = subtitle::SubtitleColor(255, 255, 255, 250);
    style.secondary_color = subtitle::SubtitleColor(255, 210, 64, 250);
    style.outline_color = subtitle::SubtitleColor(0, 0, 0, 255);
    style.background_color = subtitle::SubtitleColor(5, 5, 5, 148);
    style.alignment = 2;
    style.margin_l = 24;
    style.margin_r = 24;
    style.margin_v = 24;
    style.border_style = 3;
    style.outline = 0.0;
    style.shadow = 2.0;
    style.outline_x = 0.0;
    style.outline_y = 0.0;
    style.shadow_x = 2.0;
    style.shadow_y = 2.0;
    return style;
}

}  // namespace d3d11_detail

}  // namespace vp::render
