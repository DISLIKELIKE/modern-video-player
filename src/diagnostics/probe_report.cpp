#include "diagnostics/probe_report.h"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <sstream>

#include "diagnostics/diagnostic_support.h"
#include "media/ffmpeg_channel_layout_compat.h"
#include "media/format_support.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
#include <libavutil/log.h>
}

namespace vp::diagnostics {

namespace {

void detectProbeStreams(AVFormatContext* fmt_ctx, int& video_stream_idx, int& audio_stream_idx) {
    video_stream_idx = av_find_best_stream(fmt_ctx, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (video_stream_idx < 0) {
        video_stream_idx = -1;
    }

    audio_stream_idx = av_find_best_stream(fmt_ctx, AVMEDIA_TYPE_AUDIO, -1, video_stream_idx, nullptr, 0);
    if (audio_stream_idx < 0) {
        audio_stream_idx = -1;
    }

    for (unsigned int i = 0; i < fmt_ctx->nb_streams; ++i) {
        AVStream* stream = fmt_ctx->streams[i];
        if (!stream || !stream->codecpar) {
            continue;
        }
        if (video_stream_idx < 0 && stream->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
            video_stream_idx = static_cast<int>(i);
        }
        if (audio_stream_idx < 0 && stream->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            audio_stream_idx = static_cast<int>(i);
        }
    }
}

}  // namespace

ProbeReport collectFileProbeReport(const std::string& path) {
    ProbeReport report;
    report.path = path;

    ScopedAvLogLevel quiet_logs(AV_LOG_QUIET);

    AVFormatContext* fmt_ctx = nullptr;
    AVDictionary* options = nullptr;
    av_dict_set(&options, "probesize", "104857600", 0);
    av_dict_set(&options, "analyzeduration", "10000000", 0);
    av_dict_set(&options, "fflags", "+genpts", 0);

    const int open_ret = avformat_open_input(&fmt_ctx, path.c_str(), nullptr, &options);
    av_dict_free(&options);
    if (open_ret != 0 || !fmt_ctx) {
        report.reason = "failed to open input";
        return report;
    }

    report.open = "PASS";

    if (avformat_find_stream_info(fmt_ctx, nullptr) < 0) {
        report.reason = "failed to read stream info";
        avformat_close_input(&fmt_ctx);
        return report;
    }

    detectProbeStreams(fmt_ctx, report.video_stream, report.audio_stream);

    report.container_ext = extensionFromPath(path);
    const bool container_supported = media::FormatSupport::isContainerSupported(report.container_ext);
    report.container_status = container_supported ? "PASS" : "PARTIAL";

    bool video_status_ok = false;
    bool audio_status_ok = false;
    uint64_t video_bitrate = 0;

    if (report.video_stream >= 0 &&
        report.video_stream < static_cast<int>(fmt_ctx->nb_streams)) {
        AVStream* video_stream = fmt_ctx->streams[report.video_stream];
        report.video_codec = avcodec_get_name(video_stream->codecpar->codec_id);
        video_status_ok = media::FormatSupport::isVideoCodecLikelySupported(report.video_codec);
        report.video_status = video_status_ok ? "PASS" : "PARTIAL";
        report.width = video_stream->codecpar->width;
        report.height = video_stream->codecpar->height;
        const AVRational fps_rate = video_stream->avg_frame_rate.num > 0
            ? video_stream->avg_frame_rate
            : video_stream->r_frame_rate;
        if (fps_rate.num > 0 && fps_rate.den > 0) {
            report.fps = av_q2d(fps_rate);
        }
        if (video_stream->codecpar->bit_rate > 0) {
            video_bitrate = static_cast<uint64_t>(video_stream->codecpar->bit_rate);
        }
    } else {
        report.video_status = "PARTIAL";
        report.video_codec = "none";
    }

    if (report.audio_stream >= 0 &&
        report.audio_stream < static_cast<int>(fmt_ctx->nb_streams)) {
        AVStream* audio_stream = fmt_ctx->streams[report.audio_stream];
        report.audio_codec = avcodec_get_name(audio_stream->codecpar->codec_id);
        audio_status_ok = media::FormatSupport::isAudioCodecLikelySupported(report.audio_codec);
        report.audio_status = audio_status_ok ? "PASS" : "PARTIAL";
        report.audio_channels = std::max(1, media::ffmpeg_compat::codecParametersChannels(audio_stream->codecpar, 2));
    } else {
        report.audio_status = "PARTIAL";
        report.audio_codec = "none";
        report.audio_channels = 0;
    }

    if (fmt_ctx->duration > 0) {
        report.duration = fmt_ctx->duration / static_cast<double>(AV_TIME_BASE);
    }

    media::PlaybackCapabilityTarget target{};
    target.width = report.width;
    target.height = report.height;
    target.fps = report.fps;
    target.audio_channels = std::max(1, report.audio_channels);
    target.video_bitrate = video_bitrate;
    const auto decision = media::FormatSupport::evaluatePlaybackTarget(target);
    report.realtime = decision.suitable_for_realtime;
    report.recommend_hw = decision.recommends_hardware_decode;
    report.recommend_d3d11 = decision.recommends_d3d11_renderer;
    report.reason = decision.reason;

    const bool partial = !container_supported || !video_status_ok || !audio_status_ok;
    report.overall = partial ? "PARTIAL" : "PASS";
    report.exit_code = partial ? 2 : 0;

    avformat_close_input(&fmt_ctx);
    return report;
}

int64_t collectFormatBitrateBitsPerSecond(const std::string& path) {
    ScopedAvLogLevel quiet_logs(AV_LOG_ERROR);
    AVFormatContext* fmt_ctx = nullptr;
    if (avformat_open_input(&fmt_ctx, path.c_str(), nullptr, nullptr) < 0 || !fmt_ctx) {
        return 0;
    }

    avformat_find_stream_info(fmt_ctx, nullptr);
    const int64_t bitrate = std::max<int64_t>(0, fmt_ctx->bit_rate);
    avformat_close_input(&fmt_ctx);
    return bitrate;
}

void printFileProbeTextReport(const ProbeReport& report) {
    std::cout << "probe.path=" << report.path << std::endl;
    std::cout << "probe.open=" << report.open << std::endl;
    std::cout << "probe.overall=" << report.overall << std::endl;
    std::cout << "probe.container_ext=" << report.container_ext << std::endl;
    std::cout << "probe.container_status=" << report.container_status << std::endl;
    std::cout << "probe.video_stream=" << report.video_stream << std::endl;
    std::cout << "probe.video_codec=" << report.video_codec << std::endl;
    std::cout << "probe.video_status=" << report.video_status << std::endl;
    std::cout << "probe.audio_stream=" << report.audio_stream << std::endl;
    std::cout << "probe.audio_codec=" << report.audio_codec << std::endl;
    std::cout << "probe.audio_status=" << report.audio_status << std::endl;
    std::cout << "probe.width=" << report.width << std::endl;
    std::cout << "probe.height=" << report.height << std::endl;
    std::cout << "probe.fps=" << report.fps << std::endl;
    std::cout << "probe.audio_channels=" << report.audio_channels << std::endl;
    std::cout << "probe.duration=" << report.duration << std::endl;
    std::cout << "probe.realtime=" << (report.realtime ? "true" : "false") << std::endl;
    std::cout << "probe.recommend_hw=" << (report.recommend_hw ? "true" : "false") << std::endl;
    std::cout << "probe.recommend_d3d11=" << (report.recommend_d3d11 ? "true" : "false") << std::endl;
    std::cout << "probe.reason=" << report.reason << std::endl;
}

void printFileProbeJsonReport(const ProbeReport& report) {
    std::ostringstream json;
    json << "{\n";
    json << "  \"path\": \"" << jsonEscape(report.path) << "\",\n";
    json << "  \"open\": \"" << report.open << "\",\n";
    json << "  \"overall\": \"" << report.overall << "\",\n";
    json << "  \"container\": {\n";
    json << "    \"ext\": \"" << jsonEscape(report.container_ext) << "\",\n";
    json << "    \"status\": \"" << report.container_status << "\"\n";
    json << "  },\n";
    json << "  \"video\": {\n";
    json << "    \"stream\": " << report.video_stream << ",\n";
    json << "    \"codec\": \"" << jsonEscape(report.video_codec) << "\",\n";
    json << "    \"status\": \"" << report.video_status << "\",\n";
    json << "    \"width\": " << report.width << ",\n";
    json << "    \"height\": " << report.height << ",\n";
    json << "    \"fps\": " << std::fixed << std::setprecision(3) << report.fps << "\n";
    json << "  },\n";
    json << "  \"audio\": {\n";
    json << "    \"stream\": " << report.audio_stream << ",\n";
    json << "    \"codec\": \"" << jsonEscape(report.audio_codec) << "\",\n";
    json << "    \"status\": \"" << report.audio_status << "\",\n";
    json << "    \"channels\": " << report.audio_channels << "\n";
    json << "  },\n";
    json << "  \"recommendation\": {\n";
    json << "    \"realtime\": " << (report.realtime ? "true" : "false") << ",\n";
    json << "    \"hardware_decode\": " << (report.recommend_hw ? "true" : "false") << ",\n";
    json << "    \"d3d11_renderer\": " << (report.recommend_d3d11 ? "true" : "false") << ",\n";
    json << "    \"reason\": \"" << jsonEscape(report.reason) << "\"\n";
    json << "  },\n";
    json << "  \"duration\": " << std::fixed << std::setprecision(3) << report.duration << ",\n";
    json << "  \"exit_code\": " << report.exit_code << "\n";
    json << "}\n";
    std::cout << json.str();
}

}  // namespace vp::diagnostics
