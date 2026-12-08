#pragma once

// Internal core header (includes FFmpeg); owned by PlayerCore.
extern "C" {
#include <libavcodec/avcodec.h>
}

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "core/decode_types.h"
#include "core/frame.h"
#include "core/runtime_counters.h"
#include "core/video_decoder_resources.h"
#include "decoder/decoder_capability.h"
#include "demuxer.h"

namespace vp::filters {
class FilterPipeline;
}  // namespace vp::filters

namespace vp::render {
class IVideoRenderer;
}  // namespace vp::render

namespace vp::core {

struct VideoDecoderOpenRequest {
    const AVCodecParameters* codec_params{nullptr};
    const MediaInfo* info{nullptr};
    std::vector<decoder::DecoderBackend> backend_candidates;
    render::IVideoRenderer* renderer{nullptr};
    bool prefer_hardware_decode{true};
};

struct VideoDecoderOpenResult {
    std::string candidates;
    std::string selected;
    std::string fallback_reason;
};

// Borrowed for a single decode() call; the session must not keep any of these.
struct VideoDecodeEnvironment {
    PacketQueue* packet_queue{nullptr};
    RuntimeCounters* counters{nullptr};
    render::IVideoRenderer* renderer{nullptr};
    const filters::FilterPipeline* filter_pipeline{nullptr};
    std::function<bool(TimelineSerial)> is_accepted_serial;
    std::function<TimelineSerial()> current_serial;
    std::function<TimelineSerial()> accepted_serial;
    std::function<void(const char*)> log_diagnostics;
};

// Not thread-safe: PlayerCore serialises decode/flushForSeek/release under video_codec_mutex_.
// Address must stay stable while open, because the FFmpeg get_format callback uses it as opaque.
class VideoDecoderSession {
public:
    VideoDecoderSession() = default;
    VideoDecoderSession(const VideoDecoderSession&) = delete;
    VideoDecoderSession& operator=(const VideoDecoderSession&) = delete;

    bool open(const VideoDecoderOpenRequest& request, VideoDecoderOpenResult& result);
    bool decode(VideoFrame& out, const VideoDecodeEnvironment& env, PendingRuntimeFailure& failure);
    void flushForSeek();
    void release();
    void resetLogThrottle();

    bool isOpen() const;
    decoder::DecoderBackend backend() const;
    double frameDurationFromFramerate() const;

private:
    bool tryConfigureHardwareDecode(const AVCodec* codec,
                                    AVCodecContext* codec_ctx,
                                    decoder::DecoderBackend backend,
                                    render::IVideoRenderer* renderer);
    bool configureHardwareFramesContext(AVCodecContext* codec_ctx);
    bool configureD3D11HardwareFramesContext(AVCodecContext* codec_ctx);
    static AVPixelFormat selectVideoPixelFormat(AVCodecContext* ctx, const AVPixelFormat* pix_fmts);
    static AVPixelFormat selectSoftwarePixelFormat(const AVPixelFormat* pix_fmts);
    bool prepareVideoOutputFrame(AVFrame* decoded_frame, VideoFrame& out, const VideoDecodeEnvironment& env);
    bool ensureVideoScaler(const AVFrame* src_frame);
    bool convertVideoFrameToYuv420(const AVFrame* src_frame, AVFrame* dst_frame);
    void releaseVideoScaler();

    CodecContextPtr video_codec_ctx_;
    BufferRefPtr video_hw_device_ctx_;
    AVPixelFormat video_hw_pixel_fmt_{AV_PIX_FMT_NONE};
    decoder::DecoderBackend video_decoder_backend_{decoder::DecoderBackend::Software};
    SwsContextPtr video_sws_ctx_;
    int video_sws_src_width_{0};
    int video_sws_src_height_{0};
    AVPixelFormat video_sws_src_fmt_{AV_PIX_FMT_NONE};
    AVRational video_time_base_{0, 1};
    TimelineSerial video_decoder_packet_serial_{kInvalidTimelineSerial};
    bool video_decoder_draining_{false};
    std::atomic<int64_t> last_video_decode_issue_log_ms_{0};
    std::atomic<bool> first_video_send_started_logged_{false};
    std::atomic<bool> first_video_send_completed_logged_{false};
};

size_t selectVideoFrameQueueCapacity(const MediaInfo& info, decoder::DecoderBackend backend);
std::string backendOrderToString(const std::vector<decoder::DecoderBackend>& order);

}  // namespace vp::core