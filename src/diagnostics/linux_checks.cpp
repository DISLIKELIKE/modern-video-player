#include "diagnostics/linux_checks.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <system_error>
#include <utility>
#include <vector>

#include "diagnostics/diagnostic_support.h"
#include "video_player.h"

#if __has_include(<SDL2/SDL.h>)
#include <SDL2/SDL.h>
#elif __has_include(<SDL.h>)
#include <SDL.h>
#else
#error "SDL2 headers not found"
#endif

namespace vp::diagnostics {

namespace {

const char* boolText(bool value) {
    return value ? "true" : "false";
}

// Report emitted by every Linux check when built for another platform.
void printNonLinuxReport(const std::string& p, const std::string& media_file, int sample_ms) {
    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".platform=NonLinux" << std::endl;
    std::cout << p << ".platform_ok=false" << std::endl;
}

#if defined(__linux__)
// Prints the FAIL report for a missing file or a sample window under 1000 ms.
bool rejectInvalidInput(const std::string& p, const std::string& media_file, int sample_ms) {
    std::error_code ec;
    const std::filesystem::path media_path(media_file);
    if (std::filesystem::exists(media_path, ec) && !ec &&
        std::filesystem::is_regular_file(media_path, ec) && !ec &&
        sample_ms >= 1000) {
        return false;
    }
    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".result=FAIL" << std::endl;
    return true;
}

struct BackendPlaybackSample {
    bool open_ok{false};
    bool entered_playback_loop{false};
    std::string renderer_backend{"None"};
    std::string decoder_backend{"Unknown"};
    core::DiagnosticsSnapshot diag{};
};

BackendPlaybackSample sampleBackendPlayback(const std::string& media_file, int sample_ms) {
    BackendPlaybackSample s;
    VideoPlayer player;
    s.open_ok = player.open(media_file);
    if (s.open_ok) {
        player.play();
        s.entered_playback_loop = pumpPlayerForDuration(player, std::chrono::milliseconds(sample_ms));
        s.diag = player.getDiagnosticsSnapshot();
        s.renderer_backend = player.videoRendererBackendName();
        s.decoder_backend = player.videoDecoderBackendName();
        player.stop();
        player.close();
    }
    return s;
}

bool runtimeTransitionsClean(const core::DiagnosticsSnapshot& diag) {
    return diag.runtime_failure_fail_sessions == 0 &&
           diag.illegal_session_transitions == 0 &&
           diag.illegal_run_transitions == 0 &&
           diag.illegal_pipeline_transitions == 0;
}

std::vector<std::string> collectSdlAudioDrivers() {
    std::vector<std::string> drivers;
    const int driver_count = SDL_GetNumAudioDrivers();
    for (int index = 0; index < driver_count; ++index) {
        if (const char* driver = SDL_GetAudioDriver(index)) {
            drivers.emplace_back(driver);
        }
    }
    return drivers;
}
#endif

}  // namespace

bool runLinuxSoftwareAudioCheck(const std::string& media_file, int sample_ms) {
    const std::string p = "linux-software-audio-check";
#if !defined(__linux__)
    printNonLinuxReport(p, media_file, sample_ms);
    std::cout << p << ".result=FAIL" << std::endl;
    return false;
#else

    if (rejectInvalidInput(p, media_file, sample_ms)) {
        return false;
    }

    ScopedEnvOverride force_software_renderer("MVP_RENDERER_BACKEND", "software");
    ScopedEnvOverride force_audio_enabled("MVP_DISABLE_AUDIO_OUTPUT", "0");

    VideoPlayer player;
    player.setPreferHardwareDecode(false);
    const bool open_ok = player.open(media_file);
    bool entered_playback_loop = false;
    std::string renderer_backend{"None"};
    std::string decoder_backend{"Unknown"};
    std::string active_audio_driver{"none"};
    core::DiagnosticsSnapshot diag{};

    if (open_ok) {
        player.play();
        entered_playback_loop = pumpPlayerForDuration(player, std::chrono::milliseconds(sample_ms));
        diag = player.getDiagnosticsSnapshot();
        renderer_backend = player.videoRendererBackendName();
        decoder_backend = player.videoDecoderBackendName();
        if (const char* current_driver = SDL_GetCurrentAudioDriver()) {
            active_audio_driver = current_driver;
        }
        player.stop();
        player.close();
    }

    const bool linux_platform = diag.startup_platform == "Linux";
    const bool renderer_ok = renderer_backend == "SoftwareSDL";
    const bool decoder_ok = decoder_backend == "Software";
    const bool audio_output_ok =
        diag.audio_output_initialized &&
        !diag.video_only_fallback &&
        diag.audio_init_strategy == "sdl-open-ok";
    const bool decode_ok = diag.decode_video_ok > 0 && diag.decode_audio_ok > 0;
    const bool output_ok = diag.render_frames > 0 && diag.audio_submitted_frames > 0;
    const bool result = linux_platform && open_ok && entered_playback_loop && renderer_ok && decoder_ok &&
                        audio_output_ok && decode_ok && output_ok;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".platform=" << diag.startup_platform << std::endl;
    std::cout << p << ".platform_ok=" << boolText(linux_platform) << std::endl;
    std::cout << p << ".open_ok=" << boolText(open_ok) << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(entered_playback_loop) << std::endl;
    std::cout << p << ".renderer_backend=" << renderer_backend << std::endl;
    std::cout << p << ".decoder_backend=" << decoder_backend << std::endl;
    std::cout << p << ".active_audio_driver=" << active_audio_driver << std::endl;
    std::cout << p << ".audio_output_initialized=" << boolText(diag.audio_output_initialized) << std::endl;
    std::cout << p << ".video_only_fallback=" << boolText(diag.video_only_fallback) << std::endl;
    std::cout << p << ".audio_init_strategy=" << diag.audio_init_strategy << std::endl;
    std::cout << p << ".audio_init_detail=" << diag.audio_init_detail << std::endl;
    std::cout << p << ".decode_video_ok=" << diag.decode_video_ok << std::endl;
    std::cout << p << ".decode_audio_ok=" << diag.decode_audio_ok << std::endl;
    std::cout << p << ".render_frames=" << diag.render_frames << std::endl;
    std::cout << p << ".audio_submitted_frames=" << diag.audio_submitted_frames << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
#endif
}

bool runLinuxOpenGLPlaybackCheck(const std::string& media_file, int sample_ms) {
    const std::string p = "linux-opengl-playback-check";
#if !defined(__linux__)
    printNonLinuxReport(p, media_file, sample_ms);
    std::cout << p << ".result=FAIL" << std::endl;
    return false;
#else

    if (rejectInvalidInput(p, media_file, sample_ms)) {
        return false;
    }

    ScopedEnvOverride force_opengl_renderer("MVP_RENDERER_BACKEND", "opengl");
    ScopedEnvOverride clear_opengl_fail_injection("MVP_OPENGL_FORCE_INIT_FAIL", "0");
    const BackendPlaybackSample s = sampleBackendPlayback(media_file, sample_ms);
    const core::DiagnosticsSnapshot& diag = s.diag;

    const bool linux_platform = diag.startup_platform == "Linux";
    const bool renderer_ok = s.renderer_backend == "OpenGL";
    const bool decode_ok = diag.decode_video_ok > 0;
    const bool render_ok = diag.render_frames > 0;
    const bool runtime_ok = runtimeTransitionsClean(diag);
    const bool result = linux_platform && s.open_ok && s.entered_playback_loop && renderer_ok && decode_ok &&
                        render_ok && runtime_ok;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".platform=" << diag.startup_platform << std::endl;
    std::cout << p << ".platform_ok=" << boolText(linux_platform) << std::endl;
    std::cout << p << ".open_ok=" << boolText(s.open_ok) << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(s.entered_playback_loop) << std::endl;
    std::cout << p << ".renderer_backend=" << s.renderer_backend << std::endl;
    std::cout << p << ".decoder_backend=" << s.decoder_backend << std::endl;
    std::cout << p << ".decode_video_ok=" << diag.decode_video_ok << std::endl;
    std::cout << p << ".decode_audio_ok=" << diag.decode_audio_ok << std::endl;
    std::cout << p << ".render_frames=" << diag.render_frames << std::endl;
    std::cout << p << ".runtime_failure_fail_sessions=" << diag.runtime_failure_fail_sessions << std::endl;
    std::cout << p << ".illegal_session_transitions=" << diag.illegal_session_transitions << std::endl;
    std::cout << p << ".illegal_run_transitions=" << diag.illegal_run_transitions << std::endl;
    std::cout << p << ".illegal_pipeline_transitions=" << diag.illegal_pipeline_transitions << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
#endif
}

bool runLinuxOpenGLFallbackCheck(const std::string& media_file, int sample_ms) {
    const std::string p = "linux-opengl-fallback-check";
#if !defined(__linux__)
    printNonLinuxReport(p, media_file, sample_ms);
    std::cout << p << ".result=FAIL" << std::endl;
    return false;
#else

    if (rejectInvalidInput(p, media_file, sample_ms)) {
        return false;
    }

    ScopedEnvOverride force_opengl_renderer("MVP_RENDERER_BACKEND", "opengl");
    ScopedEnvOverride force_opengl_init_fail("MVP_OPENGL_FORCE_INIT_FAIL", "1");
    const BackendPlaybackSample s = sampleBackendPlayback(media_file, sample_ms);
    const core::DiagnosticsSnapshot& diag = s.diag;

    const bool linux_platform = diag.startup_platform == "Linux";
    const bool fallback_to_software = s.renderer_backend == "SoftwareSDL";
    const bool fallback_selected_non_opengl = s.renderer_backend != "OpenGL" && s.renderer_backend != "None";
    const bool fallback_reason_recorded =
        !diag.startup_renderer_fallback_reason.empty() &&
        diag.startup_renderer_fallback_reason != "none";
    const bool fallback_chain_listed =
        diag.startup_renderer_candidates.find("OpenGL") != std::string::npos &&
        diag.startup_renderer_candidates.find("SoftwareSDL") != std::string::npos;
    const bool decode_ok = diag.decode_video_ok > 0;
    const bool render_ok = diag.render_frames > 0;
    const bool result = linux_platform && s.open_ok && s.entered_playback_loop && fallback_selected_non_opengl &&
                        fallback_reason_recorded && fallback_chain_listed && decode_ok && render_ok;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".platform=" << diag.startup_platform << std::endl;
    std::cout << p << ".platform_ok=" << boolText(linux_platform) << std::endl;
    std::cout << p << ".open_ok=" << boolText(s.open_ok) << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(s.entered_playback_loop) << std::endl;
    std::cout << p << ".renderer_backend=" << s.renderer_backend << std::endl;
    std::cout << p << ".decoder_backend=" << s.decoder_backend << std::endl;
    std::cout << p << ".startup_renderer_candidates=" << diag.startup_renderer_candidates << std::endl;
    std::cout << p << ".startup_selected_renderer=" << diag.startup_selected_renderer << std::endl;
    std::cout << p << ".startup_renderer_fallback_reason=" << diag.startup_renderer_fallback_reason << std::endl;
    std::cout << p << ".fallback_to_software=" << boolText(fallback_to_software) << std::endl;
    std::cout << p << ".fallback_selected_non_opengl=" << boolText(fallback_selected_non_opengl) << std::endl;
    std::cout << p << ".fallback_chain_listed=" << boolText(fallback_chain_listed) << std::endl;
    std::cout << p << ".fallback_reason_recorded=" << boolText(fallback_reason_recorded) << std::endl;
    std::cout << p << ".decode_video_ok=" << diag.decode_video_ok << std::endl;
    std::cout << p << ".decode_audio_ok=" << diag.decode_audio_ok << std::endl;
    std::cout << p << ".render_frames=" << diag.render_frames << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
#endif
}

bool runLinuxVaapiFallbackCheck(const std::string& media_file, int sample_ms) {
    const std::string p = "linux-vaapi-fallback-check";
#if !defined(__linux__)
    printNonLinuxReport(p, media_file, sample_ms);
    std::cout << p << ".result=FAIL" << std::endl;
    return false;
#else

    if (rejectInvalidInput(p, media_file, sample_ms)) {
        return false;
    }

    ScopedEnvOverride force_opengl_renderer("MVP_RENDERER_BACKEND", "opengl");
    const BackendPlaybackSample s = sampleBackendPlayback(media_file, sample_ms);
    const core::DiagnosticsSnapshot& diag = s.diag;

    const bool linux_platform = diag.startup_platform == "Linux";
    const bool renderer_ok = s.renderer_backend == "OpenGL";
    const bool decode_ok = diag.decode_video_ok > 0;
    const bool render_ok = diag.render_frames > 0;
    const bool runtime_ok = runtimeTransitionsClean(diag);
    const bool capability_probe_completed =
        diag.startup_decoder_capabilities.find("VAAPI(compiled=true") != std::string::npos;
    const bool capability_available =
        diag.startup_decoder_capabilities.find("VAAPI(compiled=true,runtime=true") != std::string::npos;
    const bool fallback_chain_listed =
        diag.startup_decoder_candidates.find("VAAPI") != std::string::npos &&
        diag.startup_decoder_candidates.find("Software") != std::string::npos;
    const bool selected_vaapi = s.decoder_backend == "VAAPI";
    const bool selected_software = s.decoder_backend == "Software";
    const bool copy_back_ok = diag.video_copy_back_frames > 0;
    const bool fallback_reason_recorded =
        !diag.startup_decoder_fallback_reason.empty() &&
        diag.startup_decoder_fallback_reason != "none";
    const bool path_ok =
        capability_available
            ? ((selected_vaapi && copy_back_ok) || (selected_software && fallback_reason_recorded))
            : selected_software;
    const bool result = linux_platform && s.open_ok && s.entered_playback_loop && renderer_ok && decode_ok &&
                        render_ok && runtime_ok && capability_probe_completed && path_ok &&
                        (!capability_available || fallback_chain_listed);

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".platform=" << diag.startup_platform << std::endl;
    std::cout << p << ".platform_ok=" << boolText(linux_platform) << std::endl;
    std::cout << p << ".open_ok=" << boolText(s.open_ok) << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(s.entered_playback_loop) << std::endl;
    std::cout << p << ".renderer_backend=" << s.renderer_backend << std::endl;
    std::cout << p << ".decoder_backend=" << s.decoder_backend << std::endl;
    std::cout << p << ".startup_decoder_capabilities=" << diag.startup_decoder_capabilities << std::endl;
    std::cout << p << ".startup_decoder_candidates=" << diag.startup_decoder_candidates << std::endl;
    std::cout << p << ".startup_selected_decoder=" << diag.startup_selected_decoder << std::endl;
    std::cout << p << ".startup_decoder_fallback_reason=" << diag.startup_decoder_fallback_reason << std::endl;
    std::cout << p << ".capability_probe_completed=" << boolText(capability_probe_completed) << std::endl;
    std::cout << p << ".capability_available=" << boolText(capability_available) << std::endl;
    std::cout << p << ".fallback_chain_listed=" << boolText(fallback_chain_listed) << std::endl;
    std::cout << p << ".selected_vaapi=" << boolText(selected_vaapi) << std::endl;
    std::cout << p << ".selected_software=" << boolText(selected_software) << std::endl;
    std::cout << p << ".copy_back_frames=" << diag.video_copy_back_frames << std::endl;
    std::cout << p << ".copy_back_ok=" << boolText(copy_back_ok) << std::endl;
    std::cout << p << ".fallback_reason_recorded=" << boolText(fallback_reason_recorded) << std::endl;
    std::cout << p << ".decode_video_ok=" << diag.decode_video_ok << std::endl;
    std::cout << p << ".render_frames=" << diag.render_frames << std::endl;
    std::cout << p << ".runtime_ok=" << boolText(runtime_ok) << std::endl;
    std::cout << p << ".path_ok=" << boolText(path_ok) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
#endif
}

bool runLinuxAudioBackendSmoke(const std::string& media_file, int sample_ms) {
    const std::string p = "linux-audio-backend-smoke";
#if !defined(__linux__)
    printNonLinuxReport(p, media_file, sample_ms);
    std::cout << p << ".available_target_count=0" << std::endl;
    std::cout << p << ".pass_target_count=0" << std::endl;
    std::cout << p << ".result=FAIL" << std::endl;
    return false;
#else

    if (rejectInvalidInput(p, media_file, sample_ms)) {
        return false;
    }

    struct DriverTarget {
        std::string key;
        std::vector<std::string> aliases;
    };
    struct DriverSmokeSession {
        std::string key;
        bool available{false};
        std::string requested_driver{"none"};
        bool open_ok{false};
        bool entered_playback_loop{false};
        std::string renderer_backend{"None"};
        std::string decoder_backend{"Unknown"};
        std::string active_audio_driver{"none"};
        bool driver_match{false};
        bool audio_output_initialized{false};
        bool video_only_fallback{false};
        std::string audio_init_strategy{"not-run"};
        std::string audio_init_detail{};
        uint64_t decode_video_ok{0};
        uint64_t decode_audio_ok{0};
        uint64_t render_frames{0};
        uint64_t audio_submitted_frames{0};
        bool result{false};
    };

    const std::vector<DriverTarget> targets = {
        {"pulseaudio", {"pulseaudio", "pulse"}},
        {"alsa", {"alsa"}},
        {"pipewire", {"pipewire"}},
        // Keep a deterministic software-audio fallback for headless CI runners.
        {"dummy", {"dummy"}},
    };
    const std::vector<std::string> available_drivers = collectSdlAudioDrivers();

    const auto find_available_driver = [&](const std::vector<std::string>& aliases) -> std::string {
        for (const auto& alias : aliases) {
            const auto it = std::find_if(available_drivers.begin(),
                                         available_drivers.end(),
                                         [&](const std::string& driver) {
                                             return equalsIgnoreCase(driver, alias);
                                         });
            if (it != available_drivers.end()) {
                return *it;
            }
        }
        return {};
    };
    const auto driver_name_matches = [&](const std::string& requested, const std::string& active) {
        if (requested.empty() || active.empty() || active == "none") {
            return false;
        }
        if (equalsIgnoreCase(requested, active)) {
            return true;
        }
        return (equalsIgnoreCase(requested, "pulseaudio") && equalsIgnoreCase(active, "pulse")) ||
               (equalsIgnoreCase(requested, "pulse") && equalsIgnoreCase(active, "pulseaudio"));
    };

    bool linux_platform = false;
    std::vector<DriverSmokeSession> sessions;
    sessions.reserve(targets.size());

    for (const auto& target : targets) {
        DriverSmokeSession session;
        session.key = target.key;
        session.requested_driver = find_available_driver(target.aliases);
        session.available = !session.requested_driver.empty();

        if (!session.available) {
            sessions.push_back(std::move(session));
            continue;
        }

        ScopedEnvOverride force_software_renderer("MVP_RENDERER_BACKEND", "software");
        ScopedEnvOverride force_audio_enabled("MVP_DISABLE_AUDIO_OUTPUT", "0");
        ScopedEnvOverride force_audio_driver("SDL_AUDIODRIVER", session.requested_driver);

        VideoPlayer player;
        player.setPreferHardwareDecode(false);
        session.open_ok = player.open(media_file);
        if (session.open_ok) {
            player.play();
            session.entered_playback_loop = pumpPlayerForDuration(player, std::chrono::milliseconds(sample_ms));

            const core::DiagnosticsSnapshot diag = player.getDiagnosticsSnapshot();
            linux_platform = linux_platform || (diag.startup_platform == "Linux");
            session.renderer_backend = player.videoRendererBackendName();
            session.decoder_backend = player.videoDecoderBackendName();
            session.audio_output_initialized = diag.audio_output_initialized;
            session.video_only_fallback = diag.video_only_fallback;
            session.audio_init_strategy = diag.audio_init_strategy;
            session.audio_init_detail = diag.audio_init_detail;
            session.decode_video_ok = diag.decode_video_ok;
            session.decode_audio_ok = diag.decode_audio_ok;
            session.render_frames = diag.render_frames;
            session.audio_submitted_frames = diag.audio_submitted_frames;
            if (const char* current_driver = SDL_GetCurrentAudioDriver()) {
                session.active_audio_driver = current_driver;
            }
            player.stop();
            player.close();
        }

        session.driver_match = driver_name_matches(session.requested_driver, session.active_audio_driver);
        const bool renderer_ok = session.renderer_backend == "SoftwareSDL";
        const bool decoder_ok = session.decoder_backend == "Software";
        const bool audio_ok = session.audio_output_initialized &&
                              !session.video_only_fallback &&
                              session.audio_init_strategy == "sdl-open-ok";
        const bool decode_ok = session.decode_video_ok > 0 && session.decode_audio_ok > 0;
        const bool output_ok = session.render_frames > 0 && session.audio_submitted_frames > 0;
        session.result = session.open_ok && session.entered_playback_loop && renderer_ok && decoder_ok &&
                         audio_ok && decode_ok && output_ok && session.driver_match;
        sessions.push_back(std::move(session));
    }

    size_t available_count = 0;
    size_t pass_count = 0;
    for (const auto& session : sessions) {
        if (session.available) {
            ++available_count;
            if (session.result) {
                ++pass_count;
            }
        }
    }
    // Gate contract requires at least one Linux audio backend smoke path to pass.
    const bool result = linux_platform && available_count > 0 && pass_count > 0;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".platform_ok=" << boolText(linux_platform) << std::endl;
    std::cout << p << ".available_drivers="
              << (available_drivers.empty() ? "none" : joinTopN(available_drivers)) << std::endl;
    std::cout << p << ".target_count=" << sessions.size() << std::endl;
    std::cout << p << ".available_target_count=" << available_count << std::endl;
    std::cout << p << ".pass_target_count=" << pass_count << std::endl;

    for (const auto& session : sessions) {
        const std::string sp = p + "." + session.key;
        std::cout << sp << ".available=" << boolText(session.available) << std::endl;
        std::cout << sp << ".requested_driver=" << session.requested_driver << std::endl;
        std::cout << sp << ".active_audio_driver=" << session.active_audio_driver << std::endl;
        std::cout << sp << ".open_ok=" << boolText(session.open_ok) << std::endl;
        std::cout << sp << ".entered_playback_loop=" << boolText(session.entered_playback_loop) << std::endl;
        std::cout << sp << ".renderer_backend=" << session.renderer_backend << std::endl;
        std::cout << sp << ".decoder_backend=" << session.decoder_backend << std::endl;
        std::cout << sp << ".audio_output_initialized=" << boolText(session.audio_output_initialized) << std::endl;
        std::cout << sp << ".video_only_fallback=" << boolText(session.video_only_fallback) << std::endl;
        std::cout << sp << ".audio_init_strategy=" << session.audio_init_strategy << std::endl;
        std::cout << sp << ".audio_init_detail=" << session.audio_init_detail << std::endl;
        std::cout << sp << ".decode_video_ok=" << session.decode_video_ok << std::endl;
        std::cout << sp << ".decode_audio_ok=" << session.decode_audio_ok << std::endl;
        std::cout << sp << ".render_frames=" << session.render_frames << std::endl;
        std::cout << sp << ".audio_submitted_frames=" << session.audio_submitted_frames << std::endl;
        std::cout << sp << ".driver_match=" << boolText(session.driver_match) << std::endl;
        std::cout << sp << ".result=" << (session.available ? (session.result ? "PASS" : "FAIL") : "SKIP")
                  << std::endl;
    }
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
#endif
}

}  // namespace vp::diagnostics
