// PlayerCore：截图与最近渲染帧缓存。
#include "player_core_internal.h"

namespace vp::core {

bool PlayerCore::requestScreenshot() {
    if (!opened_.load() || !video_renderer_) {
        return false;
    }

    if (state_.load() != PlaybackState::Playing) {
        if (!captureScreenshotFromCachedFrame()) {
            LOG_WARNING("Screenshot request failed: no cached frame available");
            return false;
        }
        return true;
    }

    screenshot_requested_.store(true);
    return true;
}

bool PlayerCore::consumeLastScreenshotPath(std::string& path) {
    std::lock_guard<std::mutex> lock(screenshot_mutex_);
    if (!screenshot_path_pending_ || last_screenshot_path_.empty()) {
        return false;
    }
    path = last_screenshot_path_;
    screenshot_path_pending_ = false;
    return true;
}

bool PlayerCore::captureScreenshot(const VideoFrame& frame) {
    if (!frame.valid || !frame.frame) {
        return false;
    }

    return captureScreenshotFrame(frame.frame);
}

/// 缓存最近一次成功渲染的帧，供暂停态截图和逐帧浏览复用。
void PlayerCore::updateLastRenderedFrame(const VideoFrame& frame) {
    if (!frame.valid || !frame.frame) {
        return;
    }

    std::lock_guard<std::mutex> lock(rendered_frame_mutex_);
    if (!last_rendered_frame_) {
        last_rendered_frame_ = av_frame_alloc();
        if (!last_rendered_frame_) {
            LOG_WARNING("Failed to allocate cached frame for screenshot support");
            return;
        }
    }

    av_frame_unref(last_rendered_frame_);
    if (av_frame_ref(last_rendered_frame_, frame.frame) < 0) {
        LOG_WARNING("Failed to cache last rendered frame for screenshot support");
        av_frame_unref(last_rendered_frame_);
    }
}

void PlayerCore::clearLastRenderedFrame() {
    std::lock_guard<std::mutex> lock(rendered_frame_mutex_);
    if (last_rendered_frame_) {
        av_frame_free(&last_rendered_frame_);
    }
}

/// 从缓存帧复制出一个快照，并复用统一的截图落盘逻辑。
bool PlayerCore::captureScreenshotFromCachedFrame() {
    AVFrame* cached_frame = nullptr;
    {
        std::lock_guard<std::mutex> lock(rendered_frame_mutex_);
        if (!last_rendered_frame_) {
            return false;
        }

        cached_frame = av_frame_alloc();
        if (!cached_frame) {
            LOG_WARNING("Failed to allocate cached screenshot frame clone");
            return false;
        }
        if (av_frame_ref(cached_frame, last_rendered_frame_) < 0) {
            av_frame_free(&cached_frame);
            LOG_WARNING("Failed to clone cached frame for screenshot");
            return false;
        }
    }

    const bool ok = captureScreenshotFrame(cached_frame);
    av_frame_free(&cached_frame);
    return ok;
}

bool PlayerCore::captureScreenshotFrame(const AVFrame* src) {
    if (!src) {
        return false;
    }

    if (src->width <= 0 || src->height <= 0) {
        return false;
    }

    const AVFrame* screenshot_source = src;
    AVFrame* transferred_frame = nullptr;
    const AVPixelFormat src_format = static_cast<AVPixelFormat>(src->format);
    if (isHardwarePixelFormat(src_format)) {
        transferred_frame = av_frame_alloc();
        if (!transferred_frame) {
            LOG_WARNING("Failed to allocate software frame for screenshot transfer");
            return false;
        }
        if (av_hwframe_transfer_data(transferred_frame, src, 0) < 0 ||
            av_frame_copy_props(transferred_frame, src) < 0) {
            av_frame_free(&transferred_frame);
            LOG_WARNING("Failed to transfer hardware frame for screenshot");
            return false;
        }
        screenshot_source = transferred_frame;
    }

    const int screenshot_width = screenshot_source->width;
    const int screenshot_height = screenshot_source->height;
    if (screenshot_width <= 0 || screenshot_height <= 0 ||
        screenshot_width > std::numeric_limits<int>::max() / 3 ||
        static_cast<size_t>(screenshot_width) >
            std::numeric_limits<size_t>::max() / 3U / static_cast<size_t>(screenshot_height)) {
        av_frame_free(&transferred_frame);
        LOG_WARNING("[截图][尺寸校验] 截图失败；宽=" << screenshot_width << "；高=" << screenshot_height);
        return false;
    }
    LOG_DEBUG("[截图][转换开始] 宽=" << screenshot_width << "；高=" << screenshot_height
              << "；输入格式=" << static_cast<int>(src_format));
    SwsContext* screenshot_sws = sws_getContext(
        screenshot_source->width,
        screenshot_source->height,
        static_cast<AVPixelFormat>(screenshot_source->format),
        screenshot_source->width,
        screenshot_source->height,
        AV_PIX_FMT_RGB24,
        SWS_BILINEAR,
        nullptr,
        nullptr,
        nullptr);
    if (!screenshot_sws) {
        if (transferred_frame) {
            av_frame_free(&transferred_frame);
        }
        LOG_WARNING("Failed to initialize screenshot scaler");
        return false;
    }

    std::vector<uint8_t> rgb(static_cast<size_t>(screenshot_width) * static_cast<size_t>(screenshot_height) * 3U);
    uint8_t* dst_data[4]{rgb.data(), nullptr, nullptr, nullptr};
    int dst_linesize[4]{screenshot_source->width * 3, 0, 0, 0};
    const int converted_rows = sws_scale(
        screenshot_sws,
        screenshot_source->data,
        screenshot_source->linesize,
        0,
        screenshot_source->height,
        dst_data,
        dst_linesize);
    sws_freeContext(screenshot_sws);
    if (transferred_frame) {
        av_frame_free(&transferred_frame);
    }
    if (converted_rows != screenshot_height) {
        LOG_WARNING("[截图][转换完成] 转换不完整；实际行数=" << converted_rows << "；预期行数=" << screenshot_height);
        return false;
    }

    const std::filesystem::path screenshot_dir("screenshots");
    std::error_code ec;
    std::filesystem::create_directories(screenshot_dir, ec);
    if (ec) {
        LOG_WARNING("Failed to create screenshot directory: " << screenshot_dir.string());
        return false;
    }

    const auto now = std::chrono::system_clock::now();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
    const std::time_t now_tt = std::chrono::system_clock::to_time_t(now);
    std::tm local_tm{};
#if defined(_WIN32)
    localtime_s(&local_tm, &now_tt);
#else
    local_tm = *std::localtime(&now_tt);
#endif

    std::ostringstream filename;
    filename << "screenshot_"
             << std::put_time(&local_tm, "%Y%m%d_%H%M%S")
             << '_' << std::setw(3) << std::setfill('0') << ms.count()
             << ".ppm";
    const std::filesystem::path screenshot_path = screenshot_dir / filename.str();

    std::ofstream output(screenshot_path, std::ios::binary);
    if (!output) {
        LOG_WARNING("Failed to open screenshot file for writing: " << screenshot_path.string());
        return false;
    }

    LOG_DEBUG("[截图][写入开始] 路径=" << screenshot_path.string() << "；像素字节=" << rgb.size());
    output << "P6\n" << screenshot_width << ' ' << screenshot_height << "\n255\n";
    output.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
    output.close();
    if (!output.good()) {
        LOG_WARNING("[截图][写入完成] 结果=失败；路径=" << screenshot_path.string());
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(screenshot_mutex_);
        last_screenshot_path_ = screenshot_path.string();
        screenshot_path_pending_ = true;
    }
    LOG_INFO("[截图][写入完成] 结果=成功；路径=" << screenshot_path.string()
             << "；宽=" << screenshot_width << "；高=" << screenshot_height << "；像素字节=" << rgb.size());
    return true;
}

}  // namespace vp::core
