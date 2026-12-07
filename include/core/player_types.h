#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>

#include "core/clock.h"
#include "core/scheduler_policies.h"
#include "core/timeline_serial.h"
#include "render/renderer_types.h"

// Public playback value types; must stay free of FFmpeg headers (checked by mvp_public_header_check).
namespace vp::core {

enum class PlaybackState {

    Stopped,

    Playing,

    Paused

};



enum class ErrorCode {

    None = 0,

    FileNotFound,

    UnsupportedFormat,

    DecoderInitFailed,

    DisplayInitFailed,

    AudioInitFailed,

    SeekFailed,

    FilterError

};



enum class EndedReason {

    None = 0,

    Eof

};



struct PlaybackInfo {

    double duration{0.0};

    double position{0.0};

    int video_width{0};

    int video_height{0};

    int audio_sample_rate{0};

    int audio_channels{0};

};



struct DiagnosticsSnapshot {

    bool audio_output_initialized{false};

    bool video_only_fallback{false};

    ClockSource clock_source{ClockSource::Audio};

    bool audio_device_open_attempted{false};

    std::uint64_t audio_init_latency_ms{0};

    std::string audio_init_strategy{"not-run"};

    std::string audio_init_detail;

    std::string startup_platform{"Unknown"};

    std::string startup_renderer_capabilities{"none"};

    std::string startup_decoder_capabilities{"none"};
    std::string startup_renderer_compiled_set{"none"};
    std::string startup_renderer_runtime_set{"none"};
    std::string startup_decoder_compiled_set{"none"};
    std::string startup_decoder_runtime_set{"none"};

    std::string startup_renderer_candidates{"none"};

    std::string startup_decoder_candidates{"none"};

    std::string startup_renderer_plan_reason{"none"};

    std::string startup_decoder_plan_reason{"none"};

    std::string startup_selected_renderer{"None"};

    std::string startup_selected_decoder{"Unknown"};

    std::string startup_renderer_fallback_reason{"none"};

    std::string startup_decoder_fallback_reason{"none"};

    SchedulerClockPolicy scheduler_clock_policy{SchedulerClockPolicy::UseClockSource};

    SchedulerAudioMasterPolicy scheduler_audio_master_policy{SchedulerAudioMasterPolicy::Disabled};

    SchedulerEndedPolicy scheduler_ended_policy{SchedulerEndedPolicy::StopOutput};

    double scheduler_audio_buffered_seconds{0.0};

    TimelineSerial timeline_serial{kInvalidTimelineSerial};

    TimelineSerial pending_seek_serial{kInvalidTimelineSerial};

    EndedReason ended_reason{EndedReason::None};

    uint64_t video_packet_queue_generation{0};

    uint64_t audio_packet_queue_generation{0};

    uint64_t video_frame_queue_generation{0};

    uint64_t audio_frame_queue_generation{0};

    uint64_t demux_video_packets{0};

    uint64_t demux_audio_packets{0};

    uint64_t demux_push_retries{0};

    uint64_t demux_dropped_packets{0};

    uint64_t demux_ignored_packets{0};

    uint64_t demux_queue_drop_packets{0};

    uint64_t decode_video_ok{0};

    uint64_t decode_audio_ok{0};

    uint64_t stale_video_packets_dropped{0};

    uint64_t stale_audio_packets_dropped{0};

    uint64_t stale_video_frames_dropped{0};

    uint64_t stale_audio_frames_dropped{0};

    uint64_t stale_audio_submit_frames_dropped{0};

    uint64_t stale_render_frames_dropped{0};

    uint64_t stale_paused_render_frames_dropped{0};

    uint64_t video_packet_dequeue_count{0};

    uint64_t video_send_packet_ok{0};

    int video_send_packet_last_ret{std::numeric_limits<int>::min()};

    uint64_t decode_video_send_eagain{0};

    uint64_t decode_audio_send_eagain{0};

    uint64_t video_decoder_drain_signals{0};

    uint64_t audio_decoder_drain_signals{0};

    uint64_t video_native_output_frames{0};

    uint64_t video_copy_back_frames{0};

    uint64_t video_swscale_frames{0};

    uint64_t video_filter_blocked_native_frames{0};

    uint64_t audio_submitted_frames{0};

    uint64_t render_frames{0};

    uint64_t scheduler_video_decoded_frames{0};

    uint64_t scheduler_audio_decoded_frames{0};

    uint64_t scheduler_late_drops{0};

    uint64_t scheduler_wait_events{0};

    uint64_t scheduler_render_wait_ms{0};

    uint64_t scheduler_video_backpressure_events{0};

    uint64_t scheduler_audio_backpressure_events{0};

    uint64_t scheduler_video_backpressure_wait_ms{0};

    uint64_t scheduler_audio_backpressure_wait_ms{0};

    uint64_t scheduler_video_restart_attempts{0};

    uint64_t scheduler_audio_restart_attempts{0};

    uint64_t scheduler_render_restart_attempts{0};

    uint64_t scheduler_video_restart_limit_hits{0};

    uint64_t scheduler_audio_restart_limit_hits{0};

    uint64_t scheduler_render_restart_limit_hits{0};

    uint64_t runtime_failure_stop_requests{0};

    uint64_t runtime_failure_fail_sessions{0};

    uint64_t illegal_session_transitions{0};

    uint64_t illegal_run_transitions{0};

    uint64_t illegal_pipeline_transitions{0};

    uint64_t runtime_drop_total{0};

    std::string runtime_drop_summary{"none"};

    uint64_t video_copy_back_time_us_total{0};

    uint64_t video_swscale_time_us_total{0};

    uint64_t video_copy_back_time_us_max{0};

    uint64_t video_swscale_time_us_max{0};

    render::RendererDiagnostics renderer;

    size_t video_packet_queue_size{0};

    size_t audio_packet_queue_size{0};

    size_t video_frame_queue_size{0};

    size_t audio_frame_queue_size{0};

    size_t video_frame_queue_capacity{0};

    size_t audio_frame_queue_capacity{0};

    size_t video_frame_queue_peak_size{0};

    size_t audio_frame_queue_peak_size{0};

    uint64_t video_frame_queue_push_timeouts{0};

    uint64_t audio_frame_queue_push_timeouts{0};

};

}  // namespace vp::core
