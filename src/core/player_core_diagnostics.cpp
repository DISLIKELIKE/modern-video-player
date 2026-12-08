// PlayerCore：诊断计数与诊断日志。
#include "player_core_internal.h"

namespace vp::core {

DiagnosticsSnapshot PlayerCore::getDiagnosticsSnapshot() const {
    DiagnosticsSnapshot snapshot;
    const CoreStateSnapshot core_snapshot = getCoreStateSnapshot();
    const bool has_video_stream = demuxer_ && demuxer_->getMediaInfo().video_stream_idx >= 0;
    const bool has_audio_stream = demuxer_ && demuxer_->getMediaInfo().audio_stream_idx >= 0;
    snapshot.audio_output_initialized = audio_player_ && audio_player_->isInitialized();
    snapshot.video_only_fallback = has_video_stream && has_audio_stream && !snapshot.audio_output_initialized;
    snapshot.clock_source = clock_.getSource();
    snapshot.audio_device_open_attempted = audio_device_open_attempted_;
    snapshot.audio_init_latency_ms = audio_init_latency_ms_;
    snapshot.audio_init_strategy = audio_init_strategy_;
    snapshot.audio_init_detail = audio_init_detail_;
    snapshot.startup_platform = startup_platform_;
    snapshot.startup_renderer_capabilities = startup_renderer_capabilities_;
    snapshot.startup_decoder_capabilities = startup_decoder_capabilities_;
    snapshot.startup_renderer_compiled_set = startup_renderer_compiled_set_;
    snapshot.startup_renderer_runtime_set = startup_renderer_runtime_set_;
    snapshot.startup_decoder_compiled_set = startup_decoder_compiled_set_;
    snapshot.startup_decoder_runtime_set = startup_decoder_runtime_set_;
    snapshot.startup_renderer_candidates = startup_renderer_candidates_;
    snapshot.startup_decoder_candidates = startup_decoder_candidates_;
    snapshot.startup_renderer_plan_reason = startup_renderer_plan_reason_;
    snapshot.startup_decoder_plan_reason = startup_decoder_plan_reason_;
    snapshot.startup_selected_renderer = startup_selected_renderer_;
    snapshot.startup_selected_decoder = startup_selected_decoder_;
    snapshot.startup_renderer_fallback_reason = startup_renderer_fallback_reason_;
    snapshot.startup_decoder_fallback_reason = startup_decoder_fallback_reason_;
    const SchedulerControlSnapshot scheduler_control = makeSchedulerControlSnapshot();
    snapshot.scheduler_clock_policy = scheduler_control.clock_policy;
    snapshot.scheduler_audio_master_policy = scheduler_control.audio_master_policy;
    snapshot.scheduler_ended_policy = scheduler_control.ended_policy;
    snapshot.scheduler_audio_buffered_seconds = scheduler_control.audio_buffered_seconds;
    snapshot.timeline_serial = core_snapshot.timeline_serial;
    snapshot.pending_seek_serial = core_snapshot.pending_seek_serial;
    snapshot.ended_reason = core_snapshot.ended_reason;
    snapshot.video_packet_queue_generation = video_packet_queue_ ? video_packet_queue_->generation() : 0;
    snapshot.audio_packet_queue_generation = audio_packet_queue_ ? audio_packet_queue_->generation() : 0;
    counters_.fillSnapshot(snapshot);

    const SchedulerStats scheduler_stats = scheduler_.getStats();
    snapshot.scheduler_video_decoded_frames = scheduler_stats.video_decoded_frames;
    snapshot.scheduler_audio_decoded_frames = scheduler_stats.audio_decoded_frames;
    snapshot.scheduler_late_drops = scheduler_stats.dropped_late_frames;
    snapshot.scheduler_wait_events = scheduler_stats.wait_events;
    snapshot.scheduler_render_wait_ms = scheduler_stats.render_wait_ms;
    snapshot.scheduler_video_backpressure_events = scheduler_stats.video_backpressure_events;
    snapshot.scheduler_audio_backpressure_events = scheduler_stats.audio_backpressure_events;
    snapshot.scheduler_video_backpressure_wait_ms = scheduler_stats.video_backpressure_wait_ms;
    snapshot.scheduler_audio_backpressure_wait_ms = scheduler_stats.audio_backpressure_wait_ms;
    snapshot.scheduler_video_restart_attempts = scheduler_stats.video_restart_attempts;
    snapshot.scheduler_audio_restart_attempts = scheduler_stats.audio_restart_attempts;
    snapshot.scheduler_render_restart_attempts = scheduler_stats.render_restart_attempts;
    snapshot.scheduler_video_restart_limit_hits = scheduler_stats.video_restart_limit_hits;
    snapshot.scheduler_audio_restart_limit_hits = scheduler_stats.audio_restart_limit_hits;
    snapshot.scheduler_render_restart_limit_hits = scheduler_stats.render_restart_limit_hits;
    snapshot.runtime_drop_total = snapshot.demux_queue_drop_packets +
                                  snapshot.stale_video_packets_dropped +
                                  snapshot.stale_audio_packets_dropped +
                                  snapshot.stale_video_frames_dropped +
                                  snapshot.stale_audio_frames_dropped +
                                  snapshot.stale_audio_submit_frames_dropped +
                                  snapshot.stale_render_frames_dropped +
                                  snapshot.stale_paused_render_frames_dropped +
                                  snapshot.scheduler_late_drops;
    {
        std::ostringstream oss;
        oss << "demux_queue=" << snapshot.demux_queue_drop_packets
            << ",stale_video_packet=" << snapshot.stale_video_packets_dropped
            << ",stale_audio_packet=" << snapshot.stale_audio_packets_dropped
            << ",stale_video_frame=" << snapshot.stale_video_frames_dropped
            << ",stale_audio_frame=" << snapshot.stale_audio_frames_dropped
            << ",stale_audio_submit=" << snapshot.stale_audio_submit_frames_dropped
            << ",stale_render=" << snapshot.stale_render_frames_dropped
            << ",stale_paused_render=" << snapshot.stale_paused_render_frames_dropped
            << ",late_render=" << snapshot.scheduler_late_drops;
        snapshot.runtime_drop_summary = oss.str();
    }
    const render::RendererDiagnostics renderer_diagnostics =
        video_renderer_ ? video_renderer_->getDiagnostics() : render::RendererDiagnostics{};
    snapshot.renderer = renderer_diagnostics;
    snapshot.video_packet_queue_size = video_packet_queue_ ? video_packet_queue_->size() : 0;
    snapshot.audio_packet_queue_size = audio_packet_queue_ ? audio_packet_queue_->size() : 0;
    const FrameQueueStats video_queue_stats = video_queue_.getStats();
    const FrameQueueStats audio_queue_stats = audio_queue_.getStats();
    snapshot.video_frame_queue_size = has_video_stream ? video_queue_stats.size : 0;
    snapshot.audio_frame_queue_size = has_audio_stream ? audio_queue_stats.size : 0;
    snapshot.video_frame_queue_capacity = has_video_stream ? video_queue_stats.capacity : 0;
    snapshot.audio_frame_queue_capacity = has_audio_stream ? audio_queue_stats.capacity : 0;
    snapshot.video_frame_queue_peak_size = has_video_stream ? video_queue_stats.peak_size : 0;
    snapshot.audio_frame_queue_peak_size = has_audio_stream ? audio_queue_stats.peak_size : 0;
    snapshot.video_frame_queue_push_timeouts = has_video_stream ? video_queue_stats.push_timeout_count : 0;
    snapshot.audio_frame_queue_push_timeouts = has_audio_stream ? audio_queue_stats.push_timeout_count : 0;
    snapshot.video_frame_queue_generation = has_video_stream ? video_queue_stats.generation : 0;
    snapshot.audio_frame_queue_generation = has_audio_stream ? audio_queue_stats.generation : 0;
    return snapshot;
}

/// 重置链路诊断计数器，为新一轮播放或 seek 观察窗口做准备。
void RuntimeCounters::reset() {
    demux_video_packets.store(0);
    demux_audio_packets.store(0);
    demux_push_retries.store(0);
    demux_dropped_packets.store(0);
    demux_ignored_packets.store(0);
    demux_queue_drop_packets.store(0);
    decode_video_ok.store(0);
    decode_audio_ok.store(0);
    stale_video_packets_dropped.store(0);
    stale_audio_packets_dropped.store(0);
    stale_video_frames_dropped.store(0);
    stale_audio_frames_dropped.store(0);
    stale_audio_submit_frames_dropped.store(0);
    stale_render_frames_dropped.store(0);
    stale_paused_render_frames_dropped.store(0);
    video_packet_dequeue_count.store(0);
    video_send_packet_ok.store(0);
    video_send_packet_last_ret.store(kVideoSendPacketRetNotSet);
    decode_video_send_eagain.store(0);
    decode_audio_send_eagain.store(0);
    video_decoder_drain_signals.store(0);
    audio_decoder_drain_signals.store(0);
    video_native_output_frames.store(0);
    video_copy_back_frames.store(0);
    video_swscale_frames.store(0);
    video_filter_blocked_native_frames.store(0);
    audio_submitted_frames.store(0);
    render_frames.store(0);
    video_copy_back_time_us_total.store(0);
    video_swscale_time_us_total.store(0);
    video_copy_back_time_us_max.store(0);
    video_swscale_time_us_max.store(0);
    runtime_failure_stop_requests.store(0);
    runtime_failure_fail_sessions.store(0);
    illegal_session_transitions.store(0);
    illegal_run_transitions.store(0);
    illegal_pipeline_transitions.store(0);
}
void RuntimeCounters::fillSnapshot(DiagnosticsSnapshot& out) const {
    out.demux_video_packets = demux_video_packets.load();
    out.demux_audio_packets = demux_audio_packets.load();
    out.demux_push_retries = demux_push_retries.load();
    out.demux_dropped_packets = demux_dropped_packets.load();
    out.demux_ignored_packets = demux_ignored_packets.load();
    out.demux_queue_drop_packets = demux_queue_drop_packets.load();
    out.decode_video_ok = decode_video_ok.load();
    out.decode_audio_ok = decode_audio_ok.load();
    out.stale_video_packets_dropped = stale_video_packets_dropped.load();
    out.stale_audio_packets_dropped = stale_audio_packets_dropped.load();
    out.stale_video_frames_dropped = stale_video_frames_dropped.load();
    out.stale_audio_frames_dropped = stale_audio_frames_dropped.load();
    out.stale_audio_submit_frames_dropped = stale_audio_submit_frames_dropped.load();
    out.stale_render_frames_dropped = stale_render_frames_dropped.load();
    out.stale_paused_render_frames_dropped = stale_paused_render_frames_dropped.load();
    out.video_packet_dequeue_count = video_packet_dequeue_count.load();
    out.video_send_packet_ok = video_send_packet_ok.load();
    out.video_send_packet_last_ret = video_send_packet_last_ret.load();
    out.decode_video_send_eagain = decode_video_send_eagain.load();
    out.decode_audio_send_eagain = decode_audio_send_eagain.load();
    out.video_decoder_drain_signals = video_decoder_drain_signals.load();
    out.audio_decoder_drain_signals = audio_decoder_drain_signals.load();
    out.video_native_output_frames = video_native_output_frames.load();
    out.video_copy_back_frames = video_copy_back_frames.load();
    out.video_swscale_frames = video_swscale_frames.load();
    out.video_filter_blocked_native_frames = video_filter_blocked_native_frames.load();
    out.audio_submitted_frames = audio_submitted_frames.load();
    out.render_frames = render_frames.load();
    out.video_copy_back_time_us_total = video_copy_back_time_us_total.load();
    out.video_swscale_time_us_total = video_swscale_time_us_total.load();
    out.video_copy_back_time_us_max = video_copy_back_time_us_max.load();
    out.video_swscale_time_us_max = video_swscale_time_us_max.load();
    out.runtime_failure_stop_requests = runtime_failure_stop_requests.load();
    out.runtime_failure_fail_sessions = runtime_failure_fail_sessions.load();
    out.illegal_session_transitions = illegal_session_transitions.load();
    out.illegal_run_transitions = illegal_run_transitions.load();
    out.illegal_pipeline_transitions = illegal_pipeline_transitions.load();
}
void PlayerCore::resetDiagnostics() {
    counters_.reset();
    if (video_renderer_) {
        video_renderer_->resetDiagnostics();
    }
    video_queue_.resetStats();
    audio_queue_.resetStats();
    last_diag_log_ms_.store(nowSteadyMs());
    video_decoder_.resetLogThrottle();
}

/// 节流输出链路诊断日志，便于观察 demux/decoder/render/audio 健康度。
void PlayerCore::maybeLogDiagnostics(const char* source_tag) {
    const int64_t now_ms = nowSteadyMs();
    int64_t last_ms = last_diag_log_ms_.load();
    while (now_ms - last_ms >= 1000) {
        if (last_diag_log_ms_.compare_exchange_weak(last_ms, now_ms)) {
            const SchedulerStats scheduler_stats = scheduler_.getStats();
            const size_t video_pkt_q = video_packet_queue_ ? video_packet_queue_->size() : 0;
            const size_t audio_pkt_q = audio_packet_queue_ ? audio_packet_queue_->size() : 0;
            const FrameQueueStats video_frame_queue_stats = video_queue_.getStats();
            const FrameQueueStats audio_frame_queue_stats = audio_queue_.getStats();
            const CoreStateSnapshot core_snapshot = getCoreStateSnapshot();
            const SchedulerControlSnapshot scheduler_control = makeSchedulerControlSnapshot();
            const render::RendererDiagnostics renderer_diagnostics =
                video_renderer_ ? video_renderer_->getDiagnostics() : render::RendererDiagnostics{};
            LOG_INFO("[diag:" << source_tag << "]"
                     << " serial(current=" << currentTimelineSerial()
                     << ",accepted=" << acceptedTimelineSerial()
                     << ",pending=" << core_snapshot.pending_seek_serial << ")"
                     << " sched(policy_clock="
                     << schedulerClockPolicyName(scheduler_control.clock_policy)
                     << ",policy_audio="
                     << schedulerAudioMasterPolicyName(scheduler_control.audio_master_policy)
                     << ",policy_ended="
                     << schedulerEndedPolicyName(scheduler_control.ended_policy)
                     << ",audio_buf_s=" << scheduler_control.audio_buffered_seconds << ")"
                     << " gen(pkt_v=" << (video_packet_queue_ ? video_packet_queue_->generation() : 0)
                     << ",pkt_a=" << (audio_packet_queue_ ? audio_packet_queue_->generation() : 0)
                     << ",frm_v=" << video_frame_queue_stats.generation
                     << ",frm_a=" << audio_frame_queue_stats.generation << ")"
                     << " ended=" << endedReasonName(core_snapshot.ended_reason)
                     << " demux(v=" << counters_.demux_video_packets.load()
                     << ",a=" << counters_.demux_audio_packets.load()
                     << ",retry=" << counters_.demux_push_retries.load()
                     << ",drop=" << counters_.demux_dropped_packets.load()
                     << ",ignore=" << counters_.demux_ignored_packets.load()
                     << ",qdrop=" << counters_.demux_queue_drop_packets.load() << ")"
                     << " pkt_q(v=" << video_pkt_q << ",a=" << audio_pkt_q << ")"
                     << " dec(core v=" << counters_.decode_video_ok.load()
                     << ",a=" << counters_.decode_audio_ok.load()
                     << ",stale_v_pkt=" << counters_.stale_video_packets_dropped.load()
                     << ",stale_a_pkt=" << counters_.stale_audio_packets_dropped.load()
                     << ",stale_v_frm=" << counters_.stale_video_frames_dropped.load()
                     << ",stale_a_frm=" << counters_.stale_audio_frames_dropped.load()
                     << ",stale_a_submit=" << counters_.stale_audio_submit_frames_dropped.load()
                     << ",stale_render=" << counters_.stale_render_frames_dropped.load()
                     << ",stale_pause_render=" << counters_.stale_paused_render_frames_dropped.load()
                     << ",fail_stop=" << counters_.runtime_failure_stop_requests.load()
                     << ",fail_session=" << counters_.runtime_failure_fail_sessions.load()
                     << ",illegal_session=" << counters_.illegal_session_transitions.load()
                     << ",illegal_run=" << counters_.illegal_run_transitions.load()
                     << ",illegal_pipeline=" << counters_.illegal_pipeline_transitions.load()
                     << ",v_pkt_deq=" << counters_.video_packet_dequeue_count.load()
                     << ",v_send_ok=" << counters_.video_send_packet_ok.load()
                     << ",v_send_ret=" << counters_.video_send_packet_last_ret.load()
                     << ",v_send_eagain=" << counters_.decode_video_send_eagain.load()
                     << ",a_send_eagain=" << counters_.decode_audio_send_eagain.load()
                     << ",v_drain=" << counters_.video_decoder_drain_signals.load()
                     << ",a_drain=" << counters_.audio_decoder_drain_signals.load() << ")"
                     << " dec(sched v=" << scheduler_stats.video_decoded_frames
                     << ",a=" << scheduler_stats.audio_decoded_frames << ")"
                     << " frame_q(v=" << video_frame_queue_stats.size << "/" << video_frame_queue_stats.capacity
                     << ",peak=" << video_frame_queue_stats.peak_size
                     << ",tmo=" << video_frame_queue_stats.push_timeout_count
                     << ";a=" << audio_frame_queue_stats.size << "/" << audio_frame_queue_stats.capacity
                     << ",peak=" << audio_frame_queue_stats.peak_size
                     << ",tmo=" << audio_frame_queue_stats.push_timeout_count << ")"
                     << " render(out=" << scheduler_stats.rendered_frames
                     << ",late_drop=" << scheduler_stats.dropped_late_frames
                     << ",wait=" << scheduler_stats.wait_events
                     << ",cb=" << counters_.render_frames.load() << ")"
                     << " sched(bp_v=" << scheduler_stats.video_backpressure_events
                     << ",bp_a=" << scheduler_stats.audio_backpressure_events
                     << ",bp_v_ms=" << scheduler_stats.video_backpressure_wait_ms
                     << ",bp_a_ms=" << scheduler_stats.audio_backpressure_wait_ms
                     << ",restart_v=" << scheduler_stats.video_restart_attempts
                     << ",restart_a=" << scheduler_stats.audio_restart_attempts
                     << ",restart_r=" << scheduler_stats.render_restart_attempts
                     << ",limit_v=" << scheduler_stats.video_restart_limit_hits
                     << ",limit_a=" << scheduler_stats.audio_restart_limit_hits
                     << ",limit_r=" << scheduler_stats.render_restart_limit_hits << ")"
                     << " video(path_native=" << counters_.video_native_output_frames.load()
                     << ",copyback=" << counters_.video_copy_back_frames.load()
                     << ",copyback_us=" << counters_.video_copy_back_time_us_total.load()
                     << ",swscale=" << counters_.video_swscale_frames.load()
                     << ",swscale_us=" << counters_.video_swscale_time_us_total.load()
                     << ",filter_block=" << counters_.video_filter_blocked_native_frames.load() << ")"
                     << " display(copy=" << renderer_diagnostics.display_copy.frames
                     << ",copy_us=" << renderer_diagnostics.display_copy.time_us_total
                     << ",copy_bytes=" << renderer_diagnostics.display_copy.bytes << ")"
                     << " audio(submit=" << counters_.audio_submitted_frames.load()
                     << ",play_pts=" << (audio_player_ ? audio_player_->getPlaybackPts() : 0.0) << ")"
                     << " clock(a=" << clock_.getAudioClock()
                     << ",v=" << clock_.getVideoClock()
                     << ",m=" << clock_.getTime() << ")");
            return;
        }
    }
}

}  // namespace vp::core
