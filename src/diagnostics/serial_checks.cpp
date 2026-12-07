#include "diagnostics/serial_checks.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <system_error>
#include <thread>
#include <vector>

#include "diagnostics/diagnostic_support.h"
#include "video_player.h"

namespace vp::diagnostics {

namespace {

const char* boolText(bool value) {
    return value ? "true" : "false";
}

bool isRegularFile(const std::string& path) {
    std::error_code ec;
    const std::filesystem::path fs_path(path);
    return std::filesystem::exists(fs_path, ec) && !ec &&
           std::filesystem::is_regular_file(fs_path, ec) && !ec;
}

bool pumpFor(VideoPlayer& player, int ms) {
    return pumpPlayerForDuration(player, std::chrono::milliseconds(ms));
}

}  // namespace

bool runSeekBurstSerialCheck(const std::string& media_file, int seek_count) {
    const std::string p = "seek-burst-serial-check";
    if (!isRegularFile(media_file) || seek_count < 2 || seek_count > 24) {
        std::cout << p << ".path=" << media_file << std::endl;
        std::cout << p << ".seek_count=" << seek_count << std::endl;
        std::cout << p << ".result=FAIL" << std::endl;
        return false;
    }

    const std::vector<double> seek_ratios{0.12, 0.58, 0.28, 0.66, 0.22, 0.6, 0.35, 0.7};
    constexpr double kSeekToleranceSeconds = 1.2;
    constexpr uint64_t kSettleStaleDeltaMax = 2;

    VideoPlayer player;
    const bool open_ok = player.open(media_file);

    bool entered_playback_loop = false;
    double duration = 0.0;
    int seek_ops_executed = 0;
    int seek_position_ok_count = 0;
    int serial_advance_count = 0;
    double last_seek_target = 0.0;
    double last_seek_position = 0.0;

    uint64_t boundary_stale_total_delta = 0;
    uint64_t boundary_stale_render_delta = 0;
    uint64_t boundary_stale_audio_submit_delta = 0;
    uint64_t fail_session_events = 0;

    core::DiagnosticsSnapshot baseline_diag{};
    core::DiagnosticsSnapshot last_seek_diag{};
    core::DiagnosticsSnapshot settled_diag{};

    if (open_ok) {
        player.play();
        entered_playback_loop = pumpFor(player, 900);
        duration = player.getDuration();
        baseline_diag = player.getDiagnosticsSnapshot();
        last_seek_diag = baseline_diag;
        settled_diag = baseline_diag;

        if (entered_playback_loop && duration > 2.0) {
            for (int i = 0; i < seek_count; ++i) {
                const core::DiagnosticsSnapshot before_seek = player.getDiagnosticsSnapshot();
                const double ratio = seek_ratios[static_cast<size_t>(i) % seek_ratios.size()];
                const double target = std::clamp(duration * ratio, 0.0, std::max(0.0, duration - 0.05));
                player.seek(target);
                pumpFor(player, 260);
                const core::DiagnosticsSnapshot after_seek = player.getDiagnosticsSnapshot();

                ++seek_ops_executed;
                last_seek_target = target;
                last_seek_position = player.getCurrentTime();

                if (std::abs(last_seek_position - target) <= kSeekToleranceSeconds) {
                    ++seek_position_ok_count;
                }
                if (after_seek.timeline_serial > before_seek.timeline_serial) {
                    ++serial_advance_count;
                }

                boundary_stale_total_delta += counterDelta(staleDropTotal(after_seek), staleDropTotal(before_seek));
                boundary_stale_render_delta += counterDelta(after_seek.stale_render_frames_dropped,
                                                           before_seek.stale_render_frames_dropped);
                boundary_stale_audio_submit_delta += counterDelta(after_seek.stale_audio_submit_frames_dropped,
                                                                 before_seek.stale_audio_submit_frames_dropped);
                fail_session_events += counterDelta(after_seek.runtime_failure_fail_sessions,
                                                    before_seek.runtime_failure_fail_sessions);
                last_seek_diag = after_seek;
            }

            pumpFor(player, 700);
            settled_diag = player.getDiagnosticsSnapshot();
        }

        player.stop();
        player.close();
    }

    const uint64_t settled_stale_total_delta =
        counterDelta(staleDropTotal(settled_diag), staleDropTotal(last_seek_diag));
    const uint64_t settled_stale_render_delta =
        counterDelta(settled_diag.stale_render_frames_dropped, last_seek_diag.stale_render_frames_dropped);
    const uint64_t settled_stale_audio_submit_delta =
        counterDelta(settled_diag.stale_audio_submit_frames_dropped, last_seek_diag.stale_audio_submit_frames_dropped);
    const uint64_t illegal_transition_total = illegalTransitionTotal(settled_diag);
    const bool seek_position_ok = seek_ops_executed > 0 && (seek_position_ok_count + 1) >= seek_ops_executed;
    const bool serial_advance_ok = seek_ops_executed > 0 && serial_advance_count == seek_ops_executed;
    const bool stale_settle_ok = settled_stale_total_delta <= kSettleStaleDeltaMax;
    const bool old_output_settle_ok = settled_stale_render_delta == 0 && settled_stale_audio_submit_delta == 0;
    const bool fail_session_transition_ok =
        settled_diag.runtime_failure_fail_sessions == 0 || illegal_transition_total == 0;
    const bool result = open_ok && entered_playback_loop && seek_ops_executed == seek_count && seek_position_ok &&
                        serial_advance_ok && stale_settle_ok && old_output_settle_ok &&
                        fail_session_transition_ok && illegal_transition_total == 0;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".seek_count=" << seek_count << std::endl;
    std::cout << p << ".open_ok=" << boolText(open_ok) << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(entered_playback_loop) << std::endl;
    std::cout << p << ".duration=" << duration << std::endl;
    std::cout << p << ".seek_ops_executed=" << seek_ops_executed << std::endl;
    std::cout << p << ".seek_position_ok_count=" << seek_position_ok_count << std::endl;
    std::cout << p << ".serial_advance_count=" << serial_advance_count << std::endl;
    std::cout << p << ".last_seek_target=" << last_seek_target << std::endl;
    std::cout << p << ".last_seek_position=" << last_seek_position << std::endl;
    std::cout << p << ".baseline_timeline_serial=" << baseline_diag.timeline_serial << std::endl;
    std::cout << p << ".last_seek_timeline_serial=" << last_seek_diag.timeline_serial << std::endl;
    std::cout << p << ".settled_timeline_serial=" << settled_diag.timeline_serial << std::endl;
    std::cout << p << ".boundary_stale_total_delta=" << boundary_stale_total_delta << std::endl;
    std::cout << p << ".boundary_stale_render_delta=" << boundary_stale_render_delta << std::endl;
    std::cout << p << ".boundary_stale_audio_submit_delta=" << boundary_stale_audio_submit_delta << std::endl;
    std::cout << p << ".settled_stale_total_delta=" << settled_stale_total_delta << std::endl;
    std::cout << p << ".settled_stale_render_delta=" << settled_stale_render_delta << std::endl;
    std::cout << p << ".settled_stale_audio_submit_delta=" << settled_stale_audio_submit_delta << std::endl;
    std::cout << p << ".runtime_failure_stop_requests=" << settled_diag.runtime_failure_stop_requests << std::endl;
    std::cout << p << ".runtime_failure_fail_sessions=" << settled_diag.runtime_failure_fail_sessions << std::endl;
    std::cout << p << ".fail_session_events=" << fail_session_events << std::endl;
    std::cout << p << ".illegal_session_transitions=" << settled_diag.illegal_session_transitions << std::endl;
    std::cout << p << ".illegal_run_transitions=" << settled_diag.illegal_run_transitions << std::endl;
    std::cout << p << ".illegal_pipeline_transitions=" << settled_diag.illegal_pipeline_transitions << std::endl;
    std::cout << p << ".illegal_transition_total=" << illegal_transition_total << std::endl;
    std::cout << p << ".seek_position_ok=" << boolText(seek_position_ok) << std::endl;
    std::cout << p << ".serial_advance_ok=" << boolText(serial_advance_ok) << std::endl;
    std::cout << p << ".stale_settle_ok=" << boolText(stale_settle_ok) << std::endl;
    std::cout << p << ".old_output_settle_ok=" << boolText(old_output_settle_ok) << std::endl;
    std::cout << p << ".fail_session_transition_ok=" << boolText(fail_session_transition_ok) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool runPausedSeekSerialCheck(const std::string& media_file, int seek_count) {
    const std::string p = "paused-seek-serial-check";
    if (!isRegularFile(media_file) || seek_count < 2 || seek_count > 16) {
        std::cout << p << ".path=" << media_file << std::endl;
        std::cout << p << ".seek_count=" << seek_count << std::endl;
        std::cout << p << ".result=FAIL" << std::endl;
        return false;
    }

    const std::vector<double> seek_ratios{0.2, 0.72, 0.35, 0.62, 0.5, 0.1};
    constexpr double kSeekToleranceSeconds = 0.95;
    constexpr uint64_t kSettleStaleDeltaMax = 1;

    VideoPlayer player;
    const bool open_ok = player.open(media_file);

    bool entered_playback_loop = false;
    bool pause_ok = false;
    bool paused_retained = true;
    double duration = 0.0;
    int seek_ops_executed = 0;
    int seek_position_ok_count = 0;
    int serial_advance_count = 0;
    double last_seek_target = 0.0;
    double last_seek_position = 0.0;

    uint64_t boundary_stale_total_delta = 0;
    uint64_t boundary_stale_paused_render_delta = 0;
    uint64_t boundary_stale_audio_submit_delta = 0;

    core::DiagnosticsSnapshot baseline_diag{};
    core::DiagnosticsSnapshot last_seek_diag{};
    core::DiagnosticsSnapshot settled_diag{};

    if (open_ok) {
        player.play();
        entered_playback_loop = pumpFor(player, 900);
        duration = player.getDuration();
        baseline_diag = player.getDiagnosticsSnapshot();
        last_seek_diag = baseline_diag;
        settled_diag = baseline_diag;

        if (entered_playback_loop && duration > 2.0) {
            player.pause();
            pause_ok = player.isPaused();
            paused_retained = pause_ok;
            pumpFor(player, 160);

            for (int i = 0; i < seek_count; ++i) {
                const core::DiagnosticsSnapshot before_seek = player.getDiagnosticsSnapshot();
                const double ratio = seek_ratios[static_cast<size_t>(i) % seek_ratios.size()];
                const double target = std::clamp(duration * ratio, 0.0, std::max(0.0, duration - 0.05));
                player.seek(target);
                pumpFor(player, 240);
                const core::DiagnosticsSnapshot after_seek = player.getDiagnosticsSnapshot();

                ++seek_ops_executed;
                paused_retained = paused_retained && player.isPaused();
                last_seek_target = target;
                last_seek_position = player.getCurrentTime();

                if (std::abs(last_seek_position - target) <= kSeekToleranceSeconds) {
                    ++seek_position_ok_count;
                }
                if (after_seek.timeline_serial > before_seek.timeline_serial) {
                    ++serial_advance_count;
                }

                boundary_stale_total_delta += counterDelta(staleDropTotal(after_seek), staleDropTotal(before_seek));
                boundary_stale_paused_render_delta += counterDelta(after_seek.stale_paused_render_frames_dropped,
                                                                  before_seek.stale_paused_render_frames_dropped);
                boundary_stale_audio_submit_delta += counterDelta(after_seek.stale_audio_submit_frames_dropped,
                                                                 before_seek.stale_audio_submit_frames_dropped);
                last_seek_diag = after_seek;
            }

            pumpFor(player, 500);
            settled_diag = player.getDiagnosticsSnapshot();
        }

        player.stop();
        player.close();
    }

    const uint64_t settled_stale_total_delta =
        counterDelta(staleDropTotal(settled_diag), staleDropTotal(last_seek_diag));
    const uint64_t settled_stale_paused_render_delta =
        counterDelta(settled_diag.stale_paused_render_frames_dropped, last_seek_diag.stale_paused_render_frames_dropped);
    const uint64_t settled_stale_audio_submit_delta =
        counterDelta(settled_diag.stale_audio_submit_frames_dropped, last_seek_diag.stale_audio_submit_frames_dropped);
    const uint64_t illegal_transition_total = illegalTransitionTotal(settled_diag);
    const bool seek_position_ok = seek_ops_executed > 0 && seek_position_ok_count == seek_ops_executed;
    const bool serial_advance_ok = seek_ops_executed > 0 && serial_advance_count == seek_ops_executed;
    const bool stale_settle_ok = settled_stale_total_delta <= kSettleStaleDeltaMax;
    const bool old_output_settle_ok = settled_stale_audio_submit_delta == 0;
    const bool fail_session_transition_ok =
        settled_diag.runtime_failure_fail_sessions == 0 || illegal_transition_total == 0;
    const bool result = open_ok && entered_playback_loop && pause_ok && paused_retained &&
                        seek_ops_executed == seek_count && seek_position_ok && serial_advance_ok &&
                        stale_settle_ok && old_output_settle_ok && fail_session_transition_ok &&
                        illegal_transition_total == 0;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".seek_count=" << seek_count << std::endl;
    std::cout << p << ".open_ok=" << boolText(open_ok) << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(entered_playback_loop) << std::endl;
    std::cout << p << ".pause_ok=" << boolText(pause_ok) << std::endl;
    std::cout << p << ".paused_retained=" << boolText(paused_retained) << std::endl;
    std::cout << p << ".duration=" << duration << std::endl;
    std::cout << p << ".seek_ops_executed=" << seek_ops_executed << std::endl;
    std::cout << p << ".seek_position_ok_count=" << seek_position_ok_count << std::endl;
    std::cout << p << ".serial_advance_count=" << serial_advance_count << std::endl;
    std::cout << p << ".last_seek_target=" << last_seek_target << std::endl;
    std::cout << p << ".last_seek_position=" << last_seek_position << std::endl;
    std::cout << p << ".baseline_timeline_serial=" << baseline_diag.timeline_serial << std::endl;
    std::cout << p << ".last_seek_timeline_serial=" << last_seek_diag.timeline_serial << std::endl;
    std::cout << p << ".settled_timeline_serial=" << settled_diag.timeline_serial << std::endl;
    std::cout << p << ".boundary_stale_total_delta=" << boundary_stale_total_delta << std::endl;
    std::cout << p << ".boundary_stale_paused_render_delta=" << boundary_stale_paused_render_delta << std::endl;
    std::cout << p << ".boundary_stale_audio_submit_delta=" << boundary_stale_audio_submit_delta << std::endl;
    std::cout << p << ".settled_stale_total_delta=" << settled_stale_total_delta << std::endl;
    std::cout << p << ".settled_stale_paused_render_delta=" << settled_stale_paused_render_delta << std::endl;
    std::cout << p << ".settled_stale_audio_submit_delta=" << settled_stale_audio_submit_delta << std::endl;
    std::cout << p << ".runtime_failure_stop_requests=" << settled_diag.runtime_failure_stop_requests << std::endl;
    std::cout << p << ".runtime_failure_fail_sessions=" << settled_diag.runtime_failure_fail_sessions << std::endl;
    std::cout << p << ".illegal_session_transitions=" << settled_diag.illegal_session_transitions << std::endl;
    std::cout << p << ".illegal_run_transitions=" << settled_diag.illegal_run_transitions << std::endl;
    std::cout << p << ".illegal_pipeline_transitions=" << settled_diag.illegal_pipeline_transitions << std::endl;
    std::cout << p << ".illegal_transition_total=" << illegal_transition_total << std::endl;
    std::cout << p << ".seek_position_ok=" << boolText(seek_position_ok) << std::endl;
    std::cout << p << ".serial_advance_ok=" << boolText(serial_advance_ok) << std::endl;
    std::cout << p << ".stale_settle_ok=" << boolText(stale_settle_ok) << std::endl;
    std::cout << p << ".old_output_settle_ok=" << boolText(old_output_settle_ok) << std::endl;
    std::cout << p << ".fail_session_transition_ok=" << boolText(fail_session_transition_ok) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool runCloseReopenSerialCheck(const std::string& media_file, int sample_ms) {
    const std::string p = "close-reopen-serial-check";
    if (!isRegularFile(media_file) || sample_ms < 400) {
        std::cout << p << ".path=" << media_file << std::endl;
        std::cout << p << ".sample_ms=" << sample_ms << std::endl;
        std::cout << p << ".result=FAIL" << std::endl;
        return false;
    }

    VideoPlayer player;
    const bool first_open_ok = player.open(media_file);

    bool first_entered_playback_loop = false;
    bool first_close_ok = false;
    bool second_open_ok = false;
    bool second_entered_playback_loop = false;
    bool second_rendered_ok = false;
    double duration = 0.0;

    core::DiagnosticsSnapshot first_session_diag{};
    core::DiagnosticsSnapshot second_session_diag{};

    if (first_open_ok) {
        player.play();
        first_entered_playback_loop = pumpFor(player, sample_ms);
        duration = player.getDuration();

        if (first_entered_playback_loop && duration > 2.0) {
            player.seek(duration * 0.55);
            pumpFor(player, 220);
            player.seek(duration * 0.25);
            pumpFor(player, 220);
        }

        first_session_diag = player.getDiagnosticsSnapshot();
        player.stop();
        player.close();
        first_close_ok = true;

        second_open_ok = player.open(media_file);
        if (second_open_ok) {
            player.play();
            second_entered_playback_loop = pumpFor(player, sample_ms);
            second_session_diag = player.getDiagnosticsSnapshot();
            second_rendered_ok = second_session_diag.render_frames > 0;
            player.stop();
            player.close();
        }
    }

    const uint64_t first_session_stale_total = staleDropTotal(first_session_diag);
    const uint64_t second_session_stale_total = staleDropTotal(second_session_diag);
    const uint64_t first_illegal_transition_total = illegalTransitionTotal(first_session_diag);
    const uint64_t second_illegal_transition_total = illegalTransitionTotal(second_session_diag);
    const bool reopen_stale_reset_ok = second_session_stale_total <= 2 &&
                                       second_session_diag.stale_render_frames_dropped == 0 &&
                                       second_session_diag.stale_audio_submit_frames_dropped == 0;
    const bool reopen_failure_reset_ok = second_session_diag.runtime_failure_stop_requests == 0 &&
                                         second_session_diag.runtime_failure_fail_sessions == 0;
    const bool fail_session_transition_ok =
        second_session_diag.runtime_failure_fail_sessions == 0 || second_illegal_transition_total == 0;
    const bool result = first_open_ok && first_entered_playback_loop && first_close_ok && second_open_ok &&
                        second_entered_playback_loop && second_rendered_ok && reopen_stale_reset_ok &&
                        reopen_failure_reset_ok && fail_session_transition_ok &&
                        first_illegal_transition_total == 0 && second_illegal_transition_total == 0;

    const std::string sp = p + ".second_session";
    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".first_open_ok=" << boolText(first_open_ok) << std::endl;
    std::cout << p << ".first_entered_playback_loop=" << boolText(first_entered_playback_loop) << std::endl;
    std::cout << p << ".first_close_ok=" << boolText(first_close_ok) << std::endl;
    std::cout << p << ".second_open_ok=" << boolText(second_open_ok) << std::endl;
    std::cout << p << ".second_entered_playback_loop=" << boolText(second_entered_playback_loop) << std::endl;
    std::cout << p << ".second_rendered_ok=" << boolText(second_rendered_ok) << std::endl;
    std::cout << p << ".duration=" << duration << std::endl;
    std::cout << p << ".first_session_timeline_serial=" << first_session_diag.timeline_serial << std::endl;
    std::cout << sp << "_timeline_serial=" << second_session_diag.timeline_serial << std::endl;
    std::cout << p << ".first_session_stale_total=" << first_session_stale_total << std::endl;
    std::cout << p << ".first_session_illegal_transition_total=" << first_illegal_transition_total << std::endl;
    std::cout << sp << "_stale_total=" << second_session_stale_total << std::endl;
    std::cout << sp << "_stale_render_frames_dropped=" << second_session_diag.stale_render_frames_dropped
              << std::endl;
    std::cout << sp << "_stale_audio_submit_frames_dropped="
              << second_session_diag.stale_audio_submit_frames_dropped << std::endl;
    std::cout << sp << "_runtime_failure_stop_requests=" << second_session_diag.runtime_failure_stop_requests
              << std::endl;
    std::cout << sp << "_runtime_failure_fail_sessions=" << second_session_diag.runtime_failure_fail_sessions
              << std::endl;
    std::cout << sp << "_illegal_session_transitions=" << second_session_diag.illegal_session_transitions
              << std::endl;
    std::cout << sp << "_illegal_run_transitions=" << second_session_diag.illegal_run_transitions << std::endl;
    std::cout << sp << "_illegal_pipeline_transitions=" << second_session_diag.illegal_pipeline_transitions
              << std::endl;
    std::cout << sp << "_illegal_transition_total=" << second_illegal_transition_total << std::endl;
    std::cout << p << ".reopen_stale_reset_ok=" << boolText(reopen_stale_reset_ok) << std::endl;
    std::cout << p << ".reopen_failure_reset_ok=" << boolText(reopen_failure_reset_ok) << std::endl;
    std::cout << p << ".fail_session_transition_ok=" << boolText(fail_session_transition_ok) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool runSerialFailSessionRegressionCheck(const std::string& media_file,
                                         int seek_burst_count,
                                         int paused_seek_count,
                                         int close_reopen_sample_ms) {
    const bool seek_burst_ok = runSeekBurstSerialCheck(media_file, seek_burst_count);
    const bool paused_seek_ok = runPausedSeekSerialCheck(media_file, paused_seek_count);
    const bool close_reopen_ok = runCloseReopenSerialCheck(media_file, close_reopen_sample_ms);
    const int pass_count = (seek_burst_ok ? 1 : 0) + (paused_seek_ok ? 1 : 0) + (close_reopen_ok ? 1 : 0);
    const bool result = seek_burst_ok && paused_seek_ok && close_reopen_ok;

    const std::string p = "serial-failsession-regression-check";
    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".seek_burst_count=" << seek_burst_count << std::endl;
    std::cout << p << ".paused_seek_count=" << paused_seek_count << std::endl;
    std::cout << p << ".close_reopen_sample_ms=" << close_reopen_sample_ms << std::endl;
    std::cout << p << ".seek_burst_ok=" << boolText(seek_burst_ok) << std::endl;
    std::cout << p << ".paused_seek_ok=" << boolText(paused_seek_ok) << std::endl;
    std::cout << p << ".close_reopen_ok=" << boolText(close_reopen_ok) << std::endl;
    std::cout << p << ".pass_count=" << pass_count << std::endl;
    std::cout << p << ".total_count=3" << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool runForcedFailSessionCheck(const std::string& media_file, int sample_ms) {
    const std::string p = "forced-failsession-check";
    if (!isRegularFile(media_file) || sample_ms < 500) {
        std::cout << p << ".path=" << media_file << std::endl;
        std::cout << p << ".sample_ms=" << sample_ms << std::endl;
        std::cout << p << ".result=FAIL" << std::endl;
        return false;
    }

    ScopedEnvOverride force_fail_session("MVP_FORCE_FAIL_SESSION_ON_VIDEO_DECODE", "1");

    VideoPlayer player;
    const bool open_ok = player.open(media_file);

    bool entered_playback_loop = false;
    bool fail_session_observed = false;
    bool stopped_after_failure = false;
    int pump_iterations = 0;

    core::DiagnosticsSnapshot first_failure_diag{};
    core::DiagnosticsSnapshot settled_diag{};

    if (open_ok) {
        player.play();
        entered_playback_loop = player.isPlaying() || player.isPaused();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(sample_ms);
        while (std::chrono::steady_clock::now() < deadline) {
            player.pumpEvents();
            ++pump_iterations;

            const bool active = player.isPlaying() || player.isPaused();
            entered_playback_loop = entered_playback_loop || active;
            settled_diag = player.getDiagnosticsSnapshot();

            if (!fail_session_observed && settled_diag.runtime_failure_fail_sessions > 0) {
                fail_session_observed = true;
                first_failure_diag = settled_diag;
                entered_playback_loop = true;
            }

            if (fail_session_observed && !active) {
                stopped_after_failure = true;
                break;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        if (fail_session_observed && !stopped_after_failure) {
            const auto settle_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
            while (std::chrono::steady_clock::now() < settle_deadline) {
                player.pumpEvents();
                ++pump_iterations;
                settled_diag = player.getDiagnosticsSnapshot();
                if (!player.isPlaying() && !player.isPaused()) {
                    stopped_after_failure = true;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }

        if (!fail_session_observed) {
            first_failure_diag = settled_diag;
        }

        player.stop();
        player.close();
    }

    const uint64_t illegal_transition_total = illegalTransitionTotal(settled_diag);
    const bool fail_session_count_ok = settled_diag.runtime_failure_fail_sessions >= 1;
    const bool fail_stop_count_ok = settled_diag.runtime_failure_stop_requests >= 1;
    const bool fail_session_transition_ok = !fail_session_count_ok || illegal_transition_total == 0;
    const bool result = open_ok && entered_playback_loop && fail_session_observed && fail_session_count_ok &&
                        fail_stop_count_ok && stopped_after_failure && fail_session_transition_ok;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".open_ok=" << boolText(open_ok) << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(entered_playback_loop) << std::endl;
    std::cout << p << ".fail_session_observed=" << boolText(fail_session_observed) << std::endl;
    std::cout << p << ".stopped_after_failure=" << boolText(stopped_after_failure) << std::endl;
    std::cout << p << ".pump_iterations=" << pump_iterations << std::endl;
    std::cout << p << ".first_failure_timeline_serial=" << first_failure_diag.timeline_serial << std::endl;
    std::cout << p << ".settled_timeline_serial=" << settled_diag.timeline_serial << std::endl;
    std::cout << p << ".runtime_failure_stop_requests=" << settled_diag.runtime_failure_stop_requests << std::endl;
    std::cout << p << ".runtime_failure_fail_sessions=" << settled_diag.runtime_failure_fail_sessions << std::endl;
    std::cout << p << ".illegal_session_transitions=" << settled_diag.illegal_session_transitions << std::endl;
    std::cout << p << ".illegal_run_transitions=" << settled_diag.illegal_run_transitions << std::endl;
    std::cout << p << ".illegal_pipeline_transitions=" << settled_diag.illegal_pipeline_transitions << std::endl;
    std::cout << p << ".illegal_transition_total=" << illegal_transition_total << std::endl;
    std::cout << p << ".fail_session_count_ok=" << boolText(fail_session_count_ok) << std::endl;
    std::cout << p << ".fail_stop_count_ok=" << boolText(fail_stop_count_ok) << std::endl;
    std::cout << p << ".fail_session_transition_ok=" << boolText(fail_session_transition_ok) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool runDeviceLostCheck(const std::string& media_file, int sample_ms) {
    const std::string p = "device-lost-check";
    if (!isRegularFile(media_file) || sample_ms < 1000) {
        std::cout << p << ".path=" << media_file << std::endl;
        std::cout << p << ".sample_ms=" << sample_ms << std::endl;
        std::cout << p << ".result=FAIL" << std::endl;
        return false;
    }

    ScopedEnvOverride force_renderer("MVP_RENDERER_BACKEND", "d3d11");
    ScopedEnvOverride force_device_lost("MVP_FORCE_RENDER_DEVICE_LOST", "1");

    VideoPlayer player;
    const bool open_ok = player.open(media_file);
    const std::string renderer = open_ok ? player.videoRendererBackendName() : std::string("none");

    bool played = false;
    bool stopped_after_failure = false;
    core::DiagnosticsSnapshot diag{};
    if (open_ok) {
        player.play();
        played = player.isPlaying();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(sample_ms);
        while (std::chrono::steady_clock::now() < deadline) {
            player.pumpEvents();
            diag = player.getDiagnosticsSnapshot();
            if (player.hasFailed() && !player.isPlaying() && !player.isPaused()) {
                stopped_after_failure = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        diag = player.getDiagnosticsSnapshot();
    }

    const bool failed = player.hasFailed();
    const std::string message = player.lastErrorMessage();
    const bool message_ok = message.find("render device lost") != std::string::npos;
    const uint64_t illegal_transition_total = illegalTransitionTotal(diag);
    const bool result = open_ok && renderer == "D3D11" && played && failed && stopped_after_failure && message_ok &&
                        diag.runtime_failure_fail_sessions == 1 && illegal_transition_total == 0;

    if (open_ok) {
        player.stop();
        player.close();
    }

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".open_ok=" << boolText(open_ok) << std::endl;
    std::cout << p << ".renderer=" << renderer << std::endl;
    std::cout << p << ".played=" << boolText(played) << std::endl;
    std::cout << p << ".failed=" << boolText(failed) << std::endl;
    std::cout << p << ".stopped_after_failure=" << boolText(stopped_after_failure) << std::endl;
    std::cout << p << ".message_ok=" << boolText(message_ok) << std::endl;
    std::cout << p << ".runtime_failure_fail_sessions=" << diag.runtime_failure_fail_sessions << std::endl;
    std::cout << p << ".illegal_transition_total=" << illegal_transition_total << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

}  // namespace vp::diagnostics
