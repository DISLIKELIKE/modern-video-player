#pragma once

#include <atomic>
#include <cstdint>
#include <limits>

#include "core/player_types.h"

namespace vp::core {

// Per-session diagnostics counters; reset on open and copied into DiagnosticsSnapshot.
struct RuntimeCounters {
    std::atomic<uint64_t> demux_video_packets{0};
    std::atomic<uint64_t> demux_audio_packets{0};
    std::atomic<uint64_t> demux_push_retries{0};
    std::atomic<uint64_t> demux_dropped_packets{0};
    std::atomic<uint64_t> demux_ignored_packets{0};
    std::atomic<uint64_t> demux_queue_drop_packets{0};
    std::atomic<uint64_t> decode_video_ok{0};
    std::atomic<uint64_t> decode_audio_ok{0};
    std::atomic<uint64_t> stale_video_packets_dropped{0};
    std::atomic<uint64_t> stale_audio_packets_dropped{0};
    std::atomic<uint64_t> stale_video_frames_dropped{0};
    std::atomic<uint64_t> stale_audio_frames_dropped{0};
    std::atomic<uint64_t> stale_audio_submit_frames_dropped{0};
    std::atomic<uint64_t> stale_render_frames_dropped{0};
    std::atomic<uint64_t> stale_paused_render_frames_dropped{0};
    std::atomic<uint64_t> video_packet_dequeue_count{0};
    std::atomic<uint64_t> video_send_packet_ok{0};
    std::atomic<int> video_send_packet_last_ret{std::numeric_limits<int>::min()};
    std::atomic<uint64_t> decode_video_send_eagain{0};
    std::atomic<uint64_t> decode_audio_send_eagain{0};
    std::atomic<uint64_t> video_decoder_drain_signals{0};
    std::atomic<uint64_t> audio_decoder_drain_signals{0};
    std::atomic<uint64_t> video_native_output_frames{0};
    std::atomic<uint64_t> video_copy_back_frames{0};
    std::atomic<uint64_t> video_swscale_frames{0};
    std::atomic<uint64_t> video_filter_blocked_native_frames{0};
    std::atomic<uint64_t> audio_submitted_frames{0};
    std::atomic<uint64_t> render_frames{0};
    std::atomic<uint64_t> video_copy_back_time_us_total{0};
    std::atomic<uint64_t> video_swscale_time_us_total{0};
    std::atomic<uint64_t> video_copy_back_time_us_max{0};
    std::atomic<uint64_t> video_swscale_time_us_max{0};
    std::atomic<uint64_t> runtime_failure_stop_requests{0};
    std::atomic<uint64_t> runtime_failure_fail_sessions{0};
    std::atomic<uint64_t> illegal_session_transitions{0};
    std::atomic<uint64_t> illegal_run_transitions{0};
    std::atomic<uint64_t> illegal_pipeline_transitions{0};

    void reset();

    void fillSnapshot(DiagnosticsSnapshot& out) const;
};

}  // namespace vp::core
