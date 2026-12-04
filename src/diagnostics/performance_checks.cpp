#include "diagnostics/performance_checks.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <system_error>
#include <thread>

#include "diagnostics/backend_checks.h"
#include "diagnostics/backend_session.h"
#include "diagnostics/diagnostic_support.h"
#include "diagnostics/probe_report.h"
#include "video_player.h"

namespace vp::diagnostics {

namespace {

const char* boolText(bool value) {
    return value ? "true" : "false";
}

// Position progress and runtime state captured over one fixed playback window.
struct PlaybackWindowSample {
    bool open_ok{false};
    bool entered_playback_loop{false};
    bool still_playing_after_window{false};
    double start_position{0.0};
    double end_position{0.0};
    double advanced_seconds{0.0};
    double advance_ratio{0.0};
    core::DiagnosticsSnapshot diag{};
    std::string renderer_backend{"None"};
    std::string decoder_backend{"Unknown"};
};

PlaybackWindowSample samplePlaybackWindow(const std::string& media_file, int sample_ms) {
    const double sample_seconds = static_cast<double>(sample_ms) / 1000.0;
    PlaybackWindowSample s;
    VideoPlayer player;
    s.open_ok = player.open(media_file);
    if (s.open_ok) {
        player.play();
        s.start_position = player.getCurrentTime();
        s.entered_playback_loop = pumpPlayerForDuration(player, std::chrono::milliseconds(sample_ms));
        s.end_position = player.getCurrentTime();
        s.advanced_seconds = std::max(0.0, s.end_position - s.start_position);
        s.advance_ratio = sample_seconds > 0.0 ? s.advanced_seconds / sample_seconds : 0.0;
        s.still_playing_after_window = player.isPlaying();
        s.diag = player.getDiagnosticsSnapshot();
        s.renderer_backend = player.videoRendererBackendName();
        s.decoder_backend = player.videoDecoderBackendName();
        player.stop();
        player.close();
    }
    return s;
}

// Shared report block from open_ok through demux_queue_drop_packets.
void printPlaybackWindowFields(const std::string& p,
                               const PlaybackWindowSample& s,
                               bool progress_ok,
                               bool duration_ok,
                               bool late_drops_ok) {
    const core::DiagnosticsSnapshot& diag = s.diag;
    std::cout << p << ".open_ok=" << boolText(s.open_ok) << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(s.entered_playback_loop) << std::endl;
    std::cout << p << ".still_playing_after_window=" << boolText(s.still_playing_after_window) << std::endl;
    std::cout << p << ".renderer_backend=" << s.renderer_backend << std::endl;
    std::cout << p << ".decoder_backend=" << s.decoder_backend << std::endl;
    std::cout << p << ".audio_output_initialized=" << boolText(diag.audio_output_initialized) << std::endl;
    std::cout << p << ".video_only_fallback=" << boolText(diag.video_only_fallback) << std::endl;
    std::cout << p << ".clock_source=" << clockSourceName(diag.clock_source) << std::endl;
    std::cout << p << ".audio_device_open_attempted=" << boolText(diag.audio_device_open_attempted) << std::endl;
    std::cout << p << ".audio_init_latency_ms=" << diag.audio_init_latency_ms << std::endl;
    std::cout << p << ".audio_init_strategy=" << diag.audio_init_strategy << std::endl;
    std::cout << p << ".audio_init_detail=" << diag.audio_init_detail << std::endl;
    std::cout << p << ".timeline_serial=" << diag.timeline_serial << std::endl;
    std::cout << p << ".pending_seek_serial=" << diag.pending_seek_serial << std::endl;
    std::cout << p << ".ended_reason=" << endedReasonName(diag.ended_reason) << std::endl;
    std::cout << p << ".video_packet_queue_generation=" << diag.video_packet_queue_generation << std::endl;
    std::cout << p << ".audio_packet_queue_generation=" << diag.audio_packet_queue_generation << std::endl;
    std::cout << p << ".video_frame_queue_generation=" << diag.video_frame_queue_generation << std::endl;
    std::cout << p << ".audio_frame_queue_generation=" << diag.audio_frame_queue_generation << std::endl;
    std::cout << p << ".start_position=" << s.start_position << std::endl;
    std::cout << p << ".end_position=" << s.end_position << std::endl;
    std::cout << p << ".advanced_seconds=" << s.advanced_seconds << std::endl;
    std::cout << p << ".advance_ratio=" << s.advance_ratio << std::endl;
    std::cout << p << ".progress_ok=" << boolText(progress_ok) << std::endl;
    std::cout << p << ".duration_ok=" << boolText(duration_ok) << std::endl;
    std::cout << p << ".late_drops=" << diag.scheduler_late_drops << std::endl;
    std::cout << p << ".late_drops_ok=" << boolText(late_drops_ok) << std::endl;
    std::cout << p << ".demux_dropped_packets=" << diag.demux_dropped_packets << std::endl;
    std::cout << p << ".demux_ignored_packets=" << diag.demux_ignored_packets << std::endl;
    std::cout << p << ".demux_queue_drop_packets=" << diag.demux_queue_drop_packets << std::endl;
}

void printInvalidSample(const std::string& p, const std::string& media_file, int sample_ms) {
    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".result=FAIL" << std::endl;
}

bool probeDurationCovers(const ProbeReport& probe, double sample_seconds) {
    return probe.duration <= 0.0 || probe.duration >= sample_seconds + 1.0;
}

}  // namespace

bool runPerformanceLogCheck(const std::string& media_file, int sample_ms) {
    const std::string p = "performance-log-check";
    std::error_code ec;
    const std::filesystem::path media_path(media_file);
    if (!std::filesystem::exists(media_path, ec) || ec ||
        !std::filesystem::is_regular_file(media_path, ec) || ec ||
        sample_ms < 500) {
        printInvalidSample(p, media_file, sample_ms);
        return false;
    }

    VideoPlayer player;
    const bool open_ok = player.open(media_file);
    bool entered_playback_loop = false;
    double cpu_avg_percent = 0.0;
    double wall_seconds = 0.0;
    unsigned int logical_cores = std::max(1u, std::thread::hardware_concurrency());
    core::PlaybackInfo info{};
    core::DiagnosticsSnapshot diag{};
    std::string renderer_backend = "None";
    std::string decoder_backend = "Unknown";

    if (open_ok) {
        player.play();
        const auto wall_start = std::chrono::steady_clock::now();
        const std::clock_t cpu_start = std::clock();
        entered_playback_loop = pumpPlayerForDuration(player, std::chrono::milliseconds(sample_ms));
        const auto wall_end = std::chrono::steady_clock::now();
        const std::clock_t cpu_end = std::clock();

        wall_seconds = std::max(0.001,
            std::chrono::duration_cast<std::chrono::duration<double>>(wall_end - wall_start).count());
        const double cpu_seconds = static_cast<double>(cpu_end - cpu_start) / static_cast<double>(CLOCKS_PER_SEC);
        cpu_avg_percent = (cpu_seconds / wall_seconds) * 100.0;

        info = player.getInfo();
        diag = player.getDiagnosticsSnapshot();
        renderer_backend = player.videoRendererBackendName();
        decoder_backend = player.videoDecoderBackendName();
        player.stop();
        player.close();
    }

    const bool result = open_ok && entered_playback_loop && diag.render_frames > 0;
    const double copy_back_time_ms = static_cast<double>(diag.video_copy_back_time_us_total) / 1000.0;
    const double swscale_time_ms = static_cast<double>(diag.video_swscale_time_us_total) / 1000.0;
    const double copy_back_ratio_percent =
        wall_seconds > 0.0 ? (static_cast<double>(diag.video_copy_back_time_us_total) / (wall_seconds * 1000000.0)) * 100.0
                           : 0.0;
    const double swscale_ratio_percent =
        wall_seconds > 0.0 ? (static_cast<double>(diag.video_swscale_time_us_total) / (wall_seconds * 1000000.0)) * 100.0
                           : 0.0;
    const double copy_back_avg_ms =
        diag.video_copy_back_frames > 0 ? copy_back_time_ms / static_cast<double>(diag.video_copy_back_frames) : 0.0;
    const double swscale_avg_ms =
        diag.video_swscale_frames > 0 ? swscale_time_ms / static_cast<double>(diag.video_swscale_frames) : 0.0;
    const double display_copy_time_ms = static_cast<double>(diag.renderer.display_copy.time_us_total) / 1000.0;
    const double display_copy_ratio_percent =
        sample_ms > 0 ? (display_copy_time_ms * 100.0 / static_cast<double>(sample_ms)) : 0.0;
    const double display_copy_avg_ms =
        diag.renderer.display_copy.frames > 0 ? display_copy_time_ms / static_cast<double>(diag.renderer.display_copy.frames) : 0.0;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".open_ok=" << boolText(open_ok) << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(entered_playback_loop) << std::endl;
    std::cout << p << ".video_width=" << info.video_width << std::endl;
    std::cout << p << ".video_height=" << info.video_height << std::endl;
    std::cout << p << ".audio_channels=" << info.audio_channels << std::endl;
    std::cout << p << ".audio_sample_rate=" << info.audio_sample_rate << std::endl;
    std::cout << p << ".renderer_backend=" << renderer_backend << std::endl;
    std::cout << p << ".decoder_backend=" << decoder_backend << std::endl;
    std::cout << p << ".audio_output_initialized=" << boolText(diag.audio_output_initialized) << std::endl;
    std::cout << p << ".video_only_fallback=" << boolText(diag.video_only_fallback) << std::endl;
    std::cout << p << ".clock_source=" << clockSourceName(diag.clock_source) << std::endl;
    std::cout << p << ".audio_device_open_attempted=" << boolText(diag.audio_device_open_attempted) << std::endl;
    std::cout << p << ".audio_init_latency_ms=" << diag.audio_init_latency_ms << std::endl;
    std::cout << p << ".audio_init_strategy=" << diag.audio_init_strategy << std::endl;
    std::cout << p << ".audio_init_detail=" << diag.audio_init_detail << std::endl;
    std::cout << p << ".startup_platform=" << diag.startup_platform << std::endl;
    std::cout << p << ".startup_renderer_capabilities=" << diag.startup_renderer_capabilities << std::endl;
    std::cout << p << ".startup_decoder_capabilities=" << diag.startup_decoder_capabilities << std::endl;
    std::cout << p << ".startup_renderer_compiled_set=" << diag.startup_renderer_compiled_set << std::endl;
    std::cout << p << ".startup_renderer_runtime_set=" << diag.startup_renderer_runtime_set << std::endl;
    std::cout << p << ".startup_decoder_compiled_set=" << diag.startup_decoder_compiled_set << std::endl;
    std::cout << p << ".startup_decoder_runtime_set=" << diag.startup_decoder_runtime_set << std::endl;
    std::cout << p << ".startup_renderer_candidates=" << diag.startup_renderer_candidates << std::endl;
    std::cout << p << ".startup_decoder_candidates=" << diag.startup_decoder_candidates << std::endl;
    std::cout << p << ".startup_renderer_plan_reason=" << diag.startup_renderer_plan_reason << std::endl;
    std::cout << p << ".startup_decoder_plan_reason=" << diag.startup_decoder_plan_reason << std::endl;
    std::cout << p << ".startup_selected_renderer=" << diag.startup_selected_renderer << std::endl;
    std::cout << p << ".startup_selected_decoder=" << diag.startup_selected_decoder << std::endl;
    std::cout << p << ".startup_renderer_fallback_reason=" << diag.startup_renderer_fallback_reason << std::endl;
    std::cout << p << ".startup_decoder_fallback_reason=" << diag.startup_decoder_fallback_reason << std::endl;
    std::cout << p << ".scheduler_clock_policy=" << schedulerClockPolicyName(diag.scheduler_clock_policy) << std::endl;
    std::cout << p << ".scheduler_audio_master_policy="
              << schedulerAudioMasterPolicyName(diag.scheduler_audio_master_policy) << std::endl;
    std::cout << p << ".scheduler_ended_policy=" << schedulerEndedPolicyName(diag.scheduler_ended_policy) << std::endl;
    std::cout << p << ".scheduler_audio_buffered_seconds=" << diag.scheduler_audio_buffered_seconds << std::endl;
    std::cout << p << ".timeline_serial=" << diag.timeline_serial << std::endl;
    std::cout << p << ".pending_seek_serial=" << diag.pending_seek_serial << std::endl;
    std::cout << p << ".ended_reason=" << endedReasonName(diag.ended_reason) << std::endl;
    std::cout << p << ".video_packet_queue_generation=" << diag.video_packet_queue_generation << std::endl;
    std::cout << p << ".audio_packet_queue_generation=" << diag.audio_packet_queue_generation << std::endl;
    std::cout << p << ".video_frame_queue_generation=" << diag.video_frame_queue_generation << std::endl;
    std::cout << p << ".audio_frame_queue_generation=" << diag.audio_frame_queue_generation << std::endl;
    std::cout << p << ".cpu_avg_percent=" << cpu_avg_percent << std::endl;
    std::cout << p << ".cpu_logical_cores=" << logical_cores << std::endl;
    std::cout << p << ".demux_video_packets=" << diag.demux_video_packets << std::endl;
    std::cout << p << ".demux_audio_packets=" << diag.demux_audio_packets << std::endl;
    std::cout << p << ".demux_push_retries=" << diag.demux_push_retries << std::endl;
    std::cout << p << ".demux_dropped_packets=" << diag.demux_dropped_packets << std::endl;
    std::cout << p << ".demux_ignored_packets=" << diag.demux_ignored_packets << std::endl;
    std::cout << p << ".demux_queue_drop_packets=" << diag.demux_queue_drop_packets << std::endl;
    std::cout << p << ".decode_video_ok=" << diag.decode_video_ok << std::endl;
    std::cout << p << ".decode_audio_ok=" << diag.decode_audio_ok << std::endl;
    std::cout << p << ".stale_video_packets_dropped=" << diag.stale_video_packets_dropped << std::endl;
    std::cout << p << ".stale_audio_packets_dropped=" << diag.stale_audio_packets_dropped << std::endl;
    std::cout << p << ".stale_video_frames_dropped=" << diag.stale_video_frames_dropped << std::endl;
    std::cout << p << ".stale_audio_frames_dropped=" << diag.stale_audio_frames_dropped << std::endl;
    std::cout << p << ".stale_audio_submit_frames_dropped=" << diag.stale_audio_submit_frames_dropped << std::endl;
    std::cout << p << ".stale_render_frames_dropped=" << diag.stale_render_frames_dropped << std::endl;
    std::cout << p << ".stale_paused_render_frames_dropped=" << diag.stale_paused_render_frames_dropped << std::endl;
    std::cout << p << ".video_packet_dequeue_count=" << diag.video_packet_dequeue_count << std::endl;
    std::cout << p << ".video_send_packet_ok=" << diag.video_send_packet_ok << std::endl;
    std::cout << p << ".video_send_packet_last_ret=" << diag.video_send_packet_last_ret << std::endl;
    std::cout << p << ".decode_video_send_eagain=" << diag.decode_video_send_eagain << std::endl;
    std::cout << p << ".decode_audio_send_eagain=" << diag.decode_audio_send_eagain << std::endl;
    std::cout << p << ".video_decoder_drain_signals=" << diag.video_decoder_drain_signals << std::endl;
    std::cout << p << ".audio_decoder_drain_signals=" << diag.audio_decoder_drain_signals << std::endl;
    std::cout << p << ".video_native_output_frames=" << diag.video_native_output_frames << std::endl;
    std::cout << p << ".video_copy_back_frames=" << diag.video_copy_back_frames << std::endl;
    std::cout << p << ".video_copy_back_time_ms=" << copy_back_time_ms << std::endl;
    std::cout << p << ".video_copy_back_ratio_percent=" << copy_back_ratio_percent << std::endl;
    std::cout << p << ".video_copy_back_avg_ms=" << copy_back_avg_ms << std::endl;
    std::cout << p << ".video_copy_back_max_us=" << diag.video_copy_back_time_us_max << std::endl;
    std::cout << p << ".video_swscale_frames=" << diag.video_swscale_frames << std::endl;
    std::cout << p << ".video_swscale_time_ms=" << swscale_time_ms << std::endl;
    std::cout << p << ".video_swscale_ratio_percent=" << swscale_ratio_percent << std::endl;
    std::cout << p << ".video_swscale_avg_ms=" << swscale_avg_ms << std::endl;
    std::cout << p << ".video_swscale_max_us=" << diag.video_swscale_time_us_max << std::endl;
    std::cout << p << ".display_copy_frames=" << diag.renderer.display_copy.frames << std::endl;
    std::cout << p << ".display_copy_bytes=" << diag.renderer.display_copy.bytes << std::endl;
    std::cout << p << ".display_copy_time_ms=" << display_copy_time_ms << std::endl;
    std::cout << p << ".display_copy_ratio_percent=" << display_copy_ratio_percent << std::endl;
    std::cout << p << ".display_copy_avg_ms=" << display_copy_avg_ms << std::endl;
    std::cout << p << ".display_copy_max_us=" << diag.renderer.display_copy.time_us_max << std::endl;

    const std::string gl = p + ".renderer_opengl";
    std::cout << gl << "_native_interop_active=" << boolText(diag.renderer.opengl.native_interop_active) << std::endl;
    std::cout << gl << "_native_interop_startup_disabled="
              << boolText(diag.renderer.opengl.native_interop_startup_disabled) << std::endl;
    std::cout << gl << "_native_interop_disable_rule=" << diag.renderer.opengl.native_interop_disable_rule << std::endl;
    std::cout << gl << "_native_interop_frames=" << diag.renderer.opengl.native_interop_frames << std::endl;
    std::cout << gl << "_native_interop_disable_events=" << diag.renderer.opengl.native_interop_disable_events
              << std::endl;
    std::cout << gl << "_present_wait_timeouts=" << diag.renderer.opengl.present_wait_timeouts << std::endl;
    std::cout << gl << "_present_mode_requested=" << diag.renderer.opengl.present_mode_requested << std::endl;
    std::cout << gl << "_present_mode_active=" << diag.renderer.opengl.present_mode_active << std::endl;
    std::cout << gl << "_hdr_bridge_requested=" << boolText(diag.renderer.opengl.hdr_bridge_requested) << std::endl;
    std::cout << gl << "_hdr_bridge_active=" << boolText(diag.renderer.opengl.hdr_bridge_active) << std::endl;
    std::cout << gl << "_hdr_bridge_mode=" << diag.renderer.opengl.hdr_bridge_mode << std::endl;
    std::cout << gl << "_hdr_bridge_decision=" << diag.renderer.opengl.hdr_bridge_decision << std::endl;
    std::cout << gl << "_output_lut_configured=" << boolText(diag.renderer.opengl.output_lut_configured) << std::endl;
    std::cout << gl << "_output_lut_active=" << boolText(diag.renderer.opengl.output_lut_active) << std::endl;
    std::cout << gl << "_output_lut_size=" << diag.renderer.opengl.output_lut_size << std::endl;
    std::cout << gl << "_output_lut_path=" << diag.renderer.opengl.output_lut_path << std::endl;
    std::cout << gl << "_output_lut_error=" << diag.renderer.opengl.output_lut_error << std::endl;
    std::cout << gl << "_output_lut_source=" << diag.renderer.opengl.output_lut_source << std::endl;
    std::cout << gl << "_output_lut_reload_count=" << diag.renderer.opengl.output_lut_reload_count << std::endl;
    std::cout << gl << "_output_display_index=" << diag.renderer.opengl.output_display_index << std::endl;
    std::cout << gl << "_output_display_name=" << diag.renderer.opengl.output_display_name << std::endl;
    std::cout << gl << "_output_display_device_name=" << diag.renderer.opengl.output_display_device_name << std::endl;
    std::cout << gl << "_output_icc_profile_available="
              << boolText(diag.renderer.opengl.output_icc_profile_available) << std::endl;
    std::cout << gl << "_output_icc_profile_source=" << diag.renderer.opengl.output_icc_profile_source << std::endl;
    std::cout << gl << "_output_icc_profile_path=" << diag.renderer.opengl.output_icc_profile_path << std::endl;
    std::cout << gl << "_output_icc_profile_description=" << diag.renderer.opengl.output_icc_profile_description
              << std::endl;
    std::cout << gl << "_output_binding_error=" << diag.renderer.opengl.output_binding_error << std::endl;

    std::cout << p << ".video_filter_blocked_native_frames=" << diag.video_filter_blocked_native_frames << std::endl;
    std::cout << p << ".audio_submitted_frames=" << diag.audio_submitted_frames << std::endl;
    std::cout << p << ".render_frames=" << diag.render_frames << std::endl;
    std::cout << p << ".scheduler_video_decoded_frames=" << diag.scheduler_video_decoded_frames << std::endl;
    std::cout << p << ".scheduler_audio_decoded_frames=" << diag.scheduler_audio_decoded_frames << std::endl;
    std::cout << p << ".scheduler_late_drops=" << diag.scheduler_late_drops << std::endl;
    std::cout << p << ".scheduler_wait_events=" << diag.scheduler_wait_events << std::endl;
    std::cout << p << ".scheduler_render_wait_ms=" << diag.scheduler_render_wait_ms << std::endl;
    std::cout << p << ".scheduler_video_backpressure_events=" << diag.scheduler_video_backpressure_events << std::endl;
    std::cout << p << ".scheduler_audio_backpressure_events=" << diag.scheduler_audio_backpressure_events << std::endl;
    std::cout << p << ".scheduler_video_backpressure_wait_ms=" << diag.scheduler_video_backpressure_wait_ms << std::endl;
    std::cout << p << ".scheduler_audio_backpressure_wait_ms=" << diag.scheduler_audio_backpressure_wait_ms << std::endl;
    std::cout << p << ".scheduler_video_restart_attempts=" << diag.scheduler_video_restart_attempts << std::endl;
    std::cout << p << ".scheduler_audio_restart_attempts=" << diag.scheduler_audio_restart_attempts << std::endl;
    std::cout << p << ".scheduler_render_restart_attempts=" << diag.scheduler_render_restart_attempts << std::endl;
    std::cout << p << ".scheduler_video_restart_limit_hits=" << diag.scheduler_video_restart_limit_hits << std::endl;
    std::cout << p << ".scheduler_audio_restart_limit_hits=" << diag.scheduler_audio_restart_limit_hits << std::endl;
    std::cout << p << ".scheduler_render_restart_limit_hits=" << diag.scheduler_render_restart_limit_hits << std::endl;
    std::cout << p << ".runtime_failure_stop_requests=" << diag.runtime_failure_stop_requests << std::endl;
    std::cout << p << ".runtime_failure_fail_sessions=" << diag.runtime_failure_fail_sessions << std::endl;
    std::cout << p << ".illegal_session_transitions=" << diag.illegal_session_transitions << std::endl;
    std::cout << p << ".illegal_run_transitions=" << diag.illegal_run_transitions << std::endl;
    std::cout << p << ".illegal_pipeline_transitions=" << diag.illegal_pipeline_transitions << std::endl;
    std::cout << p << ".runtime_drop_total=" << diag.runtime_drop_total << std::endl;
    std::cout << p << ".runtime_drop_summary=" << diag.runtime_drop_summary << std::endl;
    printD3D11RuntimeHdrState(p + ".renderer_d3d11", diag);
    std::cout << p << ".video_packet_queue_size=" << diag.video_packet_queue_size << std::endl;
    std::cout << p << ".audio_packet_queue_size=" << diag.audio_packet_queue_size << std::endl;
    std::cout << p << ".video_frame_queue_size=" << diag.video_frame_queue_size << std::endl;
    std::cout << p << ".audio_frame_queue_size=" << diag.audio_frame_queue_size << std::endl;
    std::cout << p << ".video_frame_queue_capacity=" << diag.video_frame_queue_capacity << std::endl;
    std::cout << p << ".audio_frame_queue_capacity=" << diag.audio_frame_queue_capacity << std::endl;
    std::cout << p << ".video_frame_queue_peak_size=" << diag.video_frame_queue_peak_size << std::endl;
    std::cout << p << ".audio_frame_queue_peak_size=" << diag.audio_frame_queue_peak_size << std::endl;
    std::cout << p << ".video_frame_queue_push_timeouts=" << diag.video_frame_queue_push_timeouts << std::endl;
    std::cout << p << ".audio_frame_queue_push_timeouts=" << diag.audio_frame_queue_push_timeouts << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool run1080p60Check(const std::string& media_file, int sample_ms) {
    const std::string p = "1080p60-check";
    const ProbeReport probe = collectFileProbeReport(media_file);
    if (sample_ms < 2000) {
        printInvalidSample(p, media_file, sample_ms);
        return false;
    }

    const double sample_seconds = static_cast<double>(sample_ms) / 1000.0;
    const bool probe_ok = probe.overall == "PASS" && probe.width >= 1920 && probe.height >= 1080 && probe.fps >= 59.0;
    const bool duration_ok = probeDurationCovers(probe, sample_seconds);

    const PlaybackWindowSample s = samplePlaybackWindow(media_file, sample_ms);
    const bool progress_ok = s.advanced_seconds >= std::max(1.0, sample_seconds * 0.8);
    const bool late_drops_ok = s.diag.scheduler_late_drops == 0;
    const bool demux_drops_ok = s.diag.demux_queue_drop_packets == 0;
    const bool result = probe_ok && duration_ok && s.open_ok && s.entered_playback_loop &&
                        s.still_playing_after_window && progress_ok && late_drops_ok && demux_drops_ok;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".probe_overall=" << probe.overall << std::endl;
    std::cout << p << ".probe_width=" << probe.width << std::endl;
    std::cout << p << ".probe_height=" << probe.height << std::endl;
    std::cout << p << ".probe_fps=" << probe.fps << std::endl;
    std::cout << p << ".probe_duration=" << probe.duration << std::endl;
    std::cout << p << ".probe_recommend_hw=" << boolText(probe.recommend_hw) << std::endl;
    std::cout << p << ".probe_recommend_d3d11=" << boolText(probe.recommend_d3d11) << std::endl;
    printPlaybackWindowFields(p, s, progress_ok, duration_ok, late_drops_ok);
    std::cout << p << ".demux_drops_ok=" << boolText(demux_drops_ok) << std::endl;
    std::cout << p << ".decode_video_ok=" << s.diag.decode_video_ok << std::endl;
    std::cout << p << ".render_frames=" << s.diag.render_frames << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool run4kPlaybackCheck(const std::string& program_path, const std::string& media_file, int sample_ms) {
    const std::string p = "4k-playback-check";
    const ProbeReport probe = collectFileProbeReport(media_file);
    if (sample_ms < 1000) {
        printInvalidSample(p, media_file, sample_ms);
        return false;
    }

    const double sample_seconds = static_cast<double>(sample_ms) / 1000.0;
    const bool probe_ok = probe.overall == "PASS" && probe.width >= 3840 && probe.height >= 2160;
    const bool duration_ok = probeDurationCovers(probe, sample_seconds);

    const PlaybackWindowSample s = samplePlaybackWindow(media_file, sample_ms);
    const bool progress_ok = s.advanced_seconds >= std::max(0.8, sample_seconds * 0.75);
    const bool late_drops_ok = s.diag.scheduler_late_drops == 0;

    const BackendSessionResult hard_session = runBackendSessionSubprocess(program_path, media_file, "hard");
    const BackendSessionResult soft_session = runBackendSessionSubprocess(program_path, media_file, "soft");
    const bool fallback_ok = hard_session.mode_ok && soft_session.mode_ok &&
                             hard_session.exit_code == 0 && soft_session.exit_code == 0;

    const bool result = probe_ok && duration_ok && s.open_ok && s.entered_playback_loop &&
                        s.still_playing_after_window && progress_ok && late_drops_ok && fallback_ok;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".probe_overall=" << probe.overall << std::endl;
    std::cout << p << ".probe_width=" << probe.width << std::endl;
    std::cout << p << ".probe_height=" << probe.height << std::endl;
    std::cout << p << ".probe_fps=" << probe.fps << std::endl;
    std::cout << p << ".probe_duration=" << probe.duration << std::endl;
    printPlaybackWindowFields(p, s, progress_ok, duration_ok, late_drops_ok);
    std::cout << p << ".hard.mode_ok=" << boolText(hard_session.mode_ok) << std::endl;
    std::cout << p << ".hard.renderer_backend=" << hard_session.renderer_backend << std::endl;
    std::cout << p << ".hard.decoder_backend=" << hard_session.decoder_backend << std::endl;
    std::cout << p << ".hard.exit_code=" << hard_session.exit_code << std::endl;
    std::cout << p << ".soft.mode_ok=" << boolText(soft_session.mode_ok) << std::endl;
    std::cout << p << ".soft.renderer_backend=" << soft_session.renderer_backend << std::endl;
    std::cout << p << ".soft.decoder_backend=" << soft_session.decoder_backend << std::endl;
    std::cout << p << ".soft.exit_code=" << soft_session.exit_code << std::endl;
    std::cout << p << ".fallback_ok=" << boolText(fallback_ok) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool runHighBitrateCheck(const std::string& media_file, int sample_ms) {
    const std::string p = "high-bitrate-check";
    const ProbeReport probe = collectFileProbeReport(media_file);
    const int64_t format_bitrate_bps = collectFormatBitrateBitsPerSecond(media_file);
    if (sample_ms < 1500) {
        printInvalidSample(p, media_file, sample_ms);
        return false;
    }

    const double sample_seconds = static_cast<double>(sample_ms) / 1000.0;
    const bool probe_ok = probe.overall == "PASS";
    const bool bitrate_ok = format_bitrate_bps >= 80000000LL;
    const bool duration_ok = probeDurationCovers(probe, sample_seconds);

    const PlaybackWindowSample s = samplePlaybackWindow(media_file, sample_ms);
    const bool progress_ok = s.advanced_seconds >= std::max(1.0, sample_seconds * 0.8);
    const bool late_drops_ok = s.diag.scheduler_late_drops == 0;
    const bool demux_drops_ok = s.diag.demux_queue_drop_packets == 0;
    const bool result = probe_ok && bitrate_ok && duration_ok && s.open_ok && s.entered_playback_loop &&
                        s.still_playing_after_window && progress_ok && late_drops_ok && demux_drops_ok;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".probe_overall=" << probe.overall << std::endl;
    std::cout << p << ".probe_width=" << probe.width << std::endl;
    std::cout << p << ".probe_height=" << probe.height << std::endl;
    std::cout << p << ".probe_fps=" << probe.fps << std::endl;
    std::cout << p << ".probe_duration=" << probe.duration << std::endl;
    std::cout << p << ".format_bitrate_bps=" << format_bitrate_bps << std::endl;
    std::cout << p << ".bitrate_ok=" << boolText(bitrate_ok) << std::endl;
    printPlaybackWindowFields(p, s, progress_ok, duration_ok, late_drops_ok);
    std::cout << p << ".demux_drops_ok=" << boolText(demux_drops_ok) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool runLongPlaybackCheck(const std::string& media_file, int sample_ms) {
    const std::string p = "long-playback-check";
    const ProbeReport probe = collectFileProbeReport(media_file);
    if (sample_ms < 5000) {
        printInvalidSample(p, media_file, sample_ms);
        return false;
    }

    const double sample_seconds = static_cast<double>(sample_ms) / 1000.0;
    const bool probe_ok = probe.overall == "PASS";
    const bool duration_ok = probeDurationCovers(probe, sample_seconds);

    const PlaybackWindowSample s = samplePlaybackWindow(media_file, sample_ms);
    const bool progress_ok = s.advanced_seconds >= std::max(2.0, sample_seconds * 0.85);
    const bool late_drops_ok = s.diag.scheduler_late_drops == 0;
    const bool demux_drops_ok = s.diag.demux_queue_drop_packets == 0;
    const bool result = probe_ok && duration_ok && s.open_ok && s.entered_playback_loop &&
                        s.still_playing_after_window && progress_ok && late_drops_ok && demux_drops_ok;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".probe_overall=" << probe.overall << std::endl;
    std::cout << p << ".probe_duration=" << probe.duration << std::endl;
    printPlaybackWindowFields(p, s, progress_ok, duration_ok, late_drops_ok);
    std::cout << p << ".demux_drops_ok=" << boolText(demux_drops_ok) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

}  // namespace vp::diagnostics
