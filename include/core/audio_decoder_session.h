#pragma once

// Internal core header (includes FFmpeg); owned by PlayerCore.
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/samplefmt.h>
}

#include <cstdint>
#include <functional>

#include "core/decode_types.h"
#include "core/frame.h"
#include "core/runtime_counters.h"
#include "core/video_decoder_resources.h"

namespace vp::core {

// Borrowed for a single decode() call; the session must not keep any of these.
struct AudioDecodeEnvironment {
    PacketQueue* packet_queue{nullptr};
    RuntimeCounters* counters{nullptr};
    AVSampleFormat output_sample_format{AV_SAMPLE_FMT_NONE};
    int output_sample_rate{0};
    int output_channels{0};
    std::function<bool(TimelineSerial)> is_accepted_serial;
    std::function<void(const char*)> log_diagnostics;
};

// Not thread-safe: PlayerCore serialises decode/flushForSeek/release under audio_codec_mutex_.
class AudioDecoderSession {
public:
    AudioDecoderSession() = default;
    AudioDecoderSession(const AudioDecoderSession&) = delete;
    AudioDecoderSession& operator=(const AudioDecoderSession&) = delete;

    bool open(const AVCodecParameters* audio_params, AVRational time_base);
    bool decode(AudioFrame& out, const AudioDecodeEnvironment& env, PendingRuntimeFailure& failure);
    void flushForSeek();
    void release();

    bool isOpen() const;

private:
    bool ensureAudioResampler(const AVFrame* frame, const AudioDecodeEnvironment& env);
    void releaseAudioResampler();

    CodecContextPtr audio_codec_ctx_;
    SwrContextPtr audio_swr_ctx_;
    uint64_t swr_in_channel_layout_{0};
    uint64_t swr_out_channel_layout_{0};
    int swr_in_channels_{0};
    int swr_out_channels_{0};
    AVSampleFormat swr_in_sample_fmt_{AV_SAMPLE_FMT_NONE};
    AVSampleFormat swr_out_sample_fmt_{AV_SAMPLE_FMT_NONE};
    int swr_in_sample_rate_{0};
    int swr_out_sample_rate_{0};
    AVRational audio_time_base_{0, 1};
    TimelineSerial audio_decoder_packet_serial_{kInvalidTimelineSerial};
    bool audio_decoder_draining_{false};
};

}  // namespace vp::core