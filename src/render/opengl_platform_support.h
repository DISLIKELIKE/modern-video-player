#pragma once

// Platform-specific OpenGL renderer support: native D3D interop, output binding, diagnostics, GDI surfaces.
#include "opengl_renderer_internal.h"

namespace vp::render::gl_detail {

#if defined(_WIN32)
using Microsoft::WRL::ComPtr;

inline ColorMatrixConstants buildNativeColorMatrix(const AVFrame* frame, bool high_bit_depth, bool hdr_output_bridge_active) {
    const ColorPipelineConfig pipeline = buildColorPipelineConfig(frame ? frame->color_range : AVCOL_RANGE_UNSPECIFIED,
                                                                  frame ? frame->colorspace : AVCOL_SPC_UNSPECIFIED,
                                                                  frame ? frame->color_trc : AVCOL_TRC_UNSPECIFIED,
                                                                  frame ? frame->color_primaries : AVCOL_PRI_UNSPECIFIED,
                                                                  high_bit_depth ? ColorSamplePrecision::Word16Normalized
                                                                                 : ColorSamplePrecision::Byte8);

    ColorMatrixConstants constants{};
    std::copy(pipeline.coeffs.r.begin(), pipeline.coeffs.r.end(), constants.coeff_r);
    std::copy(pipeline.coeffs.g.begin(), pipeline.coeffs.g.end(), constants.coeff_g);
    std::copy(pipeline.coeffs.b.begin(), pipeline.coeffs.b.end(), constants.coeff_b);
    constants.color_config0[0] = pipeline.transfer_mode;
    constants.color_config0[1] = pipeline.gamut_mode;
    constants.color_config0[2] = hdr_output_bridge_active ? 1.0f : 0.0f;
    return constants;
}

inline HRESULT compileD3DShader(const char* source, const char* entry, const char* profile, ComPtr<ID3DBlob>& blob) {
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(DEBUG_MODE)
    flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#endif
    ComPtr<ID3DBlob> errors;
    const HRESULT hr = D3DCompile(source, std::strlen(source), nullptr, nullptr, nullptr, entry, profile, flags, 0,
                                  blob.GetAddressOf(), errors.GetAddressOf());
    if (FAILED(hr) && errors) {
        LOG_ERROR("OpenGL D3D11 shader compile failed: " << static_cast<const char*>(errors->GetBufferPointer()));
    }
    return hr;
}

enum class OpenGLNativeInteropOverride {
    Auto,
    Disable,
    Force,
};

enum class OpenGLPresentMode {
    Auto,
    Paced,
    Immediate,
};

enum class OpenGLHdrBridgeMode {
    Auto,
    Off,
    Force,
};

enum class OpenGLHdrBridgeDecision {
    NotEvaluated = 0,
    FrameSdr,
    DisabledByMode,
    UnsupportedPlatform,
    ProbeUnavailable,
    DisplayHdrInactive,
    ForceEnabled,
    AutoEnabled,
};

struct OpenGLNativeInteropRule {
    const char* rule_name;
    const char* reason;
    bool match_missing_wgl_dx_interop{false};
    std::optional<UINT> vendor_id{};
    std::optional<UINT> device_id{};
    std::optional<UINT> subsystem_id{};
    const char* gl_vendor_substring{nullptr};
    const char* gl_renderer_substring{nullptr};
    const char* adapter_name_substring{nullptr};
    const char* driver_version_prefix{nullptr};
};

struct OpenGLProbeContext {
    bool gl_context_created{false};
    std::string create_context_error{};
    std::string gl_vendor{"unknown"};
    std::string gl_renderer{"unknown"};
    std::string gl_version{"unknown"};
    bool has_wgl_dx_interop{false};
    D3D11DiagnosticsSnapshot d3d11{};
};

constexpr OpenGLNativeInteropRule kOpenGLNativeHardBlockerRules[] = {
    {"missing-wgl-nv-dx-interop",
     "required WGL_NV_DX_interop entry points are not available in the current OpenGL context",
     true,
     std::nullopt,
     std::nullopt,
     std::nullopt,
     nullptr,
     nullptr,
     nullptr,
     nullptr},
};

constexpr OpenGLNativeInteropRule kOpenGLNativeQuirkRules[] = {
    {"software-opengl-context",
     "software OpenGL contexts are excluded from WGL_NV_DX_interop video surfaces",
     false,
     std::nullopt,
     std::nullopt,
     std::nullopt,
     "microsoft",
     "gdi generic",
     nullptr,
     nullptr},
    {"google-swiftshader-opengl-context",
     "Google SwiftShader software OpenGL contexts are excluded from native D3D11 interop video surfaces",
     false,
     std::nullopt,
     std::nullopt,
     std::nullopt,
     "google",
     "swiftshader",
     nullptr,
     nullptr},
    {"mesa-llvmpipe-opengl-context",
     "Mesa llvmpipe software OpenGL contexts are excluded from native D3D11 interop video surfaces",
     false,
     std::nullopt,
     std::nullopt,
     std::nullopt,
     "mesa",
     "llvmpipe",
     nullptr,
     nullptr},
    {"vmware-virtual-gpu-opengl-context",
     "VMware virtual GPU OpenGL contexts are conservatively disabled for native D3D11 interop pending field validation",
     false,
     std::nullopt,
     std::nullopt,
     std::nullopt,
     "vmware",
     nullptr,
     "vmware",
     nullptr},
    {"parallels-virtual-gpu-opengl-context",
     "Parallels virtual GPU OpenGL contexts are conservatively disabled for native D3D11 interop pending field validation",
     false,
     std::nullopt,
     std::nullopt,
     std::nullopt,
     "parallels",
     nullptr,
     "parallels",
     nullptr},
    {"amd-radeon-native-interop",
     "AMD Radeon OpenGL native D3D11 interop is conservatively disabled due to field stutter/interop instability reports; use MVP_OPENGL_NATIVE_INTEROP=force to override",
     false,
     0x1002u,
     std::nullopt,
     std::nullopt,
     nullptr,
     nullptr,
     "radeon",
     nullptr},
};

inline OpenGLNativeInteropOverride readOpenGLNativeInteropOverride() {
    const auto value = readEnvVar("MVP_OPENGL_NATIVE_INTEROP");
    if (!value) {
        return OpenGLNativeInteropOverride::Auto;
    }
    const std::string normalized = toLowerAscii(*value);
    if (normalized == "0" || normalized == "off" || normalized == "false" ||
        normalized == "disable" || normalized == "disabled" || normalized == "copyback") {
        return OpenGLNativeInteropOverride::Disable;
    }
    if (normalized == "force" || normalized == "forced" || normalized == "always") {
        return OpenGLNativeInteropOverride::Force;
    }
    return OpenGLNativeInteropOverride::Auto;
}

inline bool readOpenGLForceInitFail() {
    const auto value = readEnvVar("MVP_OPENGL_FORCE_INIT_FAIL");
    if (!value) {
        return false;
    }
    std::string normalized = toLowerAscii(*value);
    normalized.erase(
        std::remove_if(normalized.begin(), normalized.end(), [](unsigned char ch) {
            return std::isspace(ch) != 0;
        }),
        normalized.end());
    return normalized == "1" ||
           normalized == "true" ||
           normalized == "yes" ||
           normalized == "on" ||
           normalized == "force";
}

inline const char* nativeInteropOverrideName(OpenGLNativeInteropOverride value) {
    switch (value) {
    case OpenGLNativeInteropOverride::Disable:
        return "disable";
    case OpenGLNativeInteropOverride::Force:
        return "force";
    default:
        return "auto";
    }
}

inline OpenGLPresentMode readOpenGLPresentMode() {
    const auto value = readEnvVar("MVP_OPENGL_PRESENT_MODE");
    if (!value) {
        return OpenGLPresentMode::Auto;
    }
    const std::string normalized = toLowerAscii(*value);
    if (normalized == "paced" || normalized == "vsync" || normalized == "sync") {
        return OpenGLPresentMode::Paced;
    }
    if (normalized == "immediate" || normalized == "async" || normalized == "nosync" ||
        normalized == "off" || normalized == "0") {
        return OpenGLPresentMode::Immediate;
    }
    return OpenGLPresentMode::Auto;
}

inline const char* openGLPresentModeName(OpenGLPresentMode value) {
    switch (value) {
    case OpenGLPresentMode::Paced:
        return "paced";
    case OpenGLPresentMode::Immediate:
        return "immediate";
    default:
        return "auto";
    }
}

inline OpenGLHdrBridgeMode readOpenGLHdrBridgeMode() {
    const auto value = readEnvVar("MVP_OPENGL_HDR_OUTPUT_MODE");
    if (!value) {
        return OpenGLHdrBridgeMode::Auto;
    }
    const std::string normalized = toLowerAscii(*value);
    if (normalized == "0" || normalized == "off" || normalized == "false" ||
        normalized == "disable" || normalized == "disabled" || normalized == "sdr") {
        return OpenGLHdrBridgeMode::Off;
    }
    if (normalized == "1" || normalized == "on" || normalized == "true" ||
        normalized == "force" || normalized == "forced" || normalized == "hdr") {
        return OpenGLHdrBridgeMode::Force;
    }
    return OpenGLHdrBridgeMode::Auto;
}

inline const char* openGLHdrBridgeModeName(OpenGLHdrBridgeMode value) {
    switch (value) {
    case OpenGLHdrBridgeMode::Off:
        return "off";
    case OpenGLHdrBridgeMode::Force:
        return "force";
    default:
        return "auto";
    }
}

inline const char* openGLHdrBridgeDecisionName(OpenGLHdrBridgeDecision value) {
    switch (value) {
    case OpenGLHdrBridgeDecision::FrameSdr:
        return "frame-sdr";
    case OpenGLHdrBridgeDecision::DisabledByMode:
        return "disabled-by-mode";
    case OpenGLHdrBridgeDecision::UnsupportedPlatform:
        return "unsupported-platform";
    case OpenGLHdrBridgeDecision::ProbeUnavailable:
        return "probe-unavailable";
    case OpenGLHdrBridgeDecision::DisplayHdrInactive:
        return "display-hdr-inactive";
    case OpenGLHdrBridgeDecision::ForceEnabled:
        return "force-enabled";
    case OpenGLHdrBridgeDecision::AutoEnabled:
        return "auto-enabled";
    default:
        return "not-evaluated";
    }
}

inline std::string readOpenGLOutputLutPath() {
    const auto value = readEnvVar("MVP_OPENGL_3DLUT_FILE");
    return value ? *value : std::string{};
}

inline std::string readOpenGLIccProfilePath() {
    const auto value = readEnvVar("MVP_OPENGL_ICC_PROFILE_FILE");
    return value ? *value : std::string{};
}

inline bool readOpenGLAutoIccProfileEnabled() {
    const auto value = readEnvVar("MVP_OPENGL_AUTO_ICC");
    if (!value) {
        return false;
    }
    const std::string normalized = toLowerAscii(*value);
    return normalized == "1" || normalized == "true" || normalized == "on" ||
           normalized == "yes" || normalized == "auto" || normalized == "enable" ||
           normalized == "enabled";
}

inline std::string describeOpenGLSwapInterval(int interval) {
    switch (interval) {
    case 1:
        return "paced";
    case 0:
        return "immediate";
    case -1:
        return "adaptive";
    default:
        return "interval(" + std::to_string(interval) + ")";
    }
}

inline std::string trimAscii(const std::string& text) {
    size_t start = 0;
    while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start])) != 0) {
        ++start;
    }
    size_t end = text.size();
    while (end > start && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
        --end;
    }
    return text.substr(start, end - start);
}

inline bool tryParseFloatToken(const std::string& token, float& out) {
    if (token.empty()) {
        return false;
    }
    char* end = nullptr;
    const float value = std::strtof(token.c_str(), &end);
    if (end == token.c_str() || (end && *end != '\0') || !std::isfinite(value)) {
        return false;
    }
    out = value;
    return true;
}

inline bool tryParseIntToken(const std::string& token, int& out) {
    if (token.empty()) {
        return false;
    }
    char* end = nullptr;
    const long value = std::strtol(token.c_str(), &end, 10);
    if (end == token.c_str() || (end && *end != '\0')) {
        return false;
    }
    if (value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max()) {
        return false;
    }
    out = static_cast<int>(value);
    return true;
}

struct OutputDisplayBindingState {
    bool binding_succeeded{false};
    int sdl_display_index{-1};
    std::string sdl_display_name{"unknown"};
    std::string output_device_name{"unknown"};
    bool icc_profile_available{false};
    std::string icc_profile_path{};
    std::string binding_error{};
};

#if defined(_WIN32)

inline OutputDisplayBindingState resolveOutputDisplayBinding(SDL_Window* window) {
    OutputDisplayBindingState state;
    if (!window) {
        state.binding_error = "window unavailable";
        return state;
    }

    const int display_index = SDL_GetWindowDisplayIndex(window);
    state.sdl_display_index = display_index;
    if (display_index >= 0) {
        state.binding_succeeded = true;
        if (const char* display_name = SDL_GetDisplayName(display_index)) {
            state.sdl_display_name = display_name;
        }
    } else {
        state.binding_error = "SDL_GetWindowDisplayIndex failed";
    }

    HWND hwnd = nullptr;
    if (!tryGetWindowHandle(window, hwnd)) {
        if (state.binding_error.empty()) {
            state.binding_error = "failed to resolve HWND";
        }
        return state;
    }

    const HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (!monitor) {
        if (state.binding_error.empty()) {
            state.binding_error = "MonitorFromWindow failed";
        }
        return state;
    }

    MONITORINFOEXW monitor_info{};
    monitor_info.cbSize = sizeof(monitor_info);
    if (!GetMonitorInfoW(monitor, &monitor_info)) {
        if (state.binding_error.empty()) {
            state.binding_error = "GetMonitorInfoW failed";
        }
        return state;
    }
    state.output_device_name = utf8FromWide(monitor_info.szDevice);

    HDC display_dc = CreateDCW(L"DISPLAY", monitor_info.szDevice, nullptr, nullptr);
    if (!display_dc) {
        if (state.binding_error.empty()) {
            state.binding_error = "CreateDCW failed";
        }
        return state;
    }

    DWORD chars = MAX_PATH;
    std::vector<wchar_t> profile_path(chars, L'\0');
    BOOL profile_ok = GetICMProfileW(display_dc, &chars, profile_path.data());
    if (!profile_ok && chars > profile_path.size()) {
        profile_path.assign(chars, L'\0');
        profile_ok = GetICMProfileW(display_dc, &chars, profile_path.data());
    }
    DeleteDC(display_dc);

    if (!profile_ok) {
        if (state.binding_error.empty()) {
            state.binding_error = "GetICMProfileW failed";
        }
        return state;
    }

    state.icc_profile_available = true;
    state.icc_profile_path = utf8FromWide(profile_path.data());
    return state;
}

inline OpenGLHdrOutputDiagnosticsSnapshot probeOpenGLHdrOutput(const D3D11DiagnosticsSnapshot& d3d11) {
    OpenGLHdrOutputDiagnosticsSnapshot snapshot;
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
        if (FAILED(adapter->GetDesc1(&adapter_desc))) {
            continue;
        }
        if (!matchesD3D11DiagnosticsAdapter(adapter_desc, d3d11)) {
            continue;
        }

        snapshot.adapter_matched = true;
        snapshot.adapter_index = adapter_index;

        ComPtr<IDXGIOutput> first_output;
        UINT first_output_index = 0;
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
            if (output_desc.AttachedToDesktop) {
                first_output = output;
                first_output_index = output_index;
                break;
            }
        }

        if (!first_output) {
            snapshot.probe_succeeded = true;
            snapshot.probe_error = "matched adapter has no DXGI outputs";
            return snapshot;
        }

        snapshot.output_found = true;
        snapshot.output_index = first_output_index;

        DXGI_OUTPUT_DESC output_desc{};
        if (SUCCEEDED(first_output->GetDesc(&output_desc))) {
            snapshot.output_name = utf8FromWide(output_desc.DeviceName);
            snapshot.output_device_name = utf8FromWide(output_desc.DeviceName);
            snapshot.output_attached_to_desktop = output_desc.AttachedToDesktop;
        }

        ComPtr<IDXGIOutput6> output6;
        if (SUCCEEDED(first_output.As(&output6)) && output6) {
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
                snapshot.max_full_frame_luminance_nits = static_cast<double>(output_desc1.MaxFullFrameLuminance);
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
#endif

#if !defined(_WIN32)
inline OutputDisplayBindingState resolveOutputDisplayBinding(SDL_Window* window) {
    OutputDisplayBindingState state;
    if (!window) {
        state.binding_error = "window unavailable";
        return state;
    }

    const int display_index = SDL_GetWindowDisplayIndex(window);
    state.sdl_display_index = display_index;
    if (display_index >= 0) {
        state.binding_succeeded = true;
        if (const char* display_name = SDL_GetDisplayName(display_index)) {
            state.sdl_display_name = display_name;
            state.output_device_name = display_name;
        }
    } else {
        state.binding_error = "SDL_GetWindowDisplayIndex failed";
    }
    return state;
}
#endif

inline void configureOpenGLContextAttributes() {
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
#if defined(SDL_GL_CONTEXT_PROFILE_MASK) && defined(SDL_GL_CONTEXT_PROFILE_COMPATIBILITY)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
}

inline bool hasRequiredWglDXInteropEntryPoints() {
#if defined(_WIN32)
    return SDL_GL_GetProcAddress("wglDXOpenDeviceNV") != nullptr &&
           SDL_GL_GetProcAddress("wglDXCloseDeviceNV") != nullptr &&
           SDL_GL_GetProcAddress("wglDXRegisterObjectNV") != nullptr &&
           SDL_GL_GetProcAddress("wglDXUnregisterObjectNV") != nullptr &&
           SDL_GL_GetProcAddress("wglDXLockObjectsNV") != nullptr &&
           SDL_GL_GetProcAddress("wglDXUnlockObjectsNV") != nullptr;
#else
    return false;
#endif
}

template <size_t N>
inline const OpenGLNativeInteropRule* findMatchingOpenGLNativeRule(const OpenGLNativeInteropRule (&rules)[N],
                                                            const OpenGLDiagnosticsSnapshot& snapshot) {
    for (const OpenGLNativeInteropRule& rule : rules) {
        if (rule.match_missing_wgl_dx_interop && snapshot.has_wgl_dx_interop) {
            continue;
        }
        if (rule.vendor_id && snapshot.d3d11.vendor_id != *rule.vendor_id) {
            continue;
        }
        if (rule.device_id && snapshot.d3d11.device_id != *rule.device_id) {
            continue;
        }
        if (rule.subsystem_id && snapshot.d3d11.subsystem_id != *rule.subsystem_id) {
            continue;
        }
        if (!stringContainsCaseInsensitive(snapshot.gl_vendor, rule.gl_vendor_substring)) {
            continue;
        }
        if (!stringContainsCaseInsensitive(snapshot.gl_renderer, rule.gl_renderer_substring)) {
            continue;
        }
        if (!stringContainsCaseInsensitive(snapshot.d3d11.adapter_name, rule.adapter_name_substring)) {
            continue;
        }
        if (!stringStartsWith(snapshot.d3d11.driver_version, rule.driver_version_prefix)) {
            continue;
        }
        return &rule;
    }
    return nullptr;
}

#if defined(_WIN32)
inline OpenGLHdrOutputDiagnosticsSnapshot probeOpenGLHdrOutput(const D3D11DiagnosticsSnapshot& d3d11);
#endif

inline OpenGLDiagnosticsSnapshot buildOpenGLDiagnosticsSnapshot(const OpenGLProbeContext& probe,
                                                         OpenGLNativeInteropOverride override_mode) {
    OpenGLDiagnosticsSnapshot snapshot;
    snapshot.supported_platform = true;
    snapshot.gl_context_created = probe.gl_context_created;
    snapshot.create_context_error = probe.create_context_error;
    snapshot.gl_vendor = probe.gl_vendor;
    snapshot.gl_renderer = probe.gl_renderer;
    snapshot.gl_version = probe.gl_version;
    snapshot.has_wgl_dx_interop = probe.has_wgl_dx_interop;
    snapshot.native_interop_env_override = nativeInteropOverrideName(override_mode);
    snapshot.d3d11 = probe.d3d11;
#if defined(_WIN32)
    snapshot.hdr_output = probeOpenGLHdrOutput(snapshot.d3d11);
#endif
    snapshot.probe_succeeded = snapshot.gl_context_created && snapshot.d3d11.probe_succeeded;

    if (!snapshot.gl_context_created) {
        snapshot.hard_blocker_matched = true;
        snapshot.hard_blocker_rule = "gl-context-create-failed";
        snapshot.hard_blocker_reason = snapshot.create_context_error.empty()
            ? "failed to create temporary OpenGL context"
            : snapshot.create_context_error;
    } else if (!snapshot.d3d11.native_direct_allowed) {
        snapshot.hard_blocker_matched = true;
        snapshot.hard_blocker_rule = std::string("d3d11-") + snapshot.d3d11.native_direct_disable_rule;
        snapshot.hard_blocker_reason = snapshot.d3d11.native_direct_disable_reason.empty()
            ? "D3D11 diagnostics disabled native direct rendering"
            : snapshot.d3d11.native_direct_disable_reason;
    }

    if (const OpenGLNativeInteropRule* rule = findMatchingOpenGLNativeRule(kOpenGLNativeHardBlockerRules, snapshot)) {
        if (!snapshot.hard_blocker_matched) {
            snapshot.hard_blocker_matched = true;
            snapshot.hard_blocker_rule = rule->rule_name;
            snapshot.hard_blocker_reason = rule->reason;
        }
    }

    if (const OpenGLNativeInteropRule* rule = findMatchingOpenGLNativeRule(kOpenGLNativeQuirkRules, snapshot)) {
        snapshot.quirk_rule_matched = true;
        snapshot.quirk_rule_name = rule->rule_name;
        snapshot.quirk_rule_reason = rule->reason;
    }

    if (override_mode == OpenGLNativeInteropOverride::Disable) {
        snapshot.native_direct_allowed = false;
        snapshot.native_direct_startup_disabled = true;
        snapshot.native_direct_disable_rule = "env_disable";
        snapshot.native_direct_disable_reason = "MVP_OPENGL_NATIVE_INTEROP explicitly disabled native interop";
        return snapshot;
    }

    if (snapshot.hard_blocker_matched) {
        snapshot.native_direct_allowed = false;
        snapshot.native_direct_startup_disabled = true;
        snapshot.native_direct_disable_rule = snapshot.hard_blocker_rule;
        snapshot.native_direct_disable_reason = snapshot.hard_blocker_reason;
        return snapshot;
    }

    if (snapshot.quirk_rule_matched && override_mode != OpenGLNativeInteropOverride::Force) {
        snapshot.native_direct_allowed = false;
        snapshot.native_direct_startup_disabled = true;
        snapshot.native_direct_disable_rule = snapshot.quirk_rule_name;
        snapshot.native_direct_disable_reason = snapshot.quirk_rule_reason;
        return snapshot;
    }

    snapshot.native_direct_allowed = true;
    snapshot.native_direct_startup_disabled = false;
    if (override_mode == OpenGLNativeInteropOverride::Force) {
        snapshot.native_direct_disable_rule = "env_force";
        snapshot.native_direct_disable_reason.clear();
        snapshot.env_force_overrode_quirk = snapshot.quirk_rule_matched;
        return snapshot;
    }

    snapshot.native_direct_disable_rule = "none";
    snapshot.native_direct_disable_reason.clear();
    return snapshot;
}

inline D3D11DiagnosticsSnapshot probeD3D11DiagnosticsIfAvailable() {
#if defined(MVP_HAVE_D3D11_RENDERER) && MVP_HAVE_D3D11_RENDERER
    return D3D11VideoRenderer::probeSystemDiagnostics();
#else
    return {};
#endif
}

inline OpenGLDiagnosticsSnapshot probeOpenGLDiagnosticsWithCurrentContext(OpenGLNativeInteropOverride override_mode) {
    OpenGLProbeContext probe;
    probe.gl_context_created = true;
    if (const GLubyte* vendor = glGetString(GL_VENDOR)) {
        probe.gl_vendor = reinterpret_cast<const char*>(vendor);
    }
    if (const GLubyte* renderer = glGetString(GL_RENDERER)) {
        probe.gl_renderer = reinterpret_cast<const char*>(renderer);
    }
    if (const GLubyte* version = glGetString(GL_VERSION)) {
        probe.gl_version = reinterpret_cast<const char*>(version);
    }
    probe.has_wgl_dx_interop = hasRequiredWglDXInteropEntryPoints();
    probe.d3d11 = probeD3D11DiagnosticsIfAvailable();
    return buildOpenGLDiagnosticsSnapshot(probe, override_mode);
}

inline OpenGLDiagnosticsSnapshot probeOpenGLDiagnosticsWithTemporaryContext(OpenGLNativeInteropOverride override_mode) {
    OpenGLProbeContext probe;
    probe.d3d11 = probeD3D11DiagnosticsIfAvailable();
    OpenGLOutputDisplayDiagnosticsSnapshot output_display_snapshot;

    platform::SdlSubsystemGuard probe_guard(SDL_INIT_VIDEO);
    if (!probe_guard.ok()) {
        probe.create_context_error = std::string("SDL_InitSubSystem(SDL_INIT_VIDEO) failed: ") + probe_guard.lastError();
        return buildOpenGLDiagnosticsSnapshot(probe, override_mode);
    }

    SDL_Window* probe_window = nullptr;
    SDL_GLContext probe_context = nullptr;
    configureOpenGLContextAttributes();
    probe_window = SDL_CreateWindow("mvp-opengl-diagnostics-probe",
                                    SDL_WINDOWPOS_UNDEFINED,
                                    SDL_WINDOWPOS_UNDEFINED,
                                    16,
                                    16,
                                    SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    if (!probe_window) {
        probe.create_context_error = std::string("SDL_CreateWindow failed: ") + SDL_GetError();
    } else {
        probe_context = SDL_GL_CreateContext(probe_window);
        if (!probe_context) {
            probe.create_context_error = std::string("SDL_GL_CreateContext failed: ") + SDL_GetError();
        } else if (SDL_GL_MakeCurrent(probe_window, probe_context) != 0) {
            probe.create_context_error = std::string("SDL_GL_MakeCurrent failed: ") + SDL_GetError();
        } else {
            probe.gl_context_created = true;
            if (const GLubyte* vendor = glGetString(GL_VENDOR)) {
                probe.gl_vendor = reinterpret_cast<const char*>(vendor);
            }
            if (const GLubyte* renderer = glGetString(GL_RENDERER)) {
                probe.gl_renderer = reinterpret_cast<const char*>(renderer);
            }
            if (const GLubyte* version = glGetString(GL_VERSION)) {
                probe.gl_version = reinterpret_cast<const char*>(version);
            }
            probe.has_wgl_dx_interop = hasRequiredWglDXInteropEntryPoints();
            const OutputDisplayBindingState binding = resolveOutputDisplayBinding(probe_window);
            output_display_snapshot.binding_succeeded = binding.binding_succeeded;
            output_display_snapshot.sdl_display_index = binding.sdl_display_index;
            output_display_snapshot.sdl_display_name = binding.sdl_display_name;
            output_display_snapshot.output_device_name = binding.output_device_name.empty() ? std::string("unknown") : binding.output_device_name;
            output_display_snapshot.icc_profile_available = binding.icc_profile_available;
            output_display_snapshot.icc_profile_source = binding.icc_profile_available ? std::string("display-auto") : std::string("none");
            output_display_snapshot.icc_profile_path = binding.icc_profile_available ? binding.icc_profile_path : std::string("none");
            output_display_snapshot.binding_error = binding.binding_error;
        }
    }

    OpenGLDiagnosticsSnapshot snapshot = buildOpenGLDiagnosticsSnapshot(probe, override_mode);
    snapshot.output_display = output_display_snapshot;

    if (probe_context) {
        SDL_GL_DeleteContext(probe_context);
    }
    if (probe_window) {
        SDL_DestroyWindow(probe_window);
    }

    return snapshot;
}

inline void logOpenGLStartupDiagnostics(const OpenGLDiagnosticsSnapshot& snapshot) {
    LOG_INFO("[diag:opengl-native] gl_vendor=\"" << snapshot.gl_vendor << "\" gl_renderer=\"" << snapshot.gl_renderer
             << "\" gl_version=\"" << snapshot.gl_version << "\" env_override=" << snapshot.native_interop_env_override
             << " has_wgl_dx_interop=" << boolName(snapshot.has_wgl_dx_interop));
    LOG_INFO("[diag:opengl-native] adapter=\"" << snapshot.d3d11.adapter_name << "\" driver_version=" << snapshot.d3d11.driver_version
             << " native_direct_allowed=" << boolName(snapshot.native_direct_allowed)
             << " rule=" << snapshot.native_direct_disable_rule);
    LOG_INFO("[diag:opengl-native] hard_blocker_matched=" << boolName(snapshot.hard_blocker_matched)
             << " hard_rule=" << snapshot.hard_blocker_rule
             << " quirk_rule_matched=" << boolName(snapshot.quirk_rule_matched)
             << " quirk_rule=" << snapshot.quirk_rule_name
             << " force_overrode_quirk=" << boolName(snapshot.env_force_overrode_quirk));
    const bool h264_any = snapshot.d3d11.decoder_profiles.h264_vld_nofgt || snapshot.d3d11.decoder_profiles.h264_vld_fgt;
    const bool hevc_any = snapshot.d3d11.decoder_profiles.hevc_main || snapshot.d3d11.decoder_profiles.hevc_main10;
    const bool vp9_any = snapshot.d3d11.decoder_profiles.vp9_profile0 || snapshot.d3d11.decoder_profiles.vp9_profile2_10bit;
    const bool av1_any = snapshot.d3d11.decoder_profiles.av1_profile0 ||
                         snapshot.d3d11.decoder_profiles.av1_profile1 ||
                         snapshot.d3d11.decoder_profiles.av1_profile2 ||
                         snapshot.d3d11.decoder_profiles.av1_profile2_12bit ||
                         snapshot.d3d11.decoder_profiles.av1_profile2_12bit_420;
    LOG_INFO("[diag:opengl-native] decoder_profiles h264_any=" << boolName(h264_any)
             << " hevc_any=" << boolName(hevc_any)
             << " vp9_any=" << boolName(vp9_any)
             << " av1_any=" << boolName(av1_any));
    LOG_INFO("[diag:opengl-hdr] probe_succeeded=" << boolName(snapshot.hdr_output.probe_succeeded)
             << " adapter_matched=" << boolName(snapshot.hdr_output.adapter_matched)
             << " output_found=" << boolName(snapshot.hdr_output.output_found)
             << " output=\"" << snapshot.hdr_output.output_name << "\""
             << " color_space=" << snapshot.hdr_output.color_space
             << " advanced_color_active=" << boolName(snapshot.hdr_output.advanced_color_active)
             << " hdr_active=" << boolName(snapshot.hdr_output.hdr_active)
             << " bits_per_color=" << snapshot.hdr_output.bits_per_color
             << " min_luminance_nits=" << snapshot.hdr_output.min_luminance_nits
             << " max_luminance_nits=" << snapshot.hdr_output.max_luminance_nits
             << " max_full_frame_luminance_nits=" << snapshot.hdr_output.max_full_frame_luminance_nits
             << " note=\"" << snapshot.hdr_output.probe_error << '"');
    LOG_INFO("[diag:opengl-output-display] binding_succeeded=" << boolName(snapshot.output_display.binding_succeeded)
             << " sdl_display_index=" << snapshot.output_display.sdl_display_index
             << " sdl_display_name=\"" << snapshot.output_display.sdl_display_name << "\""
             << " output_device_name=\"" << snapshot.output_display.output_device_name << "\""
             << " icc_profile_available=" << boolName(snapshot.output_display.icc_profile_available)
             << " icc_profile_source=" << snapshot.output_display.icc_profile_source
             << " icc_profile_path=\"" << snapshot.output_display.icc_profile_path << "\""
             << " note=\"" << snapshot.output_display.binding_error << '"');
}

struct GdiSurface {
    HDC dc{nullptr};
    HBITMAP bitmap{nullptr};
    HGDIOBJ old_bitmap{nullptr};
    void* bits{nullptr};
    int width{0};
    int height{0};
};

inline bool createGdiSurface(int width, int height, GdiSurface& surface) {
    surface = {};
    surface.width = std::max(1, width);
    surface.height = std::max(1, height);
    surface.dc = CreateCompatibleDC(nullptr);
    if (!surface.dc) {
        return false;
    }
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = surface.width;
    info.bmiHeader.biHeight = -surface.height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    surface.bitmap = CreateDIBSection(surface.dc, &info, DIB_RGB_COLORS, &surface.bits, nullptr, 0);
    if (!surface.bitmap || !surface.bits) {
        if (surface.bitmap) DeleteObject(surface.bitmap);
        DeleteDC(surface.dc);
        surface = {};
        return false;
    }
    surface.old_bitmap = SelectObject(surface.dc, surface.bitmap);
    SetBkMode(surface.dc, TRANSPARENT);
    return true;
}

inline void destroyGdiSurface(GdiSurface& surface) {
    if (surface.dc && surface.old_bitmap) SelectObject(surface.dc, surface.old_bitmap);
    if (surface.bitmap) DeleteObject(surface.bitmap);
    if (surface.dc) DeleteDC(surface.dc);
    surface = {};
}

inline void clearGdiSurface(const GdiSurface& surface) {
    if (surface.bits) {
        std::memset(surface.bits, 0, static_cast<size_t>(surface.width) * static_cast<size_t>(surface.height) * 4u);
    }
}

inline void blendPixelBGRA(uint8_t* dst, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    const int dst_a = dst[3];
    const int src_a = a;
    const int out_a = src_a + ((dst_a * (255 - src_a) + 127) / 255);
    if (out_a <= 0) {
        dst[0] = dst[1] = dst[2] = dst[3] = 0;
        return;
    }
    const int src_b_premul = b * src_a;
    const int src_g_premul = g * src_a;
    const int src_r_premul = r * src_a;
    const int dst_b_premul = dst[0] * dst_a;
    const int dst_g_premul = dst[1] * dst_a;
    const int dst_r_premul = dst[2] * dst_a;
    const int out_b_premul = src_b_premul + ((dst_b_premul * (255 - src_a) + 127) / 255);
    const int out_g_premul = src_g_premul + ((dst_g_premul * (255 - src_a) + 127) / 255);
    const int out_r_premul = src_r_premul + ((dst_r_premul * (255 - src_a) + 127) / 255);
    dst[0] = static_cast<uint8_t>((out_b_premul + out_a / 2) / out_a);
    dst[1] = static_cast<uint8_t>((out_g_premul + out_a / 2) / out_a);
    dst[2] = static_cast<uint8_t>((out_r_premul + out_a / 2) / out_a);
    dst[3] = static_cast<uint8_t>(out_a);
}

inline void fillRectBGRA(std::vector<uint8_t>& pixels, int width, int height, const RECT& rect, const subtitle::SubtitleColor& color) {
    const int left = (std::max)(0, static_cast<int>(rect.left));
    const int top = (std::max)(0, static_cast<int>(rect.top));
    const int right = (std::min)(width, static_cast<int>(rect.right));
    const int bottom = (std::min)(height, static_cast<int>(rect.bottom));
    if (left >= right || top >= bottom) {
        return;
    }
    for (int y = top; y < bottom; ++y) {
        uint8_t* row = pixels.data() + (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(left)) * 4u;
        for (int x = left; x < right; ++x) {
            blendPixelBGRA(row, color.r, color.g, color.b, color.a);
            row += 4;
        }
    }
}

inline void compositeMaskToPixels(const GdiSurface& surface, std::vector<uint8_t>& pixels, const subtitle::SubtitleColor& color) {
    const auto* mask = static_cast<const uint8_t*>(surface.bits);
    if (!mask) return;
    const size_t pixel_count = static_cast<size_t>(surface.width) * static_cast<size_t>(surface.height);
    for (size_t i = 0; i < pixel_count; ++i) {
        const uint8_t blue = mask[i * 4u + 0u];
        const uint8_t green = mask[i * 4u + 1u];
        const uint8_t red = mask[i * 4u + 2u];
        const uint8_t coverage = static_cast<uint8_t>(std::max({blue, green, red}));
        if (coverage == 0) continue;
        const uint8_t alpha = static_cast<uint8_t>((static_cast<unsigned int>(coverage) * static_cast<unsigned int>(color.a) + 127u) / 255u);
        blendPixelBGRA(pixels.data() + i * 4u, color.r, color.g, color.b, alpha);
    }
}

#ifndef WGL_ACCESS_READ_ONLY_NV
#define WGL_ACCESS_READ_ONLY_NV 0x0000
#endif
using PFNWGLDXOPENDEVICENVPROC = HANDLE(WINAPI*)(void* dx_device);
using PFNWGLDXCLOSEDEVICENVPROC = BOOL(WINAPI*)(HANDLE h_device);
using PFNWGLDXREGISTEROBJECTNVPROC = HANDLE(WINAPI*)(HANDLE h_device, void* dx_object, GLuint name, GLenum type, GLenum access);
using PFNWGLDXUNREGISTEROBJECTNVPROC = BOOL(WINAPI*)(HANDLE h_device, HANDLE h_object);
using PFNWGLDXLOCKOBJECTSNVPROC = BOOL(WINAPI*)(HANDLE h_device, GLint count, HANDLE* h_objects);
using PFNWGLDXUNLOCKOBJECTSNVPROC = BOOL(WINAPI*)(HANDLE h_device, GLint count, HANDLE* h_objects);
#endif

#if !defined(_WIN32)
inline bool subtitleAnimationHasMotion(const subtitle::SubtitleStyleAnimation& animation) {
    if (!animation.has_move) {
        return false;
    }
    if (std::abs(animation.move_x2 - animation.move_x1) <= 0.001 &&
        std::abs(animation.move_y2 - animation.move_y1) <= 0.001) {
        return false;
    }
    return !animation.move_has_timing || animation.move_t2_seconds > animation.move_t1_seconds;
}

inline bool subtitleAnimationHasFade(const subtitle::SubtitleStyleAnimation& animation) {
    switch (animation.fade_mode) {
    case subtitle::SubtitleFadeMode::Simple:
        return animation.fade_in_seconds > 0.0005 || animation.fade_out_seconds > 0.0005;
    case subtitle::SubtitleFadeMode::Complex:
        return animation.fade_alpha1 != animation.fade_alpha2 ||
               animation.fade_alpha2 != animation.fade_alpha3 ||
               animation.fade_t2_seconds > animation.fade_t1_seconds ||
               animation.fade_t4_seconds > animation.fade_t3_seconds;
    case subtitle::SubtitleFadeMode::None:
    default:
        return false;
    }
}

inline bool subtitleAnimationHasStyleTransitions(const subtitle::SubtitleStyleAnimation& animation) {
    return std::any_of(animation.style_transitions.begin(),
                       animation.style_transitions.end(),
                       [](const subtitle::SubtitleStyleTransition& transition) {
                           return transition.property_mask != 0;
                       });
}

inline bool subtitleItemHasAnimatedRuns(const subtitle::SubtitleItem& item) {
    if (subtitleAnimationHasMotion(item.animation) ||
        subtitleAnimationHasFade(item.animation) ||
        subtitleAnimationHasStyleTransitions(item.animation)) {
        return true;
    }
    return std::any_of(item.runs.begin(), item.runs.end(), [](const subtitle::SubtitleTextRun& run) {
        return run.karaoke_mode != subtitle::SubtitleKaraokeMode::None &&
               run.karaoke_end_centiseconds > run.karaoke_start_centiseconds;
    });
}

inline bool subtitleItemsHaveAnimatedRuns(const std::vector<subtitle::SubtitleItem>& items) {
    return std::any_of(items.begin(), items.end(), [](const subtitle::SubtitleItem& item) {
        return subtitleItemHasAnimatedRuns(item);
    });
}

enum class OpenGLPresentMode {
    Auto,
    Paced,
    Immediate,
};

enum class OpenGLHdrBridgeMode {
    Auto,
    Off,
    Force,
};

enum class OpenGLHdrBridgeDecision {
    NotEvaluated = 0,
    FrameSdr,
    DisabledByMode,
    UnsupportedPlatform,
    ProbeUnavailable,
    DisplayHdrInactive,
    ForceEnabled,
    AutoEnabled,
};

inline bool readOpenGLForceInitFail() {
    const auto value = readEnvVar("MVP_OPENGL_FORCE_INIT_FAIL");
    if (!value) {
        return false;
    }
    std::string normalized = toLowerAscii(*value);
    normalized.erase(
        std::remove_if(normalized.begin(), normalized.end(), [](unsigned char ch) {
            return std::isspace(ch) != 0;
        }),
        normalized.end());
    return normalized == "1" ||
           normalized == "true" ||
           normalized == "yes" ||
           normalized == "on" ||
           normalized == "force";
}

inline OpenGLPresentMode readOpenGLPresentMode() {
    const auto value = readEnvVar("MVP_OPENGL_PRESENT_MODE");
    if (!value) {
        return OpenGLPresentMode::Auto;
    }
    const std::string normalized = toLowerAscii(*value);
    if (normalized == "paced" || normalized == "vsync" || normalized == "sync") {
        return OpenGLPresentMode::Paced;
    }
    if (normalized == "immediate" || normalized == "async" || normalized == "nosync" ||
        normalized == "off" || normalized == "0") {
        return OpenGLPresentMode::Immediate;
    }
    return OpenGLPresentMode::Auto;
}

inline const char* openGLPresentModeName(OpenGLPresentMode value) {
    switch (value) {
    case OpenGLPresentMode::Paced:
        return "paced";
    case OpenGLPresentMode::Immediate:
        return "immediate";
    default:
        return "auto";
    }
}

inline OpenGLHdrBridgeMode readOpenGLHdrBridgeMode() {
    const auto value = readEnvVar("MVP_OPENGL_HDR_OUTPUT_MODE");
    if (!value) {
        return OpenGLHdrBridgeMode::Auto;
    }
    const std::string normalized = toLowerAscii(*value);
    if (normalized == "0" || normalized == "off" || normalized == "false" ||
        normalized == "disable" || normalized == "disabled" || normalized == "sdr") {
        return OpenGLHdrBridgeMode::Off;
    }
    if (normalized == "1" || normalized == "on" || normalized == "true" ||
        normalized == "force" || normalized == "forced" || normalized == "hdr") {
        return OpenGLHdrBridgeMode::Force;
    }
    return OpenGLHdrBridgeMode::Auto;
}

inline const char* openGLHdrBridgeModeName(OpenGLHdrBridgeMode value) {
    switch (value) {
    case OpenGLHdrBridgeMode::Off:
        return "off";
    case OpenGLHdrBridgeMode::Force:
        return "force";
    default:
        return "auto";
    }
}

inline const char* openGLHdrBridgeDecisionName(OpenGLHdrBridgeDecision value) {
    switch (value) {
    case OpenGLHdrBridgeDecision::FrameSdr:
        return "frame-sdr";
    case OpenGLHdrBridgeDecision::DisabledByMode:
        return "disabled-by-mode";
    case OpenGLHdrBridgeDecision::UnsupportedPlatform:
        return "unsupported-platform";
    case OpenGLHdrBridgeDecision::ProbeUnavailable:
        return "probe-unavailable";
    case OpenGLHdrBridgeDecision::DisplayHdrInactive:
        return "display-hdr-inactive";
    case OpenGLHdrBridgeDecision::ForceEnabled:
        return "force-enabled";
    case OpenGLHdrBridgeDecision::AutoEnabled:
        return "auto-enabled";
    default:
        return "not-evaluated";
    }
}

inline std::string readOpenGLOutputLutPath() {
    const auto value = readEnvVar("MVP_OPENGL_3DLUT_FILE");
    return value ? *value : std::string{};
}

inline std::string readOpenGLIccProfilePath() {
    const auto value = readEnvVar("MVP_OPENGL_ICC_PROFILE_FILE");
    return value ? *value : std::string{};
}

inline bool readOpenGLAutoIccProfileEnabled() {
    const auto value = readEnvVar("MVP_OPENGL_AUTO_ICC");
    if (!value) {
        return false;
    }
    const std::string normalized = toLowerAscii(*value);
    return normalized == "1" || normalized == "true" || normalized == "on" ||
           normalized == "yes" || normalized == "auto" || normalized == "enable" ||
           normalized == "enabled";
}

inline std::string describeOpenGLSwapInterval(int interval) {
    switch (interval) {
    case 1:
        return "paced";
    case 0:
        return "immediate";
    case -1:
        return "adaptive";
    default:
        return "interval(" + std::to_string(interval) + ")";
    }
}

inline std::string trimAscii(const std::string& text) {
    size_t start = 0;
    while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start])) != 0) {
        ++start;
    }
    size_t end = text.size();
    while (end > start && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
        --end;
    }
    return text.substr(start, end - start);
}

struct OutputDisplayBindingState {
    bool binding_succeeded{false};
    int sdl_display_index{-1};
    std::string sdl_display_name{"unknown"};
    std::string output_device_name{"unknown"};
    bool icc_profile_available{false};
    std::string icc_profile_path{};
    std::string binding_error{};
};

inline OutputDisplayBindingState resolveOutputDisplayBinding(SDL_Window* window) {
    OutputDisplayBindingState state;
    if (!window) {
        state.binding_error = "window unavailable";
        return state;
    }

    const int display_index = SDL_GetWindowDisplayIndex(window);
    state.sdl_display_index = display_index;
    if (display_index >= 0) {
        state.binding_succeeded = true;
        if (const char* display_name = SDL_GetDisplayName(display_index)) {
            state.sdl_display_name = display_name;
            state.output_device_name = display_name;
        }
    } else {
        state.binding_error = "SDL_GetWindowDisplayIndex failed";
    }
    return state;
}
#endif

}  // namespace vp::render::gl_detail
