#include "core/audio_decoder_session.h"

#include <algorithm>
#include <cstdint>
#include <limits>

extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/mathematics.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
#include <libswresample/version.h>
}

#include "logger.h"
#include "media/ffmpeg_channel_layout_compat.h"

namespace vp::core {

namespace {

bool channelLayoutEquals(uint64_t lhs_layout, int lhs_channels, uint64_t rhs_layout, int rhs_channels) {

    return lhs_layout == rhs_layout && lhs_channels == rhs_channels;

}



}  // namespace

bool AudioDecoderSession::isOpen() const {
    return static_cast<bool>(audio_codec_ctx_);
}

/// seek 时冲刷解码器、清除排空状态并释放重采样器。
void AudioDecoderSession::flushForSeek() {
    if (audio_codec_ctx_) {
        avcodec_flush_buffers(audio_codec_ctx_.get());
    }
    audio_decoder_draining_ = false;
    audio_decoder_packet_serial_ = kInvalidTimelineSerial;
    releaseAudioResampler();
}

/// 释放音频解码器与重采样器。
void AudioDecoderSession::release() {
    releaseAudioResampler();
    audio_decoder_draining_ = false;
    audio_decoder_packet_serial_ = kInvalidTimelineSerial;
    audio_codec_ctx_.reset();
}


bool AudioDecoderSession::open(const AVCodecParameters* audio_params, AVRational time_base) {


    const AVCodec* codec = audio_params ? avcodec_find_decoder(audio_params->codec_id) : nullptr;

    if (!codec) {

        return false;

    }

    audio_codec_ctx_.reset(avcodec_alloc_context3(codec));

    if (!audio_codec_ctx_) {

        return false;

    }

    if (avcodec_parameters_to_context(audio_codec_ctx_.get(), audio_params) < 0) {

        return false;

    }

    audio_codec_ctx_->pkt_timebase = time_base;

    audio_codec_ctx_->thread_count = 0;

    audio_codec_ctx_->thread_type = FF_THREAD_FRAME;

    if (avcodec_open2(audio_codec_ctx_.get(), codec, nullptr) < 0) {

        return false;

    }

    audio_time_base_ = time_base;

    return true;

}



bool AudioDecoderSession::ensureAudioResampler(const AVFrame* frame, const AudioDecodeEnvironment& env) {

    if (!frame) {

        return false;

    }



    const AVSampleFormat in_sample_fmt = static_cast<AVSampleFormat>(frame->format);

    AVSampleFormat out_sample_fmt = env.output_sample_format;

    if (out_sample_fmt == AV_SAMPLE_FMT_NONE) {

        out_sample_fmt = AV_SAMPLE_FMT_S16;

    }



    const int in_sample_rate = std::max(1, frame->sample_rate);

    const int out_sample_rate = std::max(1, env.output_sample_rate);

    const int codec_channels = media::ffmpeg_compat::codecContextChannels(audio_codec_ctx_.get(), 2);
    const int in_channels = std::max(1, media::ffmpeg_compat::frameChannels(frame, codec_channels));
    const int out_channels = std::max(1, env.output_channels);

    uint64_t desired_in_layout = media::ffmpeg_compat::frameChannelLayout(frame);
    if (desired_in_layout == 0) {
        desired_in_layout = media::ffmpeg_compat::codecContextChannelLayout(audio_codec_ctx_.get());
    }
    if (desired_in_layout == 0) {
        desired_in_layout = media::ffmpeg_compat::defaultChannelLayout(in_channels);
    }

    uint64_t desired_out_layout = media::ffmpeg_compat::defaultChannelLayout(out_channels);
    if (desired_out_layout == 0) {
        desired_out_layout = media::ffmpeg_compat::codecContextChannelLayout(audio_codec_ctx_.get());
    }
    if (desired_out_layout == 0) {
        return false;
    }

    bool need_reinit = (audio_swr_ctx_ == nullptr) ||

                       (swr_in_sample_fmt_ != in_sample_fmt) ||

                       (swr_out_sample_fmt_ != out_sample_fmt) ||

                       (swr_in_sample_rate_ != in_sample_rate) ||

                       (swr_out_sample_rate_ != out_sample_rate) ||

                       !channelLayoutEquals(swr_in_channel_layout_, swr_in_channels_, desired_in_layout, in_channels) ||

                       !channelLayoutEquals(swr_out_channel_layout_, swr_out_channels_, desired_out_layout, out_channels);



    if (!need_reinit) {

        return true;

    }



    releaseAudioResampler();

    swr_in_channel_layout_ = desired_in_layout;
    swr_out_channel_layout_ = desired_out_layout;
    swr_in_channels_ = in_channels;
    swr_out_channels_ = out_channels;



    swr_in_sample_fmt_ = in_sample_fmt;

    swr_out_sample_fmt_ = out_sample_fmt;

    swr_in_sample_rate_ = in_sample_rate;

    swr_out_sample_rate_ = out_sample_rate;



#if LIBSWRESAMPLE_VERSION_MAJOR >= 4 && LIBAVUTIL_VERSION_MAJOR >= 57
    AVChannelLayout swr_in_layout{};
    AVChannelLayout swr_out_layout{};
    if (av_channel_layout_from_mask(&swr_in_layout, swr_in_channel_layout_) < 0 ||
        av_channel_layout_from_mask(&swr_out_layout, swr_out_channel_layout_) < 0) {
        av_channel_layout_uninit(&swr_in_layout);
        av_channel_layout_uninit(&swr_out_layout);
        releaseAudioResampler();
        return false;
    }

    SwrContext* swr_raw = nullptr;
    const int swr_alloc_ret = swr_alloc_set_opts2(&swr_raw,
                                                  &swr_out_layout,
                                                  swr_out_sample_fmt_,
                                                  swr_out_sample_rate_,
                                                  &swr_in_layout,
                                                  swr_in_sample_fmt_,
                                                  swr_in_sample_rate_,
                                                  0,
                                                  nullptr);
    audio_swr_ctx_.reset(swr_raw);
    av_channel_layout_uninit(&swr_in_layout);
    av_channel_layout_uninit(&swr_out_layout);
    if (swr_alloc_ret < 0 || !audio_swr_ctx_ || swr_init(audio_swr_ctx_.get()) < 0) {
#else
    audio_swr_ctx_.reset(swr_alloc_set_opts(nullptr,
                                            static_cast<int64_t>(swr_out_channel_layout_),
                                            swr_out_sample_fmt_,
                                            swr_out_sample_rate_,
                                            static_cast<int64_t>(swr_in_channel_layout_),
                                            swr_in_sample_fmt_,
                                            swr_in_sample_rate_,
                                            0,
                                            nullptr));
    if (!audio_swr_ctx_ || swr_init(audio_swr_ctx_.get()) < 0) {
#endif

        releaseAudioResampler();

        return false;

    }



    return true;

}



/// 释放音频重采样上下文，并清空输入输出布局缓存。

void AudioDecoderSession::releaseAudioResampler() {

    audio_swr_ctx_.reset();

    swr_in_channel_layout_ = 0;

    swr_out_channel_layout_ = 0;

    swr_in_channels_ = 0;

    swr_out_channels_ = 0;

    swr_in_sample_fmt_ = AV_SAMPLE_FMT_NONE;

    swr_out_sample_fmt_ = AV_SAMPLE_FMT_NONE;

    swr_in_sample_rate_ = 0;

    swr_out_sample_rate_ = 0;

}



bool AudioDecoderSession::decode(AudioFrame& out, const AudioDecodeEnvironment& env, PendingRuntimeFailure& failure) {

    PacketQueue* const packet_queue = env.packet_queue;

    RuntimeCounters& counters = *env.counters;


    AVFrame* frame = av_frame_alloc();

    if (!frame) {

        return deferRuntimeFailure(failure, ErrorCode::DecoderInitFailed,
                                    "failed to allocate audio decode frame",
                                    "audio decode frame alloc failure",
                                    FailureRecoveryPolicy::FailSession);

    }

    TimelineSerial frame_serial = kInvalidTimelineSerial;



    while (true) {

        av_frame_unref(frame);

        int ret = avcodec_receive_frame(audio_codec_ctx_.get(), frame);

        if (ret >= 0) {

            frame_serial = audio_decoder_packet_serial_;

            if (!env.is_accepted_serial(frame_serial)) {

                counters.stale_audio_frames_dropped.fetch_add(1);

                env.log_diagnostics("adec-stale-frame");

                continue;

            }

            break;

        }

        if (ret == AVERROR_EOF) {

            av_frame_free(&frame);

            return false;

        }

        if (ret != AVERROR(EAGAIN)) {

            av_frame_free(&frame);

            return deferRuntimeFailure(failure, ErrorCode::DecoderInitFailed,
                                        "audio decoder receive_frame failed",
                                        "audio decoder receive failure",
                                        FailureRecoveryPolicy::StopPlayback);

        }



        DemuxPacket demux_packet;

        if (packet_queue->pop(demux_packet, 20) && demux_packet.packet) {

            if (!env.is_accepted_serial(demux_packet.serial)) {

                counters.stale_audio_packets_dropped.fetch_add(1);

                env.log_diagnostics("adec-stale-packet");

                continue;

            }

            audio_decoder_draining_ = false;

            ret = avcodec_send_packet(audio_codec_ctx_.get(), demux_packet.packet.get());

            if (ret == AVERROR(EAGAIN)) {

                counters.decode_audio_send_eagain.fetch_add(1);

                continue;

            }

            if (ret == AVERROR_EOF) {

                audio_decoder_draining_ = true;

                av_frame_free(&frame);

                return false;

            }

            if (ret < 0) {

                av_frame_free(&frame);

                return deferRuntimeFailure(failure, ErrorCode::DecoderInitFailed,
                                            "audio decoder send_packet failed",
                                            "audio decoder send failure",
                                            FailureRecoveryPolicy::StopPlayback);

            }

            audio_decoder_packet_serial_ = demux_packet.serial;

            continue;

        }



        if (!packet_queue->isEof()) {

            av_frame_free(&frame);

            return false;

        }

        if (audio_decoder_draining_) {

            av_frame_free(&frame);

            return false;

        }



        ret = avcodec_send_packet(audio_codec_ctx_.get(), nullptr);

        if (ret == AVERROR(EAGAIN)) {

            counters.decode_audio_send_eagain.fetch_add(1);

            continue;

        }

        if (ret == AVERROR_EOF) {

            audio_decoder_draining_ = true;

            av_frame_free(&frame);

            return false;

        }

        if (ret < 0) {

            av_frame_free(&frame);

            return deferRuntimeFailure(failure, ErrorCode::DecoderInitFailed,
                                        "audio decoder drain send_packet failed",
                                        "audio decoder drain send failure",
                                        FailureRecoveryPolicy::StopPlayback);

        }

        audio_decoder_draining_ = true;

        counters.audio_decoder_drain_signals.fetch_add(1);

    }



    // Resample/convert to the SDL output format expected by AudioPlayer.

    if (!ensureAudioResampler(frame, env)) {

        av_frame_free(&frame);

        return deferRuntimeFailure(failure, ErrorCode::AudioInitFailed,
                                    "failed to configure audio resampler",
                                    "audio resampler setup failure",
                                    FailureRecoveryPolicy::FailSession);

    }



    const int channels = std::max(1, swr_out_channels_);

    const int64_t dst_nb_samples_i64 = av_rescale_rnd(

        swr_get_delay(audio_swr_ctx_.get(), frame->sample_rate) + frame->nb_samples,

        swr_out_sample_rate_, frame->sample_rate, AV_ROUND_UP);

    const int dst_nb_samples = static_cast<int>(std::min<int64_t>(

        dst_nb_samples_i64, std::numeric_limits<int>::max()));



    uint8_t* dst_data = nullptr;

    int dst_linesize = 0;

    if (av_samples_alloc(&dst_data, &dst_linesize, channels, dst_nb_samples, swr_out_sample_fmt_, 0) < 0) {

        av_frame_free(&frame);

        return deferRuntimeFailure(failure, ErrorCode::AudioInitFailed,
                                    "failed to allocate audio conversion buffer",
                                    "audio conversion buffer alloc failure",
                                    FailureRecoveryPolicy::FailSession);

    }



    const int converted = swr_convert(audio_swr_ctx_.get(), &dst_data, dst_nb_samples,

                                      (const uint8_t**)frame->extended_data, frame->nb_samples);

    if (converted <= 0) {

        av_freep(&dst_data);

        av_frame_free(&frame);

        return deferRuntimeFailure(failure, ErrorCode::AudioInitFailed,
                                    "audio resampler convert failed",
                                    "audio resampler convert failure",
                                    FailureRecoveryPolicy::FailSession);

    }

    // Prefer decoder timing metadata, and fall back to sample math when needed.

    const int byte_count = av_samples_get_buffer_size(

        nullptr, channels, converted, swr_out_sample_fmt_, 1);

    if (byte_count <= 0) {

        av_freep(&dst_data);

        av_frame_free(&frame);

        return deferRuntimeFailure(failure, ErrorCode::AudioInitFailed,
                                    "audio conversion produced invalid byte count",
                                    "audio conversion byte count failure",
                                    FailureRecoveryPolicy::FailSession);

    }



    out.samples.assign(dst_data, dst_data + std::max(0, byte_count));

    out.sample_rate = swr_out_sample_rate_;

    out.channels = channels;

    out.serial = frame_serial;

    out.valid = !out.samples.empty();

    if (frame->pts != AV_NOPTS_VALUE) {

        out.pts = frame->pts * av_q2d(audio_time_base_);

        out.duration = media::ffmpeg_compat::frameDuration(frame) * av_q2d(audio_time_base_);

    } else {

        out.pts = 0.0;

        out.duration = 0.0;

    }

    if (out.duration <= 0.0 && out.sample_rate > 0) {

        const int bytes_per_sample = av_get_bytes_per_sample(swr_out_sample_fmt_);

        if (bytes_per_sample > 0 && out.channels > 0) {

            out.duration = static_cast<double>(out.samples.size()) /

                           static_cast<double>(out.sample_rate * out.channels * bytes_per_sample);

        }

    }

    if (out.valid) {

        counters.decode_audio_ok.fetch_add(1);

        env.log_diagnostics(audio_decoder_draining_ ? "adec-drain" : "adec");

    }



    av_freep(&dst_data);

    av_frame_free(&frame);

    return out.valid;

}



}  // namespace vp::core
