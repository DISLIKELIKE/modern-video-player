#include "core/video_decoder_session.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

extern "C" {
#include <libavutil/error.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

#if defined(_WIN32)
#include <d3d11.h>
#include <libavutil/hwcontext_d3d11va.h>
#endif

#include "decoder/decoder_factory.h"
#include "filters/filter_pipeline.h"
#include "logger.h"
#include "media/ffmpeg_channel_layout_compat.h"
#include "platform/env.h"
#include "platform/hw_device_factory.h"
#include "render/video_renderer.h"

namespace vp::core {

namespace {

constexpr size_t kMinVideoFrameQueueCapacity = 16;
constexpr size_t kMaxVideoFrameQueueCapacitySoftware = 24;
constexpr size_t kMaxVideoFrameQueueCapacityHardware = 24;

int64_t nowSteadyMs() {

    return std::chrono::duration_cast<std::chrono::milliseconds>(

               std::chrono::steady_clock::now().time_since_epoch())

        .count();

}



template <typename T>

T clampValue(T value, T min_value, T max_value) {

    return std::max(min_value, std::min(max_value, value));

}



void updateMaxAtomic(std::atomic<uint64_t>& target, uint64_t value) {

    uint64_t current = target.load();

    while (value > current && !target.compare_exchange_weak(current, value)) {

    }

}



bool isHardwareDecoderBackend(decoder::DecoderBackend backend) {

    switch (backend) {

    case decoder::DecoderBackend::D3D11VA:

    case decoder::DecoderBackend::VAAPI:

        return true;

    default:

        return false;

    }

}

std::string codecThreadTypeToString(int thread_type) {

    if (thread_type == 0) {

        return "none";

    }



    std::string name;

    if ((thread_type & FF_THREAD_SLICE) != 0) {

        name += "slice";

    }

    if ((thread_type & FF_THREAD_FRAME) != 0) {

        if (!name.empty()) {

            name += "+";

        }

        name += "frame";

    }

    return name.empty() ? "unknown" : name;

}



double framePtsSeconds(const AVFrame* frame, AVRational time_base) {

    if (!frame) {

        return 0.0;

    }

    const int64_t pts = frame->best_effort_timestamp != AV_NOPTS_VALUE

                            ? frame->best_effort_timestamp

                            : frame->pts;

    if (pts == AV_NOPTS_VALUE) {

        return 0.0;

    }

    return static_cast<double>(pts) * av_q2d(time_base);

}



bool isHardwarePixelFormat(AVPixelFormat format) {

    const AVPixFmtDescriptor* desc = av_pix_fmt_desc_get(format);

    return desc && (desc->flags & AV_PIX_FMT_FLAG_HWACCEL) != 0;

}



std::string avErrorToString(int error_code) {

    char buffer[AV_ERROR_MAX_STRING_SIZE] = {};

    if (av_strerror(error_code, buffer, sizeof(buffer)) == 0) {

        return std::string(buffer);

    }

    return "unknown";

}



}  // namespace

size_t selectVideoFrameQueueCapacity(const MediaInfo& info, decoder::DecoderBackend backend) {

    const double fps = info.fps > 1.0 ? info.fps : 30.0;

    const int64_t pixel_count = static_cast<int64_t>(std::max(0, info.width)) *

                                static_cast<int64_t>(std::max(0, info.height));



    double target_buffer_seconds = 0.28;

    if (fps >= 50.0) {

        target_buffer_seconds += 0.14;

    }

    if (pixel_count >= 1920LL * 1080LL) {

        target_buffer_seconds += 0.10;

    }

    if (pixel_count >= 3840LL * 2160LL) {

        target_buffer_seconds += 0.08;

    }



    const size_t requested = static_cast<size_t>(std::ceil(fps * target_buffer_seconds));

    const size_t max_capacity =

        isHardwareDecoderBackend(backend) ? kMaxVideoFrameQueueCapacityHardware

                                          : kMaxVideoFrameQueueCapacitySoftware;

    return clampValue<size_t>(requested, kMinVideoFrameQueueCapacity, max_capacity);

}



std::string backendOrderToString(const std::vector<decoder::DecoderBackend>& order) {

    if (order.empty()) {

        return "none";

    }



    std::string result;

    for (size_t i = 0; i < order.size(); ++i) {

        if (i > 0) {

            result += " -> ";

        }

        result += decoder::DecoderFactory::backendName(order[i]);

    }

    return result;

}

bool VideoDecoderSession::isOpen() const {
    return static_cast<bool>(video_codec_ctx_);
}

decoder::DecoderBackend VideoDecoderSession::backend() const {
    return video_decoder_backend_;
}

/// 按编码器帧率估算单帧时长；帧率未知时返回 0。
double VideoDecoderSession::frameDurationFromFramerate() const {
    if (video_codec_ctx_ && video_codec_ctx_->framerate.num > 0 && video_codec_ctx_->framerate.den > 0) {
        return 1.0 / av_q2d(video_codec_ctx_->framerate);
    }
    return 0.0;
}

/// seek 时冲刷解码器内部缓存并清除排空状态。
void VideoDecoderSession::flushForSeek() {
    if (video_codec_ctx_) {
        avcodec_flush_buffers(video_codec_ctx_.get());
    }
    video_decoder_draining_ = false;
    video_decoder_packet_serial_ = kInvalidTimelineSerial;
}

/// 释放解码器、硬件设备上下文与缩放资源，回到软件后端初始状态。
void VideoDecoderSession::release() {
    releaseVideoScaler();
    video_decoder_draining_ = false;
    video_decoder_packet_serial_ = kInvalidTimelineSerial;
    video_hw_device_ctx_.reset();
    video_hw_pixel_fmt_ = AV_PIX_FMT_NONE;
    video_decoder_backend_ = decoder::DecoderBackend::Software;
    video_codec_ctx_.reset();
}

void VideoDecoderSession::resetLogThrottle() {
    last_video_decode_issue_log_ms_.store(0);
    first_video_send_started_logged_.store(false);
    first_video_send_completed_logged_.store(false);
}
bool VideoDecoderSession::open(const VideoDecoderOpenRequest& request, VideoDecoderOpenResult& result) {

    if (!request.info) {
        return false;
    }
    const MediaInfo& info = *request.info;


    const AVCodecParameters* video_params = request.codec_params;

    const AVCodec* codec = video_params ? avcodec_find_decoder(video_params->codec_id) : nullptr;

    if (!codec) {

        return false;

    }



    auto configure_video_codec_ctx = [&](AVCodecContext* ctx, decoder::DecoderBackend backend) -> bool {

        if (!ctx || avcodec_parameters_to_context(ctx, video_params) < 0) {

            return false;

        }



        if (backend == decoder::DecoderBackend::Software) {

            // Keep software video decode conservative first; current scheduler model

            // must prove it can stably produce frames before re-enabling aggressive threading.

            ctx->thread_count = 1;

            ctx->thread_type = 0;

        } else {

            int thread_type = 0;

            if ((codec->capabilities & AV_CODEC_CAP_SLICE_THREADS) != 0) {

                thread_type |= FF_THREAD_SLICE;

            }

            if ((codec->capabilities & AV_CODEC_CAP_FRAME_THREADS) != 0) {

                thread_type |= FF_THREAD_FRAME;

            }

            ctx->thread_count = 0;  // auto

            ctx->thread_type = thread_type;

        }

        ctx->pkt_timebase = info.video_time_base;

        ctx->flags2 |= AV_CODEC_FLAG2_FAST;

        return true;

    };



    auto reset_video_hw_binding = [&]() {

        if (video_codec_ctx_) {

            if (video_codec_ctx_->hw_device_ctx) {

                av_buffer_unref(&video_codec_ctx_->hw_device_ctx);

            }

            // Keep a valid pixel-format callback for software and hardware paths.
            // Some FFmpeg builds may call get_format lazily on first send_packet.
            video_codec_ctx_->get_format = &VideoDecoderSession::selectVideoPixelFormat;

            video_codec_ctx_->opaque = this;

        }

        video_hw_device_ctx_.reset();

        video_hw_pixel_fmt_ = AV_PIX_FMT_NONE;

        video_decoder_backend_ = decoder::DecoderBackend::Software;

    };



    auto try_open_video_decoder_with_backend = [&](decoder::DecoderBackend backend) -> bool {

        video_codec_ctx_.reset();

        video_codec_ctx_.reset(avcodec_alloc_context3(codec));

        if (!video_codec_ctx_ || !configure_video_codec_ctx(video_codec_ctx_.get(), backend)) {

            return false;

        }



        reset_video_hw_binding();



        bool backend_ready = false;

        switch (backend) {

        case decoder::DecoderBackend::Software:

            backend_ready = true;

            break;

        case decoder::DecoderBackend::D3D11VA:

        case decoder::DecoderBackend::VAAPI:

            backend_ready = tryConfigureHardwareDecode(codec, video_codec_ctx_.get(), backend, request.renderer);

            break;

        default:

            LOG_WARNING("Unsupported decoder backend candidate: "

                        << decoder::DecoderFactory::backendName(backend));

            backend_ready = false;

            break;

        }



        if (!backend_ready) {

            reset_video_hw_binding();

            return false;

        }



        if (isHardwareDecoderBackend(backend)) {

            const size_t planned_queue_capacity = selectVideoFrameQueueCapacity(info, backend);

            video_codec_ctx_->extra_hw_frames = static_cast<int>(clampValue<size_t>(

                planned_queue_capacity / 2,

                8,

                16));

            LOG_INFO("Configuring " << decoder::DecoderFactory::backendName(backend)
                     << " decoder with extra_hw_frames="

                     << video_codec_ctx_->extra_hw_frames

                     << " for planned video queue capacity " << planned_queue_capacity);

        }



        if (avcodec_open2(video_codec_ctx_.get(), codec, nullptr) < 0) {

            LOG_WARNING("avcodec_open2 failed for backend "

                        << decoder::DecoderFactory::backendName(backend)

                        << ", retrying next candidate");

            reset_video_hw_binding();

            return false;

        }



        if (isHardwareDecoderBackend(backend) &&
            video_decoder_backend_ != backend) {

            LOG_WARNING(decoder::DecoderFactory::backendName(backend)
                        << " decoder initialization downgraded to "
                        << decoder::DecoderFactory::backendName(video_decoder_backend_)
                        << " during format negotiation");

        }



        LOG_INFO("Video decoder backend: " << decoder::DecoderFactory::backendName(video_decoder_backend_));

        LOG_INFO("Video decoder threading: backend="

                 << decoder::DecoderFactory::backendName(video_decoder_backend_)

                 << " thread_count=" << video_codec_ctx_->thread_count

                 << " thread_type=" << codecThreadTypeToString(video_codec_ctx_->thread_type));

        return true;

    };



    const std::string codec_name = codec->name ? codec->name : "unknown";
    std::vector<decoder::DecoderBackend> backend_order = request.backend_candidates;
    if (backend_order.empty()) {
        backend_order.push_back(decoder::DecoderBackend::Software);
    }

    result.candidates = backendOrderToString(backend_order);

    LOG_INFO("Video decoder backend candidates for codec " << codec_name
             << ": " << backendOrderToString(backend_order));

    bool opened_video_decoder = false;
    bool decoder_fallback_triggered = false;

    for (size_t index = 0; index < backend_order.size(); ++index) {
        const decoder::DecoderBackend backend = backend_order[index];
        if (try_open_video_decoder_with_backend(backend)) {
            opened_video_decoder = true;
            if (index > 0) {
                decoder_fallback_triggered = true;
            }
            break;
        }
        decoder_fallback_triggered = true;
    }

    if (!opened_video_decoder) {

        reset_video_hw_binding();

        video_codec_ctx_.reset();

        return false;

    }

    result.selected = decoder::DecoderFactory::backendName(video_decoder_backend_);
    result.fallback_reason =
        decoder_fallback_triggered ? "fallback-after-decoder-failure" : "none";



    if (video_decoder_backend_ == decoder::DecoderBackend::Software && !request.prefer_hardware_decode) {

        LOG_INFO("Hardware decode disabled by config, using software decode backend");

    }



    if (video_codec_ctx_ && !isHardwareDecoderBackend(video_decoder_backend_)) {

        if (video_codec_ctx_->hw_device_ctx) {

            av_buffer_unref(&video_codec_ctx_->hw_device_ctx);

            }

        // Preserve a non-null format-selection callback on software decode path.
        video_codec_ctx_->get_format = &VideoDecoderSession::selectVideoPixelFormat;

        video_codec_ctx_->opaque = this;

    }



    video_time_base_ = info.video_time_base;

    return true;
}

/// 在 Windows 上为视频解码器绑定 D3D11VA 设备；失败时回退软解。

/// 在 get_format() 阶段为 D3D11VA decoder 配置可直接做 shader sampling 的 frames ctx。
bool VideoDecoderSession::configureD3D11HardwareFramesContext(AVCodecContext* codec_ctx) {

#if defined(_WIN32)

    if (!codec_ctx || !video_hw_device_ctx_ || video_hw_pixel_fmt_ == AV_PIX_FMT_NONE) {

        return false;

    }



    AVBufferRef* frames_ref = nullptr;

    const int params_ret = avcodec_get_hw_frames_parameters(codec_ctx, video_hw_device_ctx_.get(), video_hw_pixel_fmt_, &frames_ref);

    if (params_ret < 0 || !frames_ref) {

        LOG_WARNING("Failed to query D3D11VA frames parameters for shader-resource pool: "

                    << avErrorToString(params_ret) << " (" << params_ret << ")");

        return false;

    }



    auto* frames_ctx = reinterpret_cast<AVHWFramesContext*>(frames_ref->data);

    auto* d3d11_frames_ctx = frames_ctx ? reinterpret_cast<AVD3D11VAFramesContext*>(frames_ctx->hwctx) : nullptr;

    if (!frames_ctx || !d3d11_frames_ctx) {

        LOG_WARNING("D3D11VA frames parameters returned empty hw frames context, fallback to decoder-owned surfaces");

        av_buffer_unref(&frames_ref);

        return false;

    }



    const UINT original_bind_flags = d3d11_frames_ctx->BindFlags;

    d3d11_frames_ctx->BindFlags |= D3D11_BIND_SHADER_RESOURCE;

    if (frames_ctx->initial_pool_size > 0 && codec_ctx->extra_hw_frames > 0) {

        frames_ctx->initial_pool_size += codec_ctx->extra_hw_frames;

    }



    const UINT requested_bind_flags = d3d11_frames_ctx->BindFlags;

    const int initial_pool_size = frames_ctx->initial_pool_size;

    const AVPixelFormat sw_format = frames_ctx->sw_format;

    const int width = frames_ctx->width;

    const int height = frames_ctx->height;

    const int init_ret = av_hwframe_ctx_init(frames_ref);

    if (init_ret < 0) {

        LOG_WARNING("Failed to initialize D3D11VA shader-resource frames context, fallback to decoder-owned surfaces: "

                    << avErrorToString(init_ret) << " (" << init_ret << ")"

                    << " original_bind_flags=" << original_bind_flags

                    << " requested_bind_flags=" << requested_bind_flags

                    << " initial_pool_size=" << initial_pool_size);

        av_buffer_unref(&frames_ref);

        return false;

    }



    codec_ctx->hw_frames_ctx = frames_ref;

    LOG_INFO("Configured D3D11VA frames context for direct shader sampling: bind_flags="

             << requested_bind_flags

             << " initial_pool_size=" << initial_pool_size

             << " sw_format=" << (av_get_pix_fmt_name(sw_format) ? av_get_pix_fmt_name(sw_format) : "unknown")

             << " size=" << width << "x" << height);

    return true;

#else

    (void)codec_ctx;

    return false;

#endif

}
bool VideoDecoderSession::configureHardwareFramesContext(AVCodecContext* codec_ctx) {

    if (video_decoder_backend_ == decoder::DecoderBackend::D3D11VA) {

        return configureD3D11HardwareFramesContext(codec_ctx);

    }

    return true;

}

bool VideoDecoderSession::tryConfigureHardwareDecode(const AVCodec* codec,
                                                     AVCodecContext* codec_ctx,
                                                     decoder::DecoderBackend backend,
                                                     render::IVideoRenderer* renderer) {

    if (!codec || !codec_ctx || !platform::HwDeviceFactory::supportsBackend(backend)) {

        return false;

    }

    const std::string codec_name = codec->name ? codec->name : "unknown";
    std::string probe_detail;
    video_hw_pixel_fmt_ = AV_PIX_FMT_NONE;
    if (!platform::HwDeviceFactory::findCodecHardwarePixelFormat(
            codec, backend, &video_hw_pixel_fmt_, &probe_detail) ||
        video_hw_pixel_fmt_ == AV_PIX_FMT_NONE) {

        LOG_WARNING("Codec " << codec_name
                    << " has no " << decoder::DecoderFactory::backendName(backend)
                    << " HW config (" << probe_detail << "), fallback to software decode");
        return false;

    }

    render::NativeDeviceView native_device{};
    if (backend == decoder::DecoderBackend::D3D11VA && renderer) {

        native_device = renderer->nativeDeviceView();

    }

    const char* requested_device_name = nullptr;
#if defined(__linux__)
    std::optional<std::string> env_device;
    if (backend == decoder::DecoderBackend::VAAPI) {

        env_device = platform::readEnvVar("MVP_VAAPI_DEVICE");
        if (env_device && !env_device->empty()) {

            requested_device_name = env_device->c_str();

        }

    }
#endif

    platform::HardwareDeviceCreateResult create_result{};
    const bool create_ok = platform::HwDeviceFactory::createHardwareDeviceContext(
        {backend, native_device, requested_device_name}, &create_result);
    if (!create_ok || !create_result.device_context) {

        LOG_WARNING("Failed to create "
                    << decoder::DecoderFactory::backendName(backend)
                    << " device context, fallback to software decode: "
                    << create_result.detail);
        video_hw_pixel_fmt_ = AV_PIX_FMT_NONE;
        return false;

    }

    video_hw_device_ctx_.reset(create_result.device_context);
    codec_ctx->get_format = &VideoDecoderSession::selectVideoPixelFormat;
    codec_ctx->opaque = this;
    codec_ctx->hw_device_ctx = av_buffer_ref(video_hw_device_ctx_.get());
    if (!codec_ctx->hw_device_ctx) {

        LOG_WARNING("Failed to attach "
                    << decoder::DecoderFactory::backendName(backend)
                    << " device context, fallback to software decode");
        video_hw_device_ctx_.reset();
        video_hw_pixel_fmt_ = AV_PIX_FMT_NONE;
        return false;

    }

    video_decoder_backend_ = backend;
    LOG_INFO(decoder::DecoderFactory::backendName(backend)
             << " decoder hardware device context prepared: mode="
             << create_result.detail
             << " hw_pixel_format="
             << (av_get_pix_fmt_name(video_hw_pixel_fmt_) ? av_get_pix_fmt_name(video_hw_pixel_fmt_) : "unknown")
             << (requested_device_name ? std::string(" device=") + requested_device_name : std::string()));
    return true;

}



AVPixelFormat VideoDecoderSession::selectVideoPixelFormat(AVCodecContext* ctx, const AVPixelFormat* pix_fmts) {

    if (!pix_fmts) {

        return AV_PIX_FMT_NONE;

    }



    if (ctx && ctx->opaque) {

        auto* self = static_cast<VideoDecoderSession*>(ctx->opaque);

        if (self->video_hw_pixel_fmt_ != AV_PIX_FMT_NONE) {

            for (const AVPixelFormat* p = pix_fmts; *p != AV_PIX_FMT_NONE; ++p) {

                if (*p == self->video_hw_pixel_fmt_) {

                    if (!self->video_hw_device_ctx_) {

                        LOG_WARNING(decoder::DecoderFactory::backendName(self->video_decoder_backend_)
                                    << " device context is missing during get_format, fallback to software decode backend");

                        self->video_hw_pixel_fmt_ = AV_PIX_FMT_NONE;

                        self->video_decoder_backend_ = decoder::DecoderBackend::Software;

                        return selectSoftwarePixelFormat(pix_fmts);

                    }

                    if (!self->configureHardwareFramesContext(ctx)) {

                        LOG_WARNING("Continuing with decoder-owned hardware surfaces because frames context setup failed");

                    }

                    return *p;

                }

            }

            LOG_WARNING("Requested hardware pixel format "
                        << (av_get_pix_fmt_name(self->video_hw_pixel_fmt_)
                                ? av_get_pix_fmt_name(self->video_hw_pixel_fmt_)
                                : "unknown")
                        << " not offered by decoder, fallback to software decode backend");

            self->video_hw_pixel_fmt_ = AV_PIX_FMT_NONE;

            self->video_decoder_backend_ = decoder::DecoderBackend::Software;

            return selectSoftwarePixelFormat(pix_fmts);

        }

    }



    return selectSoftwarePixelFormat(pix_fmts);

}

AVPixelFormat VideoDecoderSession::selectSoftwarePixelFormat(const AVPixelFormat* pix_fmts) {

    if (!pix_fmts) {

        return AV_PIX_FMT_NONE;

    }



    for (const AVPixelFormat* p = pix_fmts; *p != AV_PIX_FMT_NONE; ++p) {

        if (!isHardwarePixelFormat(*p)) {

            return *p;

        }

    }



    return pix_fmts[0];

}
bool VideoDecoderSession::prepareVideoOutputFrame(AVFrame* decoded_frame,
                                                  VideoFrame& out,
                                                  const VideoDecodeEnvironment& env) {

    render::IVideoRenderer* const renderer = env.renderer;

    RuntimeCounters& counters = *env.counters;


    if (!decoded_frame || !out.frame) {

        return false;

    }



    const AVPixelFormat decoded_format = static_cast<AVPixelFormat>(decoded_frame->format);

    const bool renderer_supports_native =

        renderer && renderer->supportsNativeFrameFormat(decoded_format);

    const bool video_filters_enabled = (env.filter_pipeline && env.filter_pipeline->hasEnabledVideoFilters());

    const bool renderer_accepts_native = renderer_supports_native && !video_filters_enabled;

    if (renderer_supports_native && video_filters_enabled) {

        counters.video_filter_blocked_native_frames.fetch_add(1);

    }

    if (renderer_accepts_native) {

        counters.video_native_output_frames.fetch_add(1);

        return true;

    }



    AVFrame* software_frame = nullptr;

    AVFrame* src_frame = decoded_frame;



    if (video_hw_pixel_fmt_ != AV_PIX_FMT_NONE && decoded_frame->format == video_hw_pixel_fmt_) {

        software_frame = av_frame_alloc();

        if (!software_frame) {

            return false;

        }



        const auto copy_back_start = std::chrono::steady_clock::now();

        if (av_hwframe_transfer_data(software_frame, decoded_frame, 0) < 0 ||

            av_frame_copy_props(software_frame, decoded_frame) < 0) {

            av_frame_free(&software_frame);

            return false;

        }

        const uint64_t copy_back_us = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(

                                                                std::chrono::steady_clock::now() - copy_back_start)

                                                                .count());

        counters.video_copy_back_frames.fetch_add(1);

        counters.video_copy_back_time_us_total.fetch_add(copy_back_us);

        updateMaxAtomic(counters.video_copy_back_time_us_max, copy_back_us);

        src_frame = software_frame;

    }



    const AVPixelFormat output_format = static_cast<AVPixelFormat>(src_frame->format);

    const bool renderer_supports_direct_frame =

        renderer && renderer->supportsDirectFrameFormat(output_format);



    bool ok = true;

    if (renderer_supports_direct_frame && !video_filters_enabled) {

        if (src_frame != out.frame) {

            av_frame_unref(out.frame);

            ok = av_frame_ref(out.frame, src_frame) >= 0;

        }

    } else if (src_frame->format != AV_PIX_FMT_YUV420P) {

        AVFrame* conversion_source = src_frame;

        AVFrame* source_ref = nullptr;

        if (conversion_source == out.frame) {

            source_ref = av_frame_alloc();

            if (!source_ref || av_frame_ref(source_ref, out.frame) < 0) {

                if (source_ref) {

                    av_frame_free(&source_ref);

                }

                if (software_frame) {

                    av_frame_free(&software_frame);

                }

                return false;

            }

            conversion_source = source_ref;

        }



        const auto swscale_start = std::chrono::steady_clock::now();

        ok = convertVideoFrameToYuv420(conversion_source, out.frame);

        if (ok) {

            const uint64_t swscale_us = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(

                                                                  std::chrono::steady_clock::now() - swscale_start)

                                                                  .count());

            counters.video_swscale_frames.fetch_add(1);

            counters.video_swscale_time_us_total.fetch_add(swscale_us);

            updateMaxAtomic(counters.video_swscale_time_us_max, swscale_us);

        }

        if (source_ref) {

            av_frame_free(&source_ref);

        }

    } else if (src_frame != out.frame) {

        av_frame_unref(out.frame);

        ok = av_frame_ref(out.frame, src_frame) >= 0;

    }



    if (software_frame) {

        av_frame_free(&software_frame);

    }

    return ok;

}



/// 按当前源帧尺寸和像素格式准备 `swscale` 上下文。

bool VideoDecoderSession::ensureVideoScaler(const AVFrame* src_frame) {

    if (!src_frame || src_frame->width <= 0 || src_frame->height <= 0 || src_frame->format == AV_PIX_FMT_NONE) {

        return false;

    }



    const AVPixelFormat src_fmt = static_cast<AVPixelFormat>(src_frame->format);

    if (video_sws_ctx_ &&

        video_sws_src_width_ == src_frame->width &&

        video_sws_src_height_ == src_frame->height &&

        video_sws_src_fmt_ == src_fmt) {

        return true;

    }



    releaseVideoScaler();

    video_sws_ctx_.reset(sws_getContext(src_frame->width, src_frame->height, src_fmt,

                                        src_frame->width, src_frame->height, AV_PIX_FMT_YUV420P,

                                        SWS_BILINEAR, nullptr, nullptr, nullptr));

    if (!video_sws_ctx_) {

        return false;

    }



    video_sws_src_width_ = src_frame->width;

    video_sws_src_height_ = src_frame->height;

    video_sws_src_fmt_ = src_fmt;

    return true;

}



/// 把任意输入像素格式转换为渲染链统一使用的 `YUV420P`。

bool VideoDecoderSession::convertVideoFrameToYuv420(const AVFrame* src_frame, AVFrame* dst_frame) {

    if (!src_frame || !dst_frame || !ensureVideoScaler(src_frame)) {

        return false;

    }



    av_frame_unref(dst_frame);

    dst_frame->format = AV_PIX_FMT_YUV420P;

    dst_frame->width = src_frame->width;

    dst_frame->height = src_frame->height;



    if (av_frame_get_buffer(dst_frame, 32) < 0 ||

        av_frame_make_writable(dst_frame) < 0 ||

        av_frame_copy_props(dst_frame, src_frame) < 0) {

        av_frame_unref(dst_frame);

        return false;

    }



    const int scaled = sws_scale(video_sws_ctx_.get(),

                                 src_frame->data,

                                 src_frame->linesize,

                                 0,

                                 src_frame->height,

                                 dst_frame->data,

                                 dst_frame->linesize);

    if (scaled <= 0) {

        av_frame_unref(dst_frame);

        return false;

    }



    return true;

}



void VideoDecoderSession::releaseVideoScaler() {

    video_sws_ctx_.reset();

    video_sws_src_width_ = 0;

    video_sws_src_height_ = 0;

    video_sws_src_fmt_ = AV_PIX_FMT_NONE;

}



bool VideoDecoderSession::decode(VideoFrame& out, const VideoDecodeEnvironment& env, PendingRuntimeFailure& failure) {

    PacketQueue* const packet_queue = env.packet_queue;

    RuntimeCounters& counters = *env.counters;


    const auto maybe_log_decode_issue = [&](const std::string& reason) {

        const int64_t now_ms = nowSteadyMs();

        int64_t last_ms = last_video_decode_issue_log_ms_.load();

        while (last_ms == 0 || now_ms - last_ms >= 1000) {

            if (last_video_decode_issue_log_ms_.compare_exchange_weak(last_ms, now_ms)) {

                LOG_WARNING("Video decode stalled: " << reason

                            << " backend=" << decoder::DecoderFactory::backendName(video_decoder_backend_)

                            << " pkt_q=" << packet_queue->size()

                            << " eof=" << (packet_queue->isEof() ? "true" : "false")

                            << " timeline=" << env.current_serial()

                            << " accepted=" << env.accepted_serial()

                            << " decode_ok=" << counters.decode_video_ok.load()

                            << " pkt_deq=" << counters.video_packet_dequeue_count.load()

                            << " send_ok=" << counters.video_send_packet_ok.load()

                            << " last_send_ret=" << counters.video_send_packet_last_ret.load()

                            << " send_eagain=" << counters.decode_video_send_eagain.load()

                            << " draining=" << (video_decoder_draining_ ? "true" : "false"));

                break;

            }

        }

    };



    while (true) {

        av_frame_unref(out.frame);

        int ret = avcodec_receive_frame(video_codec_ctx_.get(), out.frame);

        if (ret >= 0) {

            const TimelineSerial frame_serial = video_decoder_packet_serial_;

            if (!env.is_accepted_serial(frame_serial)) {

                counters.stale_video_frames_dropped.fetch_add(1);

                env.log_diagnostics("vdec-stale-frame");

                continue;

            }

            if (!prepareVideoOutputFrame(out.frame, out, env)) {

                const AVPixelFormat format = static_cast<AVPixelFormat>(out.frame->format);

                const char* format_name = av_get_pix_fmt_name(format);

                LOG_WARNING("prepareVideoOutputFrame failed for decoded video frame: format="

                            << (format_name ? format_name : "unknown")

                            << " size=" << out.frame->width << "x" << out.frame->height

                            << " backend=" << decoder::DecoderFactory::backendName(video_decoder_backend_));

                return deferRuntimeFailure(failure, ErrorCode::DecoderInitFailed,
                                            "failed to prepare video output frame",
                                            "video output frame prepare failed",
                                            FailureRecoveryPolicy::FailSession);

            }

            out.valid = true;

            out.pts = framePtsSeconds(out.frame, video_time_base_);

            const int64_t frame_duration = media::ffmpeg_compat::frameDuration(out.frame);
            if (frame_duration > 0) {

                out.duration = frame_duration * av_q2d(video_time_base_);

            } else if (video_codec_ctx_->framerate.num > 0 && video_codec_ctx_->framerate.den > 0) {

                out.duration = 1.0 / av_q2d(video_codec_ctx_->framerate);

            } else {

                out.duration = 0.0;

            }

            out.serial = frame_serial;

            counters.decode_video_ok.fetch_add(1);

            env.log_diagnostics(video_decoder_draining_ ? "vdec-drain" : "vdec-recv");

            return true;

        }

        if (ret == AVERROR_EOF) {

            return false;

        }

        if (ret != AVERROR(EAGAIN)) {

            LOG_WARNING("avcodec_receive_frame failed for video decoder backend "

                        << decoder::DecoderFactory::backendName(video_decoder_backend_)

                        << ": " << avErrorToString(ret) << " (" << ret << ")");

            return deferRuntimeFailure(failure, ErrorCode::DecoderInitFailed,
                                        "video decoder receive_frame failed",
                                        "video decoder receive failure",
                                        FailureRecoveryPolicy::StopPlayback);

        }



        DemuxPacket demux_packet;

        if (packet_queue->pop(demux_packet, 20) && demux_packet.packet) {

            counters.video_packet_dequeue_count.fetch_add(1);

            if (!env.is_accepted_serial(demux_packet.serial)) {

                counters.stale_video_packets_dropped.fetch_add(1);

                env.log_diagnostics("vdec-stale-packet");

                continue;

            }

            if (platform::envFlagEnabled("MVP_FORCE_FAIL_SESSION_ON_VIDEO_DECODE") &&
                counters.runtime_failure_fail_sessions.load() == 0 &&
                counters.video_send_packet_ok.load() == 0) {

                LOG_WARNING("Forced FailSession injection at video decode boundary"
                            << " serial=" << demux_packet.serial
                            << " timeline=" << env.current_serial()
                            << " accepted=" << env.accepted_serial());

                return deferRuntimeFailure(failure, ErrorCode::DecoderInitFailed,
                                            "forced fail-session injection (video decode)",
                                            "forced fail-session video decode injection",
                                            FailureRecoveryPolicy::FailSession);

            }

            video_decoder_draining_ = false;

            bool expected = false;

            if (first_video_send_started_logged_.compare_exchange_strong(expected, true)) {

                LOG_INFO("Video decode first send_packet start: backend="

                         << decoder::DecoderFactory::backendName(video_decoder_backend_)

                         << " packet_size=" << demux_packet.packet->size

                         << " pts=" << demux_packet.packet->pts

                         << " dts=" << demux_packet.packet->dts

                         << " serial=" << demux_packet.serial);

            }

            ret = avcodec_send_packet(video_codec_ctx_.get(), demux_packet.packet.get());

            counters.video_send_packet_last_ret.store(ret);

            expected = false;

            if (first_video_send_completed_logged_.compare_exchange_strong(expected, true)) {

                LOG_INFO("Video decode first send_packet returned: backend="

                         << decoder::DecoderFactory::backendName(video_decoder_backend_)

                         << " ret=" << ret

                         << " message=" << avErrorToString(ret)

                         << " serial=" << demux_packet.serial);

            }

            if (ret == AVERROR(EAGAIN)) {

                counters.decode_video_send_eagain.fetch_add(1);

                continue;

            }

            if (ret == AVERROR_EOF) {

                video_decoder_draining_ = true;

                return false;

            }

            if (ret < 0) {

                LOG_WARNING("avcodec_send_packet failed for video decoder backend "

                            << decoder::DecoderFactory::backendName(video_decoder_backend_)

                            << ": " << avErrorToString(ret) << " (" << ret << ")");

                return deferRuntimeFailure(failure, ErrorCode::DecoderInitFailed,
                                            "video decoder send_packet failed",
                                            "video decoder send failure",
                                            FailureRecoveryPolicy::StopPlayback);

            }

            video_decoder_packet_serial_ = demux_packet.serial;

            counters.video_send_packet_ok.fetch_add(1);

            continue;

        }



        if (!packet_queue->isEof()) {

            maybe_log_decode_issue("packet pop timed out without EOF");

            return false;

        }

        if (video_decoder_draining_) {

            return false;

        }



        ret = avcodec_send_packet(video_codec_ctx_.get(), nullptr);

        if (ret == AVERROR(EAGAIN)) {

            counters.decode_video_send_eagain.fetch_add(1);

            continue;

        }

        if (ret == AVERROR_EOF) {

            video_decoder_draining_ = true;

            return false;

        }

        if (ret < 0) {

            LOG_WARNING("avcodec_send_packet(nullptr) failed for video decoder backend "

                        << decoder::DecoderFactory::backendName(video_decoder_backend_)

                        << ": " << avErrorToString(ret) << " (" << ret << ")");

            return false;

        }

        video_decoder_draining_ = true;

        counters.video_decoder_drain_signals.fetch_add(1);

    }

}



}  // namespace vp::core
