#include "core/audio_tempo.h"

#include <cmath>
#include <cstdio>
#include <cstring>

extern "C" {
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavutil/channel_layout.h>
#include <libavutil/frame.h>
}

#include "logger.h"

namespace vp::core {

namespace {

bool describeDefaultLayout(int channels, char* buffer, size_t size) {
#if LIBAVUTIL_VERSION_MAJOR >= 57
    AVChannelLayout layout{};
    av_channel_layout_default(&layout, channels);
    const int ret = av_channel_layout_describe(&layout, buffer, size);
    av_channel_layout_uninit(&layout);
    return ret > 0;
#else
    std::snprintf(buffer, size, "0x%llx",
                  static_cast<unsigned long long>(av_get_default_channel_layout(channels)));
    return true;
#endif
}

bool setFrameLayout(AVFrame* frame, int channels) {
#if LIBAVUTIL_VERSION_MAJOR >= 57
    av_channel_layout_default(&frame->ch_layout, channels);
    return frame->ch_layout.nb_channels == channels;
#else
    frame->channels = channels;
    frame->channel_layout = static_cast<uint64_t>(av_get_default_channel_layout(channels));
    return frame->channel_layout != 0;
#endif
}

}  // namespace

AudioTempo::~AudioTempo() {
    reset();
}

void AudioTempo::reset() {
    if (graph_) {
        avfilter_graph_free(&graph_);
    }
    graph_ = nullptr;
    source_ = nullptr;
    sink_ = nullptr;
    sample_fmt_ = AV_SAMPLE_FMT_NONE;
    sample_rate_ = 0;
    channels_ = 0;
    tempo_ = 1.0;
    input_samples_ = 0;
    output_samples_ = 0;
}

bool AudioTempo::build(AVSampleFormat sample_fmt, int sample_rate, int channels, double tempo) {
    reset();
    const char* fmt_name = av_get_sample_fmt_name(sample_fmt);
    char layout_name[64] = {};
    if (!fmt_name || !describeDefaultLayout(channels, layout_name, sizeof(layout_name))) {
        return false;
    }

    graph_ = avfilter_graph_alloc();
    if (!graph_) {
        return false;
    }
    char src_args[256];
    std::snprintf(src_args, sizeof(src_args), "time_base=1/%d:sample_rate=%d:sample_fmt=%s:channel_layout=%s",
                  sample_rate, sample_rate, fmt_name, layout_name);
    char tempo_args[64];
    std::snprintf(tempo_args, sizeof(tempo_args), "tempo=%.4f", tempo);
    char format_args[256];
    std::snprintf(format_args, sizeof(format_args), "sample_fmts=%s:sample_rates=%d:channel_layouts=%s",
                  fmt_name, sample_rate, layout_name);

    AVFilterContext* tempo_ctx = nullptr;
    AVFilterContext* format_ctx = nullptr;
    const bool created =
        avfilter_graph_create_filter(&source_, avfilter_get_by_name("abuffer"), "in", src_args, nullptr, graph_) >= 0 &&
        avfilter_graph_create_filter(&tempo_ctx, avfilter_get_by_name("atempo"), "tempo", tempo_args, nullptr, graph_) >= 0 &&
        avfilter_graph_create_filter(&format_ctx, avfilter_get_by_name("aformat"), "fmt", format_args, nullptr, graph_) >= 0 &&
        avfilter_graph_create_filter(&sink_, avfilter_get_by_name("abuffersink"), "out", nullptr, nullptr, graph_) >= 0;
    if (!created ||
        avfilter_link(source_, 0, tempo_ctx, 0) < 0 ||
        avfilter_link(tempo_ctx, 0, format_ctx, 0) < 0 ||
        avfilter_link(format_ctx, 0, sink_, 0) < 0 ||
        avfilter_graph_config(graph_, nullptr) < 0) {
        reset();
        return false;
    }

    sample_fmt_ = sample_fmt;
    sample_rate_ = sample_rate;
    channels_ = channels;
    tempo_ = tempo;
    return true;
}

bool AudioTempo::process(const AudioFrame& in,
                         AVSampleFormat sample_fmt,
                         double tempo,
                         std::vector<uint8_t>& out,
                         double& out_pts) {
    out.clear();
    const int bytes_per_sample = av_get_bytes_per_sample(sample_fmt);
    if (av_sample_fmt_is_planar(sample_fmt) || bytes_per_sample <= 0 || in.channels <= 0 || in.sample_rate <= 0) {
        return false;
    }

    const bool rebuild = !graph_ || sample_fmt != sample_fmt_ || in.sample_rate != sample_rate_ ||
                         in.channels != channels_ || std::abs(tempo - tempo_) > 1e-6;
    if (rebuild) {
        if (std::abs(tempo - failed_tempo_) < 1e-6) {
            return false;
        }
        if (!build(sample_fmt, in.sample_rate, in.channels, tempo)) {
            failed_tempo_ = tempo;
            LOG_WARNING("[音频变速][建立滤镜] 结果=失败；倍速=" << tempo << "；采样率=" << in.sample_rate
                        << "；声道=" << in.channels << "；处理=按原速输出音频");
            return false;
        }
        failed_tempo_ = 0.0;
        base_pts_ = in.pts;
        LOG_INFO("[音频变速][建立滤镜] 结果=成功；倍速=" << tempo << "；采样率=" << in.sample_rate
                 << "；声道=" << in.channels << "；起始pts=" << in.pts);
    }

    const int frame_bytes = bytes_per_sample * in.channels;
    const int nb_samples = static_cast<int>(in.samples.size() / static_cast<size_t>(frame_bytes));
    if (nb_samples <= 0) {
        return true;
    }

    AVFrame* frame = av_frame_alloc();
    if (!frame) {
        return false;
    }
    frame->format = sample_fmt;
    frame->sample_rate = in.sample_rate;
    frame->nb_samples = nb_samples;
    frame->pts = input_samples_;
    if (!setFrameLayout(frame, in.channels) || av_frame_get_buffer(frame, 0) < 0) {
        av_frame_free(&frame);
        return false;
    }
    std::memcpy(frame->data[0], in.samples.data(), static_cast<size_t>(nb_samples) * frame_bytes);
    input_samples_ += nb_samples;
    const int add_ret = av_buffersrc_add_frame(source_, frame);
    av_frame_free(&frame);
    if (add_ret < 0) {
        return false;
    }

    // Media time advances `tempo` seconds per output second; filter latency stays a small constant offset.
    out_pts = base_pts_ + static_cast<double>(output_samples_) * tempo_ / static_cast<double>(sample_rate_);
    AVFrame* filtered = av_frame_alloc();
    if (!filtered) {
        return false;
    }
    while (av_buffersink_get_frame(sink_, filtered) >= 0) {
        const size_t bytes = static_cast<size_t>(filtered->nb_samples) * frame_bytes;
        out.insert(out.end(), filtered->data[0], filtered->data[0] + bytes);
        output_samples_ += filtered->nb_samples;
        av_frame_unref(filtered);
    }
    av_frame_free(&filtered);
    return true;
}

}  // namespace vp::core
