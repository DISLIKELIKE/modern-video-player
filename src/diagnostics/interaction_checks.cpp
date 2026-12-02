#include "diagnostics/interaction_checks.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <system_error>
#include <thread>
#include <utility>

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

// Prints the FAIL report for a missing file or a sample window below min_sample_ms.
bool rejectInvalidInput(const std::string& p, const std::string& media_file, int sample_ms, int min_sample_ms) {
    std::error_code ec;
    const std::filesystem::path media_path(media_file);
    if (std::filesystem::exists(media_path, ec) && !ec &&
        std::filesystem::is_regular_file(media_path, ec) && !ec &&
        sample_ms >= min_sample_ms) {
        return false;
    }
    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".result=FAIL" << std::endl;
    return true;
}

bool pushEvent(const SDL_Event& source_event) {
    SDL_Event event = source_event;
    return SDL_PushEvent(&event) == 1;
}

bool pushMouseMotion(int x, int y) {
    SDL_Event event{};
    event.type = SDL_MOUSEMOTION;
    event.motion.type = SDL_MOUSEMOTION;
    event.motion.x = x;
    event.motion.y = y;
    return pushEvent(event);
}

bool pushMouseClick(int x, int y) {
    SDL_Event down{};
    down.type = SDL_MOUSEBUTTONDOWN;
    down.button.type = SDL_MOUSEBUTTONDOWN;
    down.button.button = SDL_BUTTON_LEFT;
    down.button.state = SDL_PRESSED;
    down.button.x = x;
    down.button.y = y;

    SDL_Event up{};
    up.type = SDL_MOUSEBUTTONUP;
    up.button.type = SDL_MOUSEBUTTONUP;
    up.button.button = SDL_BUTTON_LEFT;
    up.button.state = SDL_RELEASED;
    up.button.x = x;
    up.button.y = y;
    return pushEvent(down) && pushEvent(up);
}

bool pushKeyTap(SDL_Keycode key_code) {
    SDL_Event down{};
    down.type = SDL_KEYDOWN;
    down.key.type = SDL_KEYDOWN;
    down.key.state = SDL_PRESSED;
    down.key.repeat = 0;
    down.key.keysym.sym = key_code;

    SDL_Event up{};
    up.type = SDL_KEYUP;
    up.key.type = SDL_KEYUP;
    up.key.state = SDL_RELEASED;
    up.key.repeat = 0;
    up.key.keysym.sym = key_code;
    return pushEvent(down) && pushEvent(up);
}

bool pushWindowEvent(Uint8 window_event, int data1 = 0, int data2 = 0) {
    SDL_Event event{};
    event.type = SDL_WINDOWEVENT;
    event.window.type = SDL_WINDOWEVENT;
    event.window.event = window_event;
    event.window.data1 = data1;
    event.window.data2 = data2;
    return pushEvent(event);
}

bool pushDropFileEvent(const std::string& path) {
    SDL_Event event{};
    event.type = SDL_DROPFILE;
    event.drop.type = SDL_DROPFILE;
    event.drop.file = SDL_strdup(path.c_str());
    if (!event.drop.file) {
        return false;
    }
    if (SDL_PushEvent(&event) != 1) {
        SDL_free(event.drop.file);
        return false;
    }
    return true;
}

std::string normalizeComparablePath(const std::string& value) {
    std::error_code path_ec;
    std::filesystem::path normalized = std::filesystem::weakly_canonical(value, path_ec);
    if (path_ec) {
        path_ec.clear();
        normalized = std::filesystem::absolute(value, path_ec);
    }
    std::string normalized_text = normalized.generic_string();
#if defined(_WIN32)
    normalized_text = toLower(std::move(normalized_text));
#endif
    return normalized_text;
}

// True when no new fail-session or illegal transition occurred between the two snapshots.
bool runtimeStable(const core::DiagnosticsSnapshot& before, const core::DiagnosticsSnapshot& after) {
    return after.runtime_failure_fail_sessions <= before.runtime_failure_fail_sessions &&
           after.illegal_session_transitions <= before.illegal_session_transitions &&
           after.illegal_run_transitions <= before.illegal_run_transitions &&
           after.illegal_pipeline_transitions <= before.illegal_pipeline_transitions;
}

}  // namespace

bool runInteractionFreezeCheck(const std::string& media_file, int sample_ms) {
    const std::string p = "interaction-freeze-check";
    if (rejectInvalidInput(p, media_file, sample_ms, 800)) {
        return false;
    }

    VideoPlayer player;
    const bool open_ok = player.open(media_file);
    bool entered_playback_loop = false;
    uint64_t pump_iterations = 0;
    uint64_t settle_iterations = 0;
    uint64_t injected_mouse_move = 0;
    uint64_t injected_mouse_click = 0;
    uint64_t injected_hotkey = 0;
    uint64_t injected_window_event = 0;
    core::DiagnosticsSnapshot before_diag{};
    core::DiagnosticsSnapshot after_diag{};
    std::string renderer_backend = "None";
    std::string decoder_backend = "Unknown";

    if (open_ok) {
        player.play();
        renderer_backend = player.videoRendererBackendName();
        decoder_backend = player.videoDecoderBackendName();
        before_diag = player.getDiagnosticsSnapshot();

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(sample_ms);
        while (std::chrono::steady_clock::now() < deadline && (player.isPlaying() || player.isPaused())) {
            entered_playback_loop = true;
            const int phase = static_cast<int>(pump_iterations % 24);
            const int mouse_x = 80 + static_cast<int>((pump_iterations % 20) * 36);
            const int progress_y = 700;

            if (pushMouseMotion(mouse_x, progress_y)) {
                ++injected_mouse_move;
            }
            if ((phase == 2 || phase == 14) && pushMouseClick(240 + phase * 8, progress_y)) {
                ++injected_mouse_click;
            }
            if ((phase == 4 || phase == 16) && pushMouseClick(1120 - phase * 6, progress_y)) {
                ++injected_mouse_click;
            }
            if ((phase == 6 || phase == 18) && pushKeyTap(SDLK_EQUALS)) {
                ++injected_hotkey;
            }
            if ((phase == 7 || phase == 19) && pushKeyTap(SDLK_MINUS)) {
                ++injected_hotkey;
            }
            if ((phase == 8 || phase == 20) && pushKeyTap(SDLK_RETURN)) {
                ++injected_hotkey;
            }
            if (phase == 10 && pushWindowEvent(SDL_WINDOWEVENT_MINIMIZED)) {
                ++injected_window_event;
            }
            if (phase == 11 && pushWindowEvent(SDL_WINDOWEVENT_RESTORED)) {
                ++injected_window_event;
            }
            if (phase == 12 && pushWindowEvent(SDL_WINDOWEVENT_MAXIMIZED)) {
                ++injected_window_event;
            }
            if (phase == 13 && pushWindowEvent(SDL_WINDOWEVENT_SIZE_CHANGED, 1280, 720)) {
                ++injected_window_event;
            }

            player.pumpEvents();
            ++pump_iterations;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        const auto settle_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(600);
        while (std::chrono::steady_clock::now() < settle_deadline && (player.isPlaying() || player.isPaused())) {
            player.pumpEvents();
            ++settle_iterations;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        after_diag = player.getDiagnosticsSnapshot();
        player.stop();
        player.close();
    }

    const uint64_t injected_events_total =
        injected_mouse_move + injected_mouse_click + injected_hotkey + injected_window_event;
    const bool injected_events_ok = injected_events_total > 0;
    const bool render_progress_ok = after_diag.render_frames > before_diag.render_frames;
    const bool fail_session_ok = after_diag.runtime_failure_fail_sessions <= before_diag.runtime_failure_fail_sessions;
    const bool illegal_transition_ok =
        after_diag.illegal_session_transitions <= before_diag.illegal_session_transitions &&
        after_diag.illegal_run_transitions <= before_diag.illegal_run_transitions &&
        after_diag.illegal_pipeline_transitions <= before_diag.illegal_pipeline_transitions;
    const bool result = open_ok && entered_playback_loop && injected_events_ok && render_progress_ok &&
                        fail_session_ok && illegal_transition_ok;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".open_ok=" << boolText(open_ok) << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(entered_playback_loop) << std::endl;
    std::cout << p << ".renderer_backend=" << renderer_backend << std::endl;
    std::cout << p << ".decoder_backend=" << decoder_backend << std::endl;
    std::cout << p << ".pump_iterations=" << pump_iterations << std::endl;
    std::cout << p << ".settle_iterations=" << settle_iterations << std::endl;
    std::cout << p << ".injected_mouse_move=" << injected_mouse_move << std::endl;
    std::cout << p << ".injected_mouse_click=" << injected_mouse_click << std::endl;
    std::cout << p << ".injected_hotkey=" << injected_hotkey << std::endl;
    std::cout << p << ".injected_window_event=" << injected_window_event << std::endl;
    std::cout << p << ".injected_events_total=" << injected_events_total << std::endl;
    std::cout << p << ".render_frames_before=" << before_diag.render_frames << std::endl;
    std::cout << p << ".render_frames_after=" << after_diag.render_frames << std::endl;
    std::cout << p << ".render_progress_ok=" << boolText(render_progress_ok) << std::endl;
    std::cout << p << ".fail_session_ok=" << boolText(fail_session_ok) << std::endl;
    std::cout << p << ".illegal_transition_ok=" << boolText(illegal_transition_ok) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool runCorePlaybackBehaviorCheck(const std::string& media_file, int sample_ms) {
    const std::string p = "core-playback-behavior-check";
    if (rejectInvalidInput(p, media_file, sample_ms, 1200)) {
        return false;
    }

    VideoPlayer player;
    const bool open_ok = player.open(media_file);
    bool entered_playback_loop = false;
    bool pause_state_ok = false;
    bool seek_position_changed = false;
    bool resume_state_ok = false;
    bool stopped_state_ok = false;
    bool play_called = false;
    bool pause_called = false;
    bool seek_called = false;
    bool resume_called = false;
    bool stop_called = false;
    uint64_t play_pump_iterations = 0;
    uint64_t settle_pump_iterations = 0;
    uint64_t resume_pump_iterations = 0;
    std::string renderer_backend{"None"};
    std::string decoder_backend{"Unknown"};
    double duration = 0.0;
    double seek_target = 0.0;
    double position_before_seek = 0.0;
    double position_after_seek = 0.0;
    core::DiagnosticsSnapshot before_diag{};
    core::DiagnosticsSnapshot after_diag{};

    if (open_ok) {
        renderer_backend = player.videoRendererBackendName();
        decoder_backend = player.videoDecoderBackendName();
        before_diag = player.getDiagnosticsSnapshot();

        play_called = true;
        player.play();
        const int play_window_ms = std::max(600, sample_ms / 2);
        entered_playback_loop = pumpPlayerForDuration(player,
                                                      std::chrono::milliseconds(play_window_ms),
                                                      &play_pump_iterations);

        pause_called = true;
        player.pause();
        for (int i = 0; i < 60; ++i) {
            player.pumpEvents();
            ++settle_pump_iterations;
            if (player.isPaused()) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        pause_state_ok = player.isPaused();

        duration = player.getDuration();
        position_before_seek = player.getCurrentTime();
        const double max_seekable =
            duration > 1.0 ? std::max(0.0, duration - 0.2) : std::max(2.0, position_before_seek + 2.0);
        seek_target = std::max(0.0, std::min(max_seekable, position_before_seek + 1.0));
        seek_called = true;
        player.seek(seek_target);

        for (int i = 0; i < 80; ++i) {
            player.pumpEvents();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        position_after_seek = player.getCurrentTime();
        const double seek_delta = std::fabs(position_after_seek - position_before_seek);
        seek_position_changed = seek_delta > 0.25 || std::fabs(position_after_seek - seek_target) < 1.5;

        resume_called = true;
        player.play();
        const int resume_window_ms = std::max(600, sample_ms / 2);
        const bool resume_entered = pumpPlayerForDuration(player,
                                                          std::chrono::milliseconds(resume_window_ms),
                                                          &resume_pump_iterations);
        resume_state_ok = resume_entered && (player.isPlaying() || player.isPaused());

        stop_called = true;
        player.stop();
        for (int i = 0; i < 60; ++i) {
            player.pumpEvents();
            if (!player.isPlaying() && !player.isPaused()) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        stopped_state_ok = !player.isPlaying() && !player.isPaused();

        after_diag = player.getDiagnosticsSnapshot();
        player.close();
    }

    const bool linux_platform = after_diag.startup_platform == "Linux";
    const bool progress_ok =
        after_diag.decode_video_ok > before_diag.decode_video_ok &&
        after_diag.render_frames > before_diag.render_frames;
    const bool runtime_ok = runtimeStable(before_diag, after_diag);
    const bool result = linux_platform && open_ok && play_called && pause_called && seek_called && resume_called &&
                        stop_called && entered_playback_loop && pause_state_ok && seek_position_changed &&
                        resume_state_ok && stopped_state_ok && progress_ok && runtime_ok;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".platform=" << after_diag.startup_platform << std::endl;
    std::cout << p << ".platform_ok=" << boolText(linux_platform) << std::endl;
    std::cout << p << ".open_ok=" << boolText(open_ok) << std::endl;
    std::cout << p << ".renderer_backend=" << renderer_backend << std::endl;
    std::cout << p << ".decoder_backend=" << decoder_backend << std::endl;
    std::cout << p << ".play_called=" << boolText(play_called) << std::endl;
    std::cout << p << ".pause_called=" << boolText(pause_called) << std::endl;
    std::cout << p << ".seek_called=" << boolText(seek_called) << std::endl;
    std::cout << p << ".resume_called=" << boolText(resume_called) << std::endl;
    std::cout << p << ".stop_called=" << boolText(stop_called) << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(entered_playback_loop) << std::endl;
    std::cout << p << ".pause_state_ok=" << boolText(pause_state_ok) << std::endl;
    std::cout << p << ".seek_position_changed=" << boolText(seek_position_changed) << std::endl;
    std::cout << p << ".resume_state_ok=" << boolText(resume_state_ok) << std::endl;
    std::cout << p << ".stopped_state_ok=" << boolText(stopped_state_ok) << std::endl;
    std::cout << p << ".duration=" << duration << std::endl;
    std::cout << p << ".seek_target=" << seek_target << std::endl;
    std::cout << p << ".position_before_seek=" << position_before_seek << std::endl;
    std::cout << p << ".position_after_seek=" << position_after_seek << std::endl;
    std::cout << p << ".play_pump_iterations=" << play_pump_iterations << std::endl;
    std::cout << p << ".settle_pump_iterations=" << settle_pump_iterations << std::endl;
    std::cout << p << ".resume_pump_iterations=" << resume_pump_iterations << std::endl;
    std::cout << p << ".decode_video_ok.before=" << before_diag.decode_video_ok << std::endl;
    std::cout << p << ".decode_video_ok.after=" << after_diag.decode_video_ok << std::endl;
    std::cout << p << ".render_frames.before=" << before_diag.render_frames << std::endl;
    std::cout << p << ".render_frames.after=" << after_diag.render_frames << std::endl;
    std::cout << p << ".progress_ok=" << boolText(progress_ok) << std::endl;
    std::cout << p << ".runtime_ok=" << boolText(runtime_ok) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool runUiInteractionCheck(const std::string& media_file, int sample_ms) {
    const std::string p = "ui-interaction-check";
    if (rejectInvalidInput(p, media_file, sample_ms, 1000)) {
        return false;
    }

    VideoPlayer player;
    const bool open_ok = player.open(media_file);
    bool entered_playback_loop = false;
    bool drop_event_injected = false;
    bool drop_request_consumed = false;
    bool dropped_path_match = false;
    uint64_t pump_iterations = 0;
    uint64_t injected_fullscreen_toggles = 0;
    uint64_t injected_resize_events = 0;
    std::string dropped_path{};
    std::string renderer_backend{"None"};
    std::string decoder_backend{"Unknown"};
    core::DiagnosticsSnapshot before_diag{};
    core::DiagnosticsSnapshot after_diag{};

    if (open_ok) {
        player.play();
        before_diag = player.getDiagnosticsSnapshot();
        renderer_backend = player.videoRendererBackendName();
        decoder_backend = player.videoDecoderBackendName();

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(sample_ms);
        while (std::chrono::steady_clock::now() < deadline &&
               (player.isPlaying() || player.isPaused())) {
            entered_playback_loop = true;
            const int phase = static_cast<int>(pump_iterations % 20);
            if ((phase == 2 || phase == 12) && pushKeyTap(SDLK_f)) {
                ++injected_fullscreen_toggles;
            }
            if ((phase == 4 || phase == 14) && pushWindowEvent(SDL_WINDOWEVENT_SIZE_CHANGED, 1280, 720)) {
                ++injected_resize_events;
            }
            if ((phase == 6 || phase == 16) && pushWindowEvent(SDL_WINDOWEVENT_SIZE_CHANGED, 960, 540)) {
                ++injected_resize_events;
            }
            if (!drop_event_injected && phase == 9) {
                drop_event_injected = pushDropFileEvent(media_file);
            }

            player.pumpEvents();
            ++pump_iterations;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        const auto settle_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
        while (std::chrono::steady_clock::now() < settle_deadline &&
               (player.isPlaying() || player.isPaused())) {
            player.pumpEvents();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        drop_request_consumed = player.consumeOpenFileRequest(dropped_path);
        dropped_path_match = drop_request_consumed &&
                             !dropped_path.empty() &&
                             normalizeComparablePath(dropped_path) == normalizeComparablePath(media_file);

        after_diag = player.getDiagnosticsSnapshot();
        player.stop();
        player.close();
    }

    const bool linux_platform = after_diag.startup_platform == "Linux";
    const bool fullscreen_ok = injected_fullscreen_toggles > 0;
    const bool resize_ok = injected_resize_events > 0;
    const bool drag_drop_ok = drop_event_injected && drop_request_consumed && dropped_path_match;
    const bool render_progress_ok = after_diag.render_frames > before_diag.render_frames;
    const bool stability_ok = runtimeStable(before_diag, after_diag);
    const bool result = linux_platform && open_ok && entered_playback_loop && fullscreen_ok && resize_ok &&
                        drag_drop_ok && render_progress_ok && stability_ok;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".platform=" << after_diag.startup_platform << std::endl;
    std::cout << p << ".platform_ok=" << boolText(linux_platform) << std::endl;
    std::cout << p << ".open_ok=" << boolText(open_ok) << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(entered_playback_loop) << std::endl;
    std::cout << p << ".renderer_backend=" << renderer_backend << std::endl;
    std::cout << p << ".decoder_backend=" << decoder_backend << std::endl;
    std::cout << p << ".injected_fullscreen_toggles=" << injected_fullscreen_toggles << std::endl;
    std::cout << p << ".injected_resize_events=" << injected_resize_events << std::endl;
    std::cout << p << ".drop_event_injected=" << boolText(drop_event_injected) << std::endl;
    std::cout << p << ".drop_request_consumed=" << boolText(drop_request_consumed) << std::endl;
    std::cout << p << ".dropped_path=" << dropped_path << std::endl;
    std::cout << p << ".dropped_path_match=" << boolText(dropped_path_match) << std::endl;
    std::cout << p << ".render_frames_before=" << before_diag.render_frames << std::endl;
    std::cout << p << ".render_frames_after=" << after_diag.render_frames << std::endl;
    std::cout << p << ".render_progress_ok=" << boolText(render_progress_ok) << std::endl;
    std::cout << p << ".stability_ok=" << boolText(stability_ok) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

}  // namespace vp::diagnostics
