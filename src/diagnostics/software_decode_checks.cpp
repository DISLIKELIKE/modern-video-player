#include "diagnostics/software_decode_checks.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <memory>
#include <thread>
#include <utility>

#include "demuxer.h"
#include "diagnostics/diagnostic_support.h"
#include "diagnostics/probe_report.h"
#include "thread_safe_queue.h"
#include "video_player.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace vp::diagnostics {

namespace {

const char* boolText(bool value) {
    return value ? "true" : "false";
}

// Shared with the send thread so a timed-out (detached) send never touches this function's stack.
struct SendProbeState {
    std::atomic<bool> started{false};
    std::atomic<bool> completed{false};
    std::atomic<int> ret{std::numeric_limits<int>::min()};
    std::atomic<int64_t> enter_ms{0};
    std::atomic<int64_t> exit_ms{0};
    AVCodecContext* codec_ctx = nullptr;
    AVPacket* packet = nullptr;

    ~SendProbeState() {
        if (packet) {
            av_packet_free(&packet);
        }
        if (codec_ctx) {
            avcodec_free_context(&codec_ctx);
        }
    }
};

[[noreturn]] void flushAndExit(int code) {
    std::cout.flush();
    std::cerr.flush();
    std::fflush(nullptr);
#if defined(_WIN32)
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(code));
#else
    std::_Exit(code);
#endif
    std::abort();
}

bool envFlagEnabled(const char* key) {
    if (!key || key[0] == '\0') {
        return false;
    }
#if defined(_WIN32)
    char* raw_value = nullptr;
    size_t raw_len = 0;
    if (_dupenv_s(&raw_value, &raw_len, key) != 0 || !raw_value) {
        return false;
    }
    std::string normalized(raw_value);
    std::free(raw_value);
#else
    const char* value = std::getenv(key);
    if (!value) {
        return false;
    }
    std::string normalized(value);
#endif
    normalized = toLower(std::move(normalized));
    normalized.erase(
        std::remove_if(normalized.begin(), normalized.end(), [](unsigned char ch) { return std::isspace(ch) != 0; }),
        normalized.end());
    return normalized == "1" || normalized == "true" || normalized == "yes" || normalized == "on";
}

}  // namespace

[[noreturn]] void runSoftwareVideoDecodeCheckAndExit(const std::string& media_file, int sample_ms) {
    const std::string p = "software-video-decode-check";
    const bool disable_audio_output = envFlagEnabled("MVP_SOFTWARE_DECODE_CHECK_DISABLE_AUDIO");
    const char* audio_probe_mode = disable_audio_output ? "disabled" : "dummy";
    const ProbeReport probe = collectFileProbeReport(media_file);
    if (sample_ms < 1000) {
        std::cout << p << ".path=" << media_file << std::endl;
        std::cout << p << ".sample_ms=" << sample_ms << std::endl;
        std::cout << p << ".audio_probe_mode=" << audio_probe_mode << std::endl;
        std::cout << p << ".result=FAIL" << std::endl;
        flushAndExit(2);
    }

    const double sample_seconds = static_cast<double>(sample_ms) / 1000.0;
    const bool probe_ok = probe.overall == "PASS" && probe.width > 0 && probe.height > 0;
    const bool duration_ok = probe.duration <= 0.0 || probe.duration >= sample_seconds + 1.0;

    ScopedEnvOverride force_software_renderer("MVP_RENDERER_BACKEND", "software");
    std::unique_ptr<ScopedEnvOverride> force_audio_driver;
    std::unique_ptr<ScopedEnvOverride> force_disable_audio_output;
    if (disable_audio_output) {
        force_disable_audio_output = std::make_unique<ScopedEnvOverride>("MVP_DISABLE_AUDIO_OUTPUT", "1");
    } else {
        force_audio_driver = std::make_unique<ScopedEnvOverride>("SDL_AUDIODRIVER", "dummy");
    }

    // The player is intentionally left running: the process is terminated right after reporting.
    VideoPlayer player;
    player.setPreferHardwareDecode(false);
    const bool open_ok = player.open(media_file);
    bool entered_playback_loop = false;
    bool still_playing_after_window = false;
    double start_position = 0.0;
    double end_position = 0.0;
    double advanced_seconds = 0.0;
    double advance_ratio = 0.0;
    core::DiagnosticsSnapshot diag{};
    std::string renderer_backend = "None";
    std::string decoder_backend = "Unknown";

    if (open_ok) {
        player.play();
        start_position = player.getCurrentTime();
        entered_playback_loop = pumpPlayerForDuration(player, std::chrono::milliseconds(sample_ms));
        end_position = player.getCurrentTime();
        advanced_seconds = std::max(0.0, end_position - start_position);
        advance_ratio = sample_seconds > 0.0 ? advanced_seconds / sample_seconds : 0.0;
        still_playing_after_window = player.isPlaying();
        diag = player.getDiagnosticsSnapshot();
        renderer_backend = player.videoRendererBackendName();
        decoder_backend = player.videoDecoderBackendName();
    }

    const bool renderer_ok = renderer_backend == "SoftwareSDL";
    const bool decoder_ok = decoder_backend == "Software";
    const bool decoded_frames_ok = diag.decode_video_ok > 0 && diag.scheduler_video_decoded_frames > 0;
    const bool frame_queue_ok = diag.video_frame_queue_peak_size > 0;
    const bool rendered_ok = diag.render_frames > 0;
    const bool copy_back_free_ok = diag.video_copy_back_frames == 0;
    const bool position_advanced = advanced_seconds > 0.1;
    const bool real_frame_output_ok = decoded_frames_ok && frame_queue_ok && rendered_ok;
    const bool result = probe_ok && duration_ok && open_ok && entered_playback_loop &&
                        renderer_ok && decoder_ok && real_frame_output_ok && copy_back_free_ok;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".sample_ms=" << sample_ms << std::endl;
    std::cout << p << ".audio_probe_mode=" << audio_probe_mode << std::endl;
    std::cout << p << ".probe_overall=" << probe.overall << std::endl;
    std::cout << p << ".probe_width=" << probe.width << std::endl;
    std::cout << p << ".probe_height=" << probe.height << std::endl;
    std::cout << p << ".probe_fps=" << probe.fps << std::endl;
    std::cout << p << ".probe_duration=" << probe.duration << std::endl;
    std::cout << p << ".open_ok=" << boolText(open_ok) << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(entered_playback_loop) << std::endl;
    std::cout << p << ".still_playing_after_window=" << boolText(still_playing_after_window) << std::endl;
    std::cout << p << ".renderer_backend=" << renderer_backend << std::endl;
    std::cout << p << ".decoder_backend=" << decoder_backend << std::endl;
    std::cout << p << ".renderer_ok=" << boolText(renderer_ok) << std::endl;
    std::cout << p << ".decoder_ok=" << boolText(decoder_ok) << std::endl;
    std::cout << p << ".audio_output_initialized=" << boolText(diag.audio_output_initialized) << std::endl;
    std::cout << p << ".video_only_fallback=" << boolText(diag.video_only_fallback) << std::endl;
    std::cout << p << ".clock_source=" << clockSourceName(diag.clock_source) << std::endl;
    std::cout << p << ".audio_device_open_attempted=" << boolText(diag.audio_device_open_attempted) << std::endl;
    std::cout << p << ".audio_init_latency_ms=" << diag.audio_init_latency_ms << std::endl;
    std::cout << p << ".audio_init_strategy=" << diag.audio_init_strategy << std::endl;
    std::cout << p << ".audio_init_detail=" << diag.audio_init_detail << std::endl;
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
    std::cout << p << ".start_position=" << start_position << std::endl;
    std::cout << p << ".end_position=" << end_position << std::endl;
    std::cout << p << ".advanced_seconds=" << advanced_seconds << std::endl;
    std::cout << p << ".advance_ratio=" << advance_ratio << std::endl;
    std::cout << p << ".position_advanced=" << boolText(position_advanced) << std::endl;
    std::cout << p << ".demux_video_packets=" << diag.demux_video_packets << std::endl;
    std::cout << p << ".demux_ignored_packets=" << diag.demux_ignored_packets << std::endl;
    std::cout << p << ".demux_queue_drop_packets=" << diag.demux_queue_drop_packets << std::endl;
    std::cout << p << ".decode_video_ok=" << diag.decode_video_ok << std::endl;
    std::cout << p << ".stale_video_packets_dropped=" << diag.stale_video_packets_dropped << std::endl;
    std::cout << p << ".stale_video_frames_dropped=" << diag.stale_video_frames_dropped << std::endl;
    std::cout << p << ".stale_render_frames_dropped=" << diag.stale_render_frames_dropped << std::endl;
    std::cout << p << ".video_packet_dequeue_count=" << diag.video_packet_dequeue_count << std::endl;
    std::cout << p << ".video_send_packet_ok=" << diag.video_send_packet_ok << std::endl;
    std::cout << p << ".video_send_packet_last_ret=" << diag.video_send_packet_last_ret << std::endl;
    std::cout << p << ".decode_video_send_eagain=" << diag.decode_video_send_eagain << std::endl;
    std::cout << p << ".video_decoder_drain_signals=" << diag.video_decoder_drain_signals << std::endl;
    std::cout << p << ".scheduler_video_decoded_frames=" << diag.scheduler_video_decoded_frames << std::endl;
    std::cout << p << ".render_frames=" << diag.render_frames << std::endl;
    std::cout << p << ".video_frame_queue_peak_size=" << diag.video_frame_queue_peak_size << std::endl;
    std::cout << p << ".video_frame_queue_capacity=" << diag.video_frame_queue_capacity << std::endl;
    std::cout << p << ".video_frame_queue_push_timeouts=" << diag.video_frame_queue_push_timeouts << std::endl;
    std::cout << p << ".video_copy_back_frames=" << diag.video_copy_back_frames << std::endl;
    std::cout << p << ".video_swscale_frames=" << diag.video_swscale_frames << std::endl;
    std::cout << p << ".scheduler_late_drops=" << diag.scheduler_late_drops << std::endl;
    std::cout << p << ".scheduler_wait_events=" << diag.scheduler_wait_events << std::endl;
    std::cout << p << ".runtime_failure_stop_requests=" << diag.runtime_failure_stop_requests << std::endl;
    std::cout << p << ".runtime_failure_fail_sessions=" << diag.runtime_failure_fail_sessions << std::endl;
    std::cout << p << ".illegal_session_transitions=" << diag.illegal_session_transitions << std::endl;
    std::cout << p << ".illegal_run_transitions=" << diag.illegal_run_transitions << std::endl;
    std::cout << p << ".illegal_pipeline_transitions=" << diag.illegal_pipeline_transitions << std::endl;
    std::cout << p << ".decoded_frames_ok=" << boolText(decoded_frames_ok) << std::endl;
    std::cout << p << ".frame_queue_ok=" << boolText(frame_queue_ok) << std::endl;
    std::cout << p << ".rendered_ok=" << boolText(rendered_ok) << std::endl;
    std::cout << p << ".copy_back_free_ok=" << boolText(copy_back_free_ok) << std::endl;
    std::cout << p << ".real_frame_output_ok=" << boolText(real_frame_output_ok) << std::endl;
    std::cout << p << ".duration_ok=" << boolText(duration_ok) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;

    flushAndExit(result ? 0 : 2);
}

[[noreturn]] void runSoftwareVideoSendProbeAndExit(const std::string& media_file, int send_timeout_ms) {
    struct ProbeAvPacketDeleter {
        void operator()(AVPacket* packet) const noexcept {
            if (packet) {
                av_packet_free(&packet);
            }
        }
    };
    using ProbePacketPtr = std::unique_ptr<AVPacket, ProbeAvPacketDeleter>;

    const std::string p = "software-video-send-probe";
    const ProbeReport probe = collectFileProbeReport(media_file);
    if (send_timeout_ms < 100) {
        std::cout << p << ".path=" << media_file << std::endl;
        std::cout << p << ".send_timeout_ms=" << send_timeout_ms << std::endl;
        std::cout << p << ".result=FAIL" << std::endl;
        flushAndExit(2);
    }

    Demuxer demuxer;
    const bool open_ok = demuxer.open(media_file);
    const MediaInfo& info = demuxer.getMediaInfo();
    const bool has_video_stream = open_ok && info.video_stream_idx >= 0;
    AVFormatContext* fmt_ctx = open_ok ? demuxer.getFormatContext() : nullptr;
    AVStream* video_stream = (has_video_stream && fmt_ctx) ? fmt_ctx->streams[info.video_stream_idx] : nullptr;
    const AVCodec* codec =
        (video_stream && video_stream->codecpar) ? avcodec_find_decoder(video_stream->codecpar->codec_id) : nullptr;

    AVCodecContext* codec_ctx = nullptr;
    bool codec_ctx_alloc_ok = false;
    bool codec_ctx_config_ok = false;
    bool codec_open_ok = false;
    int open_ret = std::numeric_limits<int>::min();

    if (codec) {
        codec_ctx = avcodec_alloc_context3(codec);
        codec_ctx_alloc_ok = codec_ctx != nullptr;
        if (codec_ctx_alloc_ok &&
            avcodec_parameters_to_context(codec_ctx, video_stream->codecpar) >= 0) {
            codec_ctx->thread_count = 1;
            codec_ctx->thread_type = 0;
            codec_ctx->pkt_timebase = video_stream->time_base;
            codec_ctx->flags2 |= AV_CODEC_FLAG2_FAST;
            codec_ctx_config_ok = true;
            open_ret = avcodec_open2(codec_ctx, codec, nullptr);
            codec_open_ok = open_ret >= 0;
        }
    }

    AVPacket* packet = av_packet_alloc();
    bool packet_alloc_ok = packet != nullptr;
    bool packet_found = false;
    bool packet_queue_push_ok = false;
    bool packet_queue_pop_ok = false;
    uint64_t packets_read_total = 0;
    uint64_t video_packets_seen = 0;

    if (packet_alloc_ok && codec_open_ok) {
        while (demuxer.readPacket(packet)) {
            ++packets_read_total;
            if (packet->stream_index != info.video_stream_idx) {
                av_packet_unref(packet);
                continue;
            }
            ++video_packets_seen;
            packet_found = true;
            break;
        }
    }

    if (packet_found) {
        ThreadSafeQueue<ProbePacketPtr> packet_queue(1);
        ProbePacketPtr queued_packet(packet);
        packet = nullptr;
        packet_queue_push_ok = packet_queue.push(std::move(queued_packet), 20);
        if (packet_queue_push_ok) {
            ProbePacketPtr popped_packet;
            packet_queue_pop_ok = packet_queue.pop(popped_packet, 20) && popped_packet != nullptr;
            if (packet_queue_pop_ok) {
                packet = popped_packet.release();
            }
        }
        if (!packet_queue_pop_ok) {
            packet_found = false;
        }
    }

    int send_ret = std::numeric_limits<int>::min();
    int receive_ret = std::numeric_limits<int>::min();
    bool receive_got_frame = false;
    int pre_send_receive_ret = std::numeric_limits<int>::min();
    std::atomic<uint64_t> read_ahead_packets{0};
    std::atomic<bool> read_ahead_done{false};
    std::shared_ptr<SendProbeState> send_state = std::make_shared<SendProbeState>();
    std::atomic<bool>& send_started = send_state->started;
    std::atomic<bool>& send_completed = send_state->completed;
    std::atomic<int>& send_ret_atomic = send_state->ret;
    std::atomic<int64_t>& send_enter_ms = send_state->enter_ms;
    std::atomic<int64_t>& send_exit_ms = send_state->exit_ms;
    bool send_timed_out = false;

    std::thread read_ahead_thread;
    std::thread send_thread;
    if (packet_found) {
        read_ahead_thread = std::thread([&] {
            AVPacket* read_ahead_packet = av_packet_alloc();
            if (!read_ahead_packet) {
                read_ahead_done.store(true);
                return;
            }

            while (read_ahead_packets.load() < 512 && demuxer.readPacket(read_ahead_packet)) {
                read_ahead_packets.fetch_add(1);
                av_packet_unref(read_ahead_packet);
            }

            av_packet_free(&read_ahead_packet);
            read_ahead_done.store(true);
        });

        const auto read_ahead_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
        while (std::chrono::steady_clock::now() < read_ahead_deadline &&
               read_ahead_packets.load() < 64 &&
               !read_ahead_done.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }

        AVFrame* pre_send_frame = av_frame_alloc();
        if (pre_send_frame) {
            pre_send_receive_ret = avcodec_receive_frame(codec_ctx, pre_send_frame);
            av_frame_free(&pre_send_frame);
        }

        send_state->codec_ctx = codec_ctx;
        send_state->packet = packet;
        send_thread = std::thread([state = send_state] {
            state->started.store(true);
            state->enter_ms.store(std::chrono::duration_cast<std::chrono::milliseconds>(
                                      std::chrono::steady_clock::now().time_since_epoch())
                                      .count());
            const int ret = avcodec_send_packet(state->codec_ctx, state->packet);
            state->ret.store(ret);
            state->exit_ms.store(std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
            state->completed.store(true);
        });

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(send_timeout_ms);
        while (std::chrono::steady_clock::now() < deadline && !send_completed.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }

        if (send_completed.load()) {
            send_thread.join();
            send_ret = send_ret_atomic.load();

            AVFrame* frame = av_frame_alloc();
            if (frame) {
                receive_ret = avcodec_receive_frame(codec_ctx, frame);
                receive_got_frame = receive_ret >= 0;
                av_frame_free(&frame);
            }
        } else {
            // A hung send cannot be joined; the thread keeps send_state (and codec_ctx/packet) alive.
            send_timed_out = true;
            send_thread.detach();
        }
    }

    if (read_ahead_thread.joinable()) {
        read_ahead_thread.join();
    }

    const int64_t send_elapsed_ms =
        send_completed.load() && send_enter_ms.load() > 0 && send_exit_ms.load() >= send_enter_ms.load()
            ? (send_exit_ms.load() - send_enter_ms.load())
            : -1;
    const bool result = probe.overall == "PASS" && open_ok && has_video_stream && codec && codec_open_ok &&
                        packet_found && send_completed.load() && send_ret >= 0;
    const int final_send_ret = send_completed.load() ? send_ret_atomic.load() : std::numeric_limits<int>::min();

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".send_timeout_ms=" << send_timeout_ms << std::endl;
    std::cout << p << ".probe_overall=" << probe.overall << std::endl;
    std::cout << p << ".open_ok=" << boolText(open_ok) << std::endl;
    std::cout << p << ".has_video_stream=" << boolText(has_video_stream) << std::endl;
    std::cout << p << ".video_stream_index=" << info.video_stream_idx << std::endl;
    std::cout << p << ".codec_name=" << (codec && codec->name ? codec->name : "none") << std::endl;
    std::cout << p << ".codec_ctx_alloc_ok=" << boolText(codec_ctx_alloc_ok) << std::endl;
    std::cout << p << ".codec_ctx_config_ok=" << boolText(codec_ctx_config_ok) << std::endl;
    std::cout << p << ".codec_open_ok=" << boolText(codec_open_ok) << std::endl;
    std::cout << p << ".codec_open_ret=" << open_ret << std::endl;
    std::cout << p << ".codec_open_message=" << avErrorToString(open_ret) << std::endl;
    std::cout << p << ".thread_count=" << (codec_ctx ? codec_ctx->thread_count : -1) << std::endl;
    std::cout << p << ".thread_type=" << (codec_ctx ? codec_ctx->thread_type : -1) << std::endl;
    std::cout << p << ".packets_read_total=" << packets_read_total << std::endl;
    std::cout << p << ".video_packets_seen=" << video_packets_seen << std::endl;
    std::cout << p << ".packet_found=" << boolText(packet_found) << std::endl;
    std::cout << p << ".packet_queue_push_ok=" << boolText(packet_queue_push_ok) << std::endl;
    std::cout << p << ".packet_queue_pop_ok=" << boolText(packet_queue_pop_ok) << std::endl;
    std::cout << p << ".read_ahead_packets=" << read_ahead_packets.load() << std::endl;
    std::cout << p << ".read_ahead_done=" << boolText(read_ahead_done.load()) << std::endl;
    std::cout << p << ".packet_size=" << (packet_found ? packet->size : -1) << std::endl;
    std::cout << p << ".packet_pts=" << (packet_found ? packet->pts : AV_NOPTS_VALUE) << std::endl;
    std::cout << p << ".packet_dts=" << (packet_found ? packet->dts : AV_NOPTS_VALUE) << std::endl;
    std::cout << p << ".pre_send_receive_ret=" << pre_send_receive_ret << std::endl;
    std::cout << p << ".pre_send_receive_message=" << avErrorToString(pre_send_receive_ret) << std::endl;
    std::cout << p << ".send_started=" << boolText(send_started.load()) << std::endl;
    std::cout << p << ".send_completed=" << boolText(send_completed.load()) << std::endl;
    std::cout << p << ".send_timed_out=" << boolText(send_timed_out) << std::endl;
    std::cout << p << ".send_elapsed_ms=" << send_elapsed_ms << std::endl;
    std::cout << p << ".send_ret=" << final_send_ret << std::endl;
    std::cout << p << ".send_message=" << avErrorToString(final_send_ret) << std::endl;
    std::cout << p << ".receive_ret=" << receive_ret << std::endl;
    std::cout << p << ".receive_message=" << avErrorToString(receive_ret) << std::endl;
    std::cout << p << ".receive_got_frame=" << boolText(receive_got_frame) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;

    if (!send_state->codec_ctx) {
        if (packet) {
            av_packet_free(&packet);
        }
        if (codec_ctx) {
            avcodec_free_context(&codec_ctx);
        }
    }
    send_state.reset();

    flushAndExit(result ? 0 : 2);
}

}  // namespace vp::diagnostics
