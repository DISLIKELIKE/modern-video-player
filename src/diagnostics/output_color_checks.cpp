#include "diagnostics/backend_checks.h"

#include <chrono>
#include <iostream>
#include <string>

#include "diagnostics/diagnostic_support.h"
#include "video_player.h"

namespace vp::diagnostics {

namespace {

// Result of opening a file under the OpenGL backend and playing it for a fixed window.
struct OpenGLPlaybackSample {
    bool open_ok{false};
    bool entered_playback_loop{false};
    std::string renderer_backend{"None"};
    core::DiagnosticsSnapshot diag{};
};

OpenGLPlaybackSample sampleOpenGLPlayback(const std::string& media_file, int sample_ms) {
    OpenGLPlaybackSample sample;
    VideoPlayer player;
    sample.open_ok = player.open(media_file);
    if (sample.open_ok) {
        player.play();
        sample.entered_playback_loop = pumpPlayerForDuration(player, std::chrono::milliseconds(sample_ms));
        sample.diag = player.getDiagnosticsSnapshot();
        sample.renderer_backend = player.videoRendererBackendName();
        player.stop();
        player.close();
    }
    return sample;
}

const char* boolText(bool value) {
    return value ? "true" : "false";
}

// Output-LUT, display binding and ICC fields shared by both color checks.
void printOutputColorFields(const std::string& prefix, const core::DiagnosticsSnapshot& diag) {
    std::cout << prefix << ".output_lut_configured=" << boolText(diag.renderer.opengl.output_lut_configured) << std::endl;
    std::cout << prefix << ".output_lut_active=" << boolText(diag.renderer.opengl.output_lut_active) << std::endl;
    std::cout << prefix << ".output_lut_size=" << diag.renderer.opengl.output_lut_size << std::endl;
    std::cout << prefix << ".output_lut_path=" << diag.renderer.opengl.output_lut_path << std::endl;
    std::cout << prefix << ".output_lut_error=" << diag.renderer.opengl.output_lut_error << std::endl;
    std::cout << prefix << ".output_lut_source=" << diag.renderer.opengl.output_lut_source << std::endl;
    std::cout << prefix << ".output_lut_reload_count=" << diag.renderer.opengl.output_lut_reload_count << std::endl;
    std::cout << prefix << ".output_display_index=" << diag.renderer.opengl.output_display_index << std::endl;
    std::cout << prefix << ".output_display_name=" << diag.renderer.opengl.output_display_name << std::endl;
    std::cout << prefix << ".output_display_device_name=" << diag.renderer.opengl.output_display_device_name << std::endl;
    std::cout << prefix << ".output_icc_profile_available="
              << boolText(diag.renderer.opengl.output_icc_profile_available) << std::endl;
    std::cout << prefix << ".output_icc_profile_source=" << diag.renderer.opengl.output_icc_profile_source << std::endl;
    std::cout << prefix << ".output_icc_profile_path=" << diag.renderer.opengl.output_icc_profile_path << std::endl;
    std::cout << prefix << ".output_icc_profile_description="
              << diag.renderer.opengl.output_icc_profile_description << std::endl;
    std::cout << prefix << ".output_binding_error=" << diag.renderer.opengl.output_binding_error << std::endl;
}

}  // namespace

bool runOpenGLOutputColorCheck(const std::string& media_file, const std::string& lut_file, int sample_ms) {
    ScopedEnvOverride force_opengl("MVP_RENDERER_BACKEND", "opengl");
    ScopedEnvOverride force_lut("MVP_OPENGL_3DLUT_FILE", lut_file);
    ScopedEnvOverride clear_icc("MVP_OPENGL_ICC_PROFILE_FILE", "");
    ScopedEnvOverride disable_auto_icc("MVP_OPENGL_AUTO_ICC", "0");
    ScopedEnvOverride force_hdr_mode("MVP_OPENGL_HDR_OUTPUT_MODE", "auto");

    const OpenGLPlaybackSample sample = sampleOpenGLPlayback(media_file, sample_ms);
    const core::DiagnosticsSnapshot& diag = sample.diag;
    const bool pass = sample.open_ok &&
                      sample.entered_playback_loop &&
                      diag.render_frames > 0 &&
                      diag.renderer.opengl.output_lut_configured &&
                      diag.renderer.opengl.output_lut_source == "cube";

    const std::string prefix = "opengl-output-color-check";
    std::cout << prefix << ".path=" << media_file << std::endl;
    std::cout << prefix << ".lut_file=" << lut_file << std::endl;
    std::cout << prefix << ".sample_ms=" << sample_ms << std::endl;
    std::cout << prefix << ".open_ok=" << boolText(sample.open_ok) << std::endl;
    std::cout << prefix << ".entered_playback_loop=" << boolText(sample.entered_playback_loop) << std::endl;
    std::cout << prefix << ".renderer_backend=" << sample.renderer_backend << std::endl;
    std::cout << prefix << ".hdr_bridge_requested=" << boolText(diag.renderer.opengl.hdr_bridge_requested) << std::endl;
    std::cout << prefix << ".hdr_bridge_active=" << boolText(diag.renderer.opengl.hdr_bridge_active) << std::endl;
    std::cout << prefix << ".hdr_bridge_mode=" << diag.renderer.opengl.hdr_bridge_mode << std::endl;
    std::cout << prefix << ".hdr_bridge_decision=" << diag.renderer.opengl.hdr_bridge_decision << std::endl;
    printOutputColorFields(prefix, diag);
    std::cout << prefix << ".result=" << (pass ? "PASS" : "FAIL") << std::endl;
    return pass;
}

bool runOpenGLOutputColorIccCheck(const std::string& media_file, int sample_ms) {
    ScopedEnvOverride force_opengl("MVP_RENDERER_BACKEND", "opengl");
    ScopedEnvOverride clear_lut("MVP_OPENGL_3DLUT_FILE", "");
    ScopedEnvOverride clear_icc("MVP_OPENGL_ICC_PROFILE_FILE", "");
    ScopedEnvOverride enable_auto_icc("MVP_OPENGL_AUTO_ICC", "1");
    ScopedEnvOverride force_hdr_mode("MVP_OPENGL_HDR_OUTPUT_MODE", "auto");

    const OpenGLPlaybackSample sample = sampleOpenGLPlayback(media_file, sample_ms);
    const core::DiagnosticsSnapshot& diag = sample.diag;
    const bool icc_lut_selected = diag.renderer.opengl.output_lut_source.rfind("icc", 0) == 0;
    const bool pass = sample.open_ok &&
                      sample.entered_playback_loop &&
                      diag.render_frames > 0 &&
                      diag.renderer.opengl.output_lut_configured &&
                      icc_lut_selected;

    const std::string prefix = "opengl-output-color-icc-check";
    std::cout << prefix << ".path=" << media_file << std::endl;
    std::cout << prefix << ".sample_ms=" << sample_ms << std::endl;
    std::cout << prefix << ".open_ok=" << boolText(sample.open_ok) << std::endl;
    std::cout << prefix << ".entered_playback_loop=" << boolText(sample.entered_playback_loop) << std::endl;
    std::cout << prefix << ".renderer_backend=" << sample.renderer_backend << std::endl;
    printOutputColorFields(prefix, diag);
    std::cout << prefix << ".result=" << (pass ? "PASS" : "FAIL") << std::endl;
    return pass;
}

}  // namespace vp::diagnostics
