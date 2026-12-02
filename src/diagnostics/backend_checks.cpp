#include "diagnostics/backend_checks.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <system_error>

#include "diagnostics/diagnostic_support.h"
#include "platform/platform_capabilities.h"
#include "render/renderer_factory.h"
#include "video_player.h"

#if defined(_WIN32) && defined(MVP_HAVE_D3D11_RENDERER) && MVP_HAVE_D3D11_RENDERER
#include "render/d3d11_video_renderer.h"
#endif
#if defined(_WIN32) && defined(MVP_HAVE_OPENGL_RENDERER) && MVP_HAVE_OPENGL_RENDERER
#include "render/opengl_video_renderer.h"
#endif

#ifndef MVP_VULKAN_DEPENDENCY_SOURCE
#define MVP_VULKAN_DEPENDENCY_SOURCE "unknown"
#endif

namespace vp::diagnostics {

namespace {

const char* boolText(bool value) {
    return value ? "true" : "false";
}

std::string rendererCandidateChainToString(const std::vector<render::VideoRendererType>& candidates) {
    if (candidates.empty()) {
        return "none";
    }
    std::ostringstream oss;
    for (size_t i = 0; i < candidates.size(); ++i) {
        if (i > 0) {
            oss << " -> ";
        }
        oss << render::RendererFactory::rendererName(candidates[i]);
    }
    return oss.str();
}

#if defined(_WIN32) && defined(MVP_HAVE_D3D11_RENDERER) && MVP_HAVE_D3D11_RENDERER
std::string formatHexUint32(uint32_t value) {
    std::ostringstream oss;
    oss << "0x" << std::hex << std::uppercase << value;
    return oss.str();
}

void printD3D11FormatSupport(const std::string& prefix, const render::D3D11FormatSupportSnapshot& support) {
    std::cout << prefix << ".check_succeeded=" << boolText(support.check_succeeded) << std::endl;
    std::cout << prefix << ".check_hr=" << support.check_hr << std::endl;
    std::cout << prefix << ".raw_support=" << formatHexUint32(support.raw_support) << std::endl;
    std::cout << prefix << ".texture2d=" << boolText(support.texture2d) << std::endl;
    std::cout << prefix << ".shader_sample=" << boolText(support.shader_sample) << std::endl;
    std::cout << prefix << ".shader_load=" << boolText(support.shader_load) << std::endl;
    std::cout << prefix << ".decoder_output=" << boolText(support.decoder_output) << std::endl;
}

void printD3D11HdrOutputSnapshot(const std::string& prefix, const render::D3D11HdrOutputSnapshot& hdr_output) {
    std::cout << prefix << ".probe_succeeded=" << boolText(hdr_output.probe_succeeded) << std::endl;
    std::cout << prefix << ".probe_error=" << hdr_output.probe_error << std::endl;
    std::cout << prefix << ".adapter_matched=" << boolText(hdr_output.adapter_matched) << std::endl;
    std::cout << prefix << ".adapter_index=" << hdr_output.adapter_index << std::endl;
    std::cout << prefix << ".output_found=" << boolText(hdr_output.output_found) << std::endl;
    std::cout << prefix << ".output_index=" << hdr_output.output_index << std::endl;
    std::cout << prefix << ".output_name=" << hdr_output.output_name << std::endl;
    std::cout << prefix << ".output_device_name=" << hdr_output.output_device_name << std::endl;
    std::cout << prefix << ".output_attached_to_desktop=" << boolText(hdr_output.output_attached_to_desktop) << std::endl;
    std::cout << prefix << ".has_output6=" << boolText(hdr_output.has_output6) << std::endl;
    std::cout << prefix << ".color_space=" << hdr_output.color_space << std::endl;
    std::cout << prefix << ".advanced_color_active=" << boolText(hdr_output.advanced_color_active) << std::endl;
    std::cout << prefix << ".hdr_active=" << boolText(hdr_output.hdr_active) << std::endl;
    std::cout << prefix << ".bits_per_color=" << hdr_output.bits_per_color << std::endl;
    std::cout << prefix << ".min_luminance_nits=" << hdr_output.min_luminance_nits << std::endl;
    std::cout << prefix << ".max_luminance_nits=" << hdr_output.max_luminance_nits << std::endl;
    std::cout << prefix << ".max_full_frame_luminance_nits=" << hdr_output.max_full_frame_luminance_nits << std::endl;
}
#endif

}  // namespace

#if defined(_WIN32) && defined(MVP_HAVE_D3D11_RENDERER) && MVP_HAVE_D3D11_RENDERER
void printD3D11RuntimeHdrState(const std::string& prefix, const core::DiagnosticsSnapshot& diag) {
    const double present_time_ms = static_cast<double>(diag.renderer_d3d11_present_time_us_total) / 1000.0;
    const double present_avg_ms =
        diag.renderer_d3d11_present_count > 0
            ? present_time_ms / static_cast<double>(diag.renderer_d3d11_present_count)
            : 0.0;

    std::cout << prefix << ".hdr_present_requested=" << boolText(diag.renderer_d3d11_hdr_present_requested) << std::endl;
    std::cout << prefix << ".hdr_present_active=" << boolText(diag.renderer_d3d11_hdr_present_active) << std::endl;
    std::cout << prefix << ".hdr_content_detected=" << boolText(diag.renderer_d3d11_hdr_content_detected) << std::endl;
    std::cout << prefix << ".hdr_present_mode=" << diag.renderer_d3d11_hdr_present_mode << std::endl;
    std::cout << prefix << ".hdr_present_decision=" << diag.renderer_d3d11_hdr_present_decision << std::endl;
    std::cout << prefix << ".hdr_swapchain_format=" << diag.renderer_d3d11_hdr_swapchain_format << std::endl;
    std::cout << prefix << ".hdr_output_color_space=" << diag.renderer_d3d11_hdr_output_color_space << std::endl;
    std::cout << prefix << ".hdr_output_display_index=" << diag.renderer_d3d11_hdr_output_display_index << std::endl;
    std::cout << prefix << ".hdr_output_display_name=" << diag.renderer_d3d11_hdr_output_display_name << std::endl;
    std::cout << prefix << ".hdr_output_device_name=" << diag.renderer_d3d11_hdr_output_device_name << std::endl;
    std::cout << prefix << ".hdr_output_advanced_color_active="
              << boolText(diag.renderer_d3d11_hdr_output_advanced_color_active) << std::endl;
    std::cout << prefix << ".hdr_output_hdr_active=" << boolText(diag.renderer_d3d11_hdr_output_hdr_active) << std::endl;
    std::cout << prefix << ".hdr_metadata_available=" << boolText(diag.renderer_d3d11_hdr_metadata_available) << std::endl;
    std::cout << prefix << ".hdr_metadata_applied=" << boolText(diag.renderer_d3d11_hdr_metadata_applied) << std::endl;
    std::cout << prefix << ".hdr_metadata_source=" << diag.renderer_d3d11_hdr_metadata_source << std::endl;
    std::cout << prefix << ".hdr_state_reload_count=" << diag.renderer_d3d11_hdr_state_reload_count << std::endl;
    std::cout << prefix << ".present_count=" << diag.renderer_d3d11_present_count << std::endl;
    std::cout << prefix << ".present_failures=" << diag.renderer_d3d11_present_failures << std::endl;
    std::cout << prefix << ".present_time_ms=" << present_time_ms << std::endl;
    std::cout << prefix << ".present_avg_ms=" << present_avg_ms << std::endl;
    std::cout << prefix << ".present_time_us_max=" << diag.renderer_d3d11_present_time_us_max << std::endl;
    std::cout << prefix << ".hdr_error=" << diag.renderer_d3d11_hdr_error << std::endl;
}
#else
void printD3D11RuntimeHdrState(const std::string&, const core::DiagnosticsSnapshot&) {}
#endif

bool runD3D11Diagnostics() {
#if defined(_WIN32) && defined(MVP_HAVE_D3D11_RENDERER) && MVP_HAVE_D3D11_RENDERER
    const render::D3D11DiagnosticsSnapshot diag = render::D3D11VideoRenderer::probeSystemDiagnostics();
    const auto& profiles = diag.decoder_profiles;
    const bool h264_any = profiles.h264_vld_nofgt || profiles.h264_vld_fgt;
    const bool hevc_any = profiles.hevc_main || profiles.hevc_main10;
    const bool vp9_any = profiles.vp9_profile0 || profiles.vp9_profile2_10bit;
    const bool av1_any = profiles.av1_profile0 || profiles.av1_profile1 || profiles.av1_profile2 ||
                         profiles.av1_profile2_12bit || profiles.av1_profile2_12bit_420;

    const std::string p = "d3d11-diagnostics";
    std::cout << p << ".supported_platform=true" << std::endl;
    std::cout << p << ".probe_succeeded=" << boolText(diag.probe_succeeded) << std::endl;
    std::cout << p << ".create_device_hr=" << diag.create_device_hr << std::endl;
    std::cout << p << ".adapter_name=" << diag.adapter_name << std::endl;
    std::cout << p << ".vendor_id=" << formatHexUint32(diag.vendor_id) << std::endl;
    std::cout << p << ".device_id=" << formatHexUint32(diag.device_id) << std::endl;
    std::cout << p << ".subsystem_id=" << formatHexUint32(diag.subsystem_id) << std::endl;
    std::cout << p << ".revision=" << diag.revision << std::endl;
    std::cout << p << ".driver_version=" << diag.driver_version << std::endl;
    std::cout << p << ".software_adapter=" << boolText(diag.software_adapter) << std::endl;
    std::cout << p << ".dedicated_video_mib=" << diag.dedicated_video_mib << std::endl;
    std::cout << p << ".dedicated_system_mib=" << diag.dedicated_system_mib << std::endl;
    std::cout << p << ".shared_system_mib=" << diag.shared_system_mib << std::endl;
    std::cout << p << ".feature_level=" << diag.feature_level << std::endl;
    std::cout << p << ".debug_layer_enabled=" << boolText(diag.debug_layer_enabled) << std::endl;
    std::cout << p << ".multithread_protected=" << boolText(diag.multithread_protected) << std::endl;
    std::cout << p << ".has_device3=" << boolText(diag.has_device3) << std::endl;
    std::cout << p << ".has_video_device=" << boolText(diag.has_video_device) << std::endl;
    std::cout << p << ".has_video_context=" << boolText(diag.has_video_context) << std::endl;

    printD3D11FormatSupport(p + ".format.nv12", diag.nv12_support);
    printD3D11FormatSupport(p + ".format.p010", diag.p010_support);
    printD3D11FormatSupport(p + ".format.p016", diag.p016_support);

    const std::string dp = p + ".decoder_profiles";
    std::cout << dp << ".enumeration_succeeded=" << boolText(profiles.enumeration_succeeded) << std::endl;
    std::cout << dp << ".enumerated_profile_count=" << profiles.enumerated_profile_count << std::endl;
    std::cout << dp << ".h264_any=" << boolText(h264_any) << std::endl;
    std::cout << dp << ".h264_vld_nofgt=" << boolText(profiles.h264_vld_nofgt) << std::endl;
    std::cout << dp << ".h264_vld_fgt=" << boolText(profiles.h264_vld_fgt) << std::endl;
    std::cout << dp << ".hevc_any=" << boolText(hevc_any) << std::endl;
    std::cout << dp << ".hevc_main=" << boolText(profiles.hevc_main) << std::endl;
    std::cout << dp << ".hevc_main10=" << boolText(profiles.hevc_main10) << std::endl;
    std::cout << dp << ".vp9_any=" << boolText(vp9_any) << std::endl;
    std::cout << dp << ".vp9_profile0=" << boolText(profiles.vp9_profile0) << std::endl;
    std::cout << dp << ".vp9_profile2_10bit=" << boolText(profiles.vp9_profile2_10bit) << std::endl;
    std::cout << dp << ".av1_any=" << boolText(av1_any) << std::endl;
    std::cout << dp << ".av1_profile0=" << boolText(profiles.av1_profile0) << std::endl;
    std::cout << dp << ".av1_profile1=" << boolText(profiles.av1_profile1) << std::endl;
    std::cout << dp << ".av1_profile2=" << boolText(profiles.av1_profile2) << std::endl;
    std::cout << dp << ".av1_profile2_12bit=" << boolText(profiles.av1_profile2_12bit) << std::endl;
    std::cout << dp << ".av1_profile2_12bit_420=" << boolText(profiles.av1_profile2_12bit_420) << std::endl;
    printD3D11HdrOutputSnapshot(p + ".hdr_output", diag.hdr_output);

    std::cout << p << ".native_direct.allowed=" << boolText(diag.native_direct_allowed) << std::endl;
    std::cout << p << ".native_direct.startup_disabled=" << boolText(diag.native_direct_startup_disabled) << std::endl;
    std::cout << p << ".native_direct.disable_rule=" << diag.native_direct_disable_rule << std::endl;
    std::cout << p << ".native_direct.disable_reason=" << diag.native_direct_disable_reason << std::endl;
    std::cout << p << ".result=" << (diag.probe_succeeded ? "PASS" : "FAIL") << std::endl;
    return diag.probe_succeeded;
#else
    std::cout << "d3d11-diagnostics.supported_platform=false" << std::endl;
    std::cout << "d3d11-diagnostics.probe_succeeded=false" << std::endl;
    std::cout << "d3d11-diagnostics.native_direct.allowed=false" << std::endl;
    std::cout << "d3d11-diagnostics.result=FAIL" << std::endl;
    return false;
#endif
}

bool runD3D11HdrOutputCheck(const std::string& media_file, int sample_ms) {
#if defined(_WIN32) && defined(MVP_HAVE_D3D11_RENDERER) && MVP_HAVE_D3D11_RENDERER
    std::error_code ec;
    const std::filesystem::path media_path(media_file);
    if (!std::filesystem::exists(media_path, ec) || ec ||
        !std::filesystem::is_regular_file(media_path, ec) || ec ||
        sample_ms < 500) {
        std::cout << "d3d11-hdr-output-check.path=" << media_file << std::endl;
        std::cout << "d3d11-hdr-output-check.sample_ms=" << sample_ms << std::endl;
        std::cout << "d3d11-hdr-output-check.result=FAIL" << std::endl;
        return false;
    }

    ScopedEnvOverride force_d3d11("MVP_RENDERER_BACKEND", "d3d11");
    ScopedEnvOverride force_hdr_mode("MVP_D3D11_HDR_OUTPUT_MODE", "auto");

    VideoPlayer player;
    const bool open_ok = player.open(media_file);
    bool entered_playback_loop = false;
    core::DiagnosticsSnapshot diag{};
    std::string renderer_backend = "None";
    if (open_ok) {
        player.play();
        entered_playback_loop = pumpPlayerForDuration(player, std::chrono::milliseconds(sample_ms));
        diag = player.getDiagnosticsSnapshot();
        renderer_backend = player.videoRendererBackendName();
        player.stop();
        player.close();
    }

    const bool backend_ok = renderer_backend == "D3D11";
    const bool decision_evaluated = diag.renderer_d3d11_hdr_present_decision != "not-evaluated";
    const bool output_hdr_ready =
        diag.renderer_d3d11_hdr_output_advanced_color_active || diag.renderer_d3d11_hdr_output_hdr_active;
    const bool hdr_runtime_ok = (output_hdr_ready && diag.renderer_d3d11_hdr_content_detected)
        ? diag.renderer_d3d11_hdr_present_active
        : (!diag.renderer_d3d11_hdr_present_active && decision_evaluated);
    const bool result = open_ok &&
                        entered_playback_loop &&
                        backend_ok &&
                        diag.render_frames > 0 &&
                        decision_evaluated &&
                        hdr_runtime_ok;

    const std::string p = "d3d11-hdr-output-check";
    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".open_ok=" << boolText(open_ok) << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(entered_playback_loop) << std::endl;
    std::cout << p << ".renderer_backend=" << renderer_backend << std::endl;
    std::cout << p << ".render_frames=" << diag.render_frames << std::endl;
    std::cout << p << ".decision_evaluated=" << boolText(decision_evaluated) << std::endl;
    std::cout << p << ".output_hdr_ready=" << boolText(output_hdr_ready) << std::endl;
    std::cout << p << ".hdr_runtime_ok=" << boolText(hdr_runtime_ok) << std::endl;
    printD3D11RuntimeHdrState(p, diag);
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
#else
    (void)media_file;
    (void)sample_ms;
    std::cout << "d3d11-hdr-output-check.supported_platform=false" << std::endl;
    std::cout << "d3d11-hdr-output-check.result=FAIL" << std::endl;
    return false;
#endif
}

bool runVulkanDiagnostics() {
    const platform::PlatformCapabilities capabilities = platform::PlatformCapabilitiesProbe::detect();
    const bool supported_platform =
        capabilities.platform == platform::PlatformKind::Linux ||
        capabilities.platform == platform::PlatformKind::Windows;

    const auto read_env = [](const char* key) -> std::string {
        if (!key || key[0] == '\0') {
            return {};
        }
#if defined(_WIN32)
        char* value = nullptr;
        size_t length = 0;
        if (_dupenv_s(&value, &length, key) != 0 || !value) {
            return {};
        }
        std::string copy(value);
        std::free(value);
        return copy;
#else
        const char* value = std::getenv(key);
        return value ? std::string(value) : std::string{};
#endif
    };

    bool compiled_in = false;
    bool runtime_available = false;
    for (const platform::RendererSupport& support : capabilities.renderer_support) {
        if (support.type == render::VideoRendererType::Vulkan) {
            compiled_in = support.compiled_in;
            runtime_available = support.runtime_available;
            break;
        }
    }

    std::string requested_renderer_override = "none";
    const std::string raw_override = read_env("MVP_RENDERER_BACKEND");
    if (!raw_override.empty()) {
        requested_renderer_override = toLower(raw_override);
    }

    core::PlaybackOpenRequest open_request{};
    open_request.media_info.video_stream_idx = 0;
    open_request.preferences.prefer_hardware_decode = true;
    open_request.platform_capabilities = capabilities;
    const core::PlaybackOpenPlan open_plan = core::PlaybackStrategy::buildOpenPlan(open_request);

    std::string selected_renderer = "None";
    for (render::VideoRendererType candidate : open_plan.renderer_candidates) {
        if (!render::RendererFactory::isSupported(candidate, capabilities)) {
            continue;
        }
        selected_renderer = render::RendererFactory::rendererName(candidate);
        break;
    }

    std::string fallback_target = "none";
    const auto vulkan_it = std::find(open_plan.renderer_candidates.begin(),
                                     open_plan.renderer_candidates.end(),
                                     render::VideoRendererType::Vulkan);
    if (vulkan_it != open_plan.renderer_candidates.end()) {
        for (auto it = std::next(vulkan_it); it != open_plan.renderer_candidates.end(); ++it) {
            if (render::RendererFactory::isSupported(*it, capabilities)) {
                fallback_target = render::RendererFactory::rendererName(*it);
                break;
            }
        }
    }

    const bool result = supported_platform && compiled_in && runtime_available;

    const std::string p = "vulkan-diagnostics";
    std::cout << p << ".platform=" << platform::platformKindName(capabilities.platform) << std::endl;
    std::cout << p << ".supported_platform=" << boolText(supported_platform) << std::endl;
    std::cout << p << ".compiled_in=" << boolText(compiled_in) << std::endl;
    std::cout << p << ".runtime_available=" << boolText(runtime_available) << std::endl;
    std::cout << p << ".dependency_source=" << MVP_VULKAN_DEPENDENCY_SOURCE << std::endl;
    std::cout << p << ".requested_renderer_override=" << requested_renderer_override << std::endl;
    std::cout << p << ".startup_renderer_candidates=" << rendererCandidateChainToString(open_plan.renderer_candidates)
              << std::endl;
    std::cout << p << ".startup_renderer_plan_reason=" << open_plan.renderer_plan_reason << std::endl;
    std::cout << p << ".selected_renderer=" << selected_renderer << std::endl;
    std::cout << p << ".fallback_target=" << fallback_target << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool runOpenGLDiagnostics() {
#if defined(_WIN32) && defined(MVP_HAVE_OPENGL_RENDERER) && MVP_HAVE_OPENGL_RENDERER
    const render::OpenGLDiagnosticsSnapshot diag = render::OpenGLVideoRenderer::probeSystemDiagnostics();

    const std::string p = "opengl-diagnostics";
    const std::string ni = p + ".native_interop";
    std::cout << p << ".supported_platform=true" << std::endl;
    std::cout << p << ".probe_succeeded=" << boolText(diag.probe_succeeded) << std::endl;
    std::cout << p << ".gl_context_created=" << boolText(diag.gl_context_created) << std::endl;
    std::cout << p << ".create_context_error=" << diag.create_context_error << std::endl;
    std::cout << p << ".gl_vendor=" << diag.gl_vendor << std::endl;
    std::cout << p << ".gl_renderer=" << diag.gl_renderer << std::endl;
    std::cout << p << ".gl_version=" << diag.gl_version << std::endl;
    std::cout << p << ".has_wgl_dx_interop=" << boolText(diag.has_wgl_dx_interop) << std::endl;
    std::cout << ni << ".env_override=" << diag.native_interop_env_override << std::endl;
    std::cout << ni << ".allowed=" << boolText(diag.native_direct_allowed) << std::endl;
    std::cout << ni << ".startup_disabled=" << boolText(diag.native_direct_startup_disabled) << std::endl;
    std::cout << ni << ".disable_rule=" << diag.native_direct_disable_rule << std::endl;
    std::cout << ni << ".disable_reason=" << diag.native_direct_disable_reason << std::endl;
    std::cout << ni << ".hard_blocker_matched=" << boolText(diag.hard_blocker_matched) << std::endl;
    std::cout << ni << ".hard_blocker_rule=" << diag.hard_blocker_rule << std::endl;
    std::cout << ni << ".hard_blocker_reason=" << diag.hard_blocker_reason << std::endl;
    std::cout << ni << ".quirk_rule_matched=" << boolText(diag.quirk_rule_matched) << std::endl;
    std::cout << ni << ".quirk_rule_name=" << diag.quirk_rule_name << std::endl;
    std::cout << ni << ".quirk_rule_reason=" << diag.quirk_rule_reason << std::endl;
    std::cout << ni << ".env_force_overrode_quirk=" << boolText(diag.env_force_overrode_quirk) << std::endl;

#if defined(MVP_HAVE_D3D11_RENDERER) && MVP_HAVE_D3D11_RENDERER
    const auto& profiles = diag.d3d11.decoder_profiles;
    const bool h264_any = profiles.h264_vld_nofgt || profiles.h264_vld_fgt;
    const bool hevc_any = profiles.hevc_main || profiles.hevc_main10;
    const bool vp9_any = profiles.vp9_profile0 || profiles.vp9_profile2_10bit;
    const bool av1_any = profiles.av1_profile0 || profiles.av1_profile1 || profiles.av1_profile2 ||
                         profiles.av1_profile2_12bit || profiles.av1_profile2_12bit_420;

    const std::string d3d = p + ".d3d11";
    std::cout << d3d << ".adapter_name=" << diag.d3d11.adapter_name << std::endl;
    std::cout << d3d << ".vendor_id=" << formatHexUint32(diag.d3d11.vendor_id) << std::endl;
    std::cout << d3d << ".device_id=" << formatHexUint32(diag.d3d11.device_id) << std::endl;
    std::cout << d3d << ".driver_version=" << diag.d3d11.driver_version << std::endl;
    std::cout << d3d << ".feature_level=" << diag.d3d11.feature_level << std::endl;
    std::cout << d3d << ".software_adapter=" << boolText(diag.d3d11.software_adapter) << std::endl;
    printD3D11FormatSupport(d3d + ".format.nv12", diag.d3d11.nv12_support);
    std::cout << d3d << ".decoder_profiles.h264_any=" << boolText(h264_any) << std::endl;
    std::cout << d3d << ".decoder_profiles.hevc_any=" << boolText(hevc_any) << std::endl;
    std::cout << d3d << ".decoder_profiles.vp9_any=" << boolText(vp9_any) << std::endl;
    std::cout << d3d << ".decoder_profiles.av1_any=" << boolText(av1_any) << std::endl;
#else
    std::cout << p << ".d3d11.compiled=false" << std::endl;
#endif
    const std::string hdr = p + ".hdr_output";
    std::cout << hdr << ".probe_succeeded=" << boolText(diag.hdr_output.probe_succeeded) << std::endl;
    std::cout << hdr << ".probe_error=" << diag.hdr_output.probe_error << std::endl;
    std::cout << hdr << ".adapter_matched=" << boolText(diag.hdr_output.adapter_matched) << std::endl;
    std::cout << hdr << ".adapter_index=" << diag.hdr_output.adapter_index << std::endl;
    std::cout << hdr << ".output_found=" << boolText(diag.hdr_output.output_found) << std::endl;
    std::cout << hdr << ".output_index=" << diag.hdr_output.output_index << std::endl;
    std::cout << hdr << ".output_name=" << diag.hdr_output.output_name << std::endl;
    std::cout << hdr << ".output_device_name=" << diag.hdr_output.output_device_name << std::endl;
    std::cout << hdr << ".output_attached_to_desktop=" << boolText(diag.hdr_output.output_attached_to_desktop)
              << std::endl;
    std::cout << hdr << ".has_output6=" << boolText(diag.hdr_output.has_output6) << std::endl;
    std::cout << hdr << ".color_space=" << diag.hdr_output.color_space << std::endl;
    std::cout << hdr << ".advanced_color_active=" << boolText(diag.hdr_output.advanced_color_active) << std::endl;
    std::cout << hdr << ".hdr_active=" << boolText(diag.hdr_output.hdr_active) << std::endl;
    std::cout << hdr << ".bits_per_color=" << diag.hdr_output.bits_per_color << std::endl;
    std::cout << hdr << ".min_luminance_nits=" << diag.hdr_output.min_luminance_nits << std::endl;
    std::cout << hdr << ".max_luminance_nits=" << diag.hdr_output.max_luminance_nits << std::endl;
    std::cout << hdr << ".max_full_frame_luminance_nits=" << diag.hdr_output.max_full_frame_luminance_nits << std::endl;
    const std::string od = p + ".output_display";
    std::cout << od << ".binding_succeeded=" << boolText(diag.output_display.binding_succeeded) << std::endl;
    std::cout << od << ".sdl_display_index=" << diag.output_display.sdl_display_index << std::endl;
    std::cout << od << ".sdl_display_name=" << diag.output_display.sdl_display_name << std::endl;
    std::cout << od << ".output_device_name=" << diag.output_display.output_device_name << std::endl;
    std::cout << od << ".icc_profile_available=" << boolText(diag.output_display.icc_profile_available) << std::endl;
    std::cout << od << ".icc_profile_source=" << diag.output_display.icc_profile_source << std::endl;
    std::cout << od << ".icc_profile_path=" << diag.output_display.icc_profile_path << std::endl;
    std::cout << od << ".icc_profile_description=" << diag.output_display.icc_profile_description << std::endl;
    std::cout << od << ".binding_error=" << diag.output_display.binding_error << std::endl;
    std::cout << p << ".result=" << (diag.probe_succeeded ? "PASS" : "FAIL") << std::endl;
    return diag.probe_succeeded;
#else
    std::cout << "opengl-diagnostics.supported_platform=false" << std::endl;
    std::cout << "opengl-diagnostics.probe_succeeded=false" << std::endl;
    std::cout << "opengl-diagnostics.native_interop.allowed=false" << std::endl;
    std::cout << "opengl-diagnostics.result=FAIL" << std::endl;
    return false;
#endif
}

bool runRendererFallbackCheck(const std::string& media_file) {
    const std::string p = "renderer-fallback-check";
    std::error_code ec;
    const std::filesystem::path media_path(media_file);
    if (!std::filesystem::exists(media_path, ec) || ec ||
        !std::filesystem::is_regular_file(media_path, ec) || ec) {
        std::cout << p << ".path=" << media_file << std::endl;
        std::cout << p << ".open_ok=false" << std::endl;
        std::cout << p << ".renderer_backend=None" << std::endl;
        std::cout << p << ".decoder_backend=Unknown" << std::endl;
        std::cout << p << ".entered_playback_loop=false" << std::endl;
        std::cout << p << ".fallback_to_sdl=false" << std::endl;
        std::cout << p << ".result=FAIL" << std::endl;
        return false;
    }

    ScopedEnvOverride force_non_d3d11_driver("MVP_D3D11_DRIVER_HINT", "software");

    bool open_ok = false;
    bool entered_playback_loop = false;
    std::string renderer_backend{"None"};
    std::string decoder_backend{"Unknown"};
    {
        VideoPlayer player;
        player.setPreferHardwareDecode(true);
        open_ok = player.open(media_file);
        renderer_backend = player.videoRendererBackendName();
        decoder_backend = player.videoDecoderBackendName();
        if (open_ok) {
            player.play();
            entered_playback_loop = pumpPlayerForDuration(player, std::chrono::milliseconds(500));
            player.stop();
            player.close();
        }
    }

    const bool fallback_to_sdl = renderer_backend == "SoftwareSDL";
    const bool result = open_ok && fallback_to_sdl;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".open_ok=" << boolText(open_ok) << std::endl;
    std::cout << p << ".renderer_backend=" << renderer_backend << std::endl;
    std::cout << p << ".decoder_backend=" << decoder_backend << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(entered_playback_loop) << std::endl;
    std::cout << p << ".fallback_to_sdl=" << boolText(fallback_to_sdl) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

}  // namespace vp::diagnostics
