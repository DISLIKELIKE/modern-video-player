#include "render/sdl_video_renderer.h"

namespace vp::render {

SdlVideoRenderer::SdlVideoRenderer() = default;

SdlVideoRenderer::~SdlVideoRenderer() {
    close();
}

bool SdlVideoRenderer::init(const VideoRendererConfig& config) {
    close();
    display_ = std::make_unique<Display>();
    if (!display_->init(config.width, config.height, config.title)) {
        display_.reset();
        return false;
    }
    display_->resetFrameCopyStats();
    return true;
}

void SdlVideoRenderer::close() {
    if (display_) {
        display_->close();
        display_.reset();
    }
}

void SdlVideoRenderer::renderFrame(const core::VideoFrame& frame) {
    if (!display_ || !frame.valid || !frame.frame) {
        return;
    }
    display_->renderFrame(reinterpret_cast<const uint8_t*>(frame.frame), frame.frame->width, frame.frame->height);
}

void SdlVideoRenderer::present() {
    if (display_) {
        display_->present();
    }
}

void SdlVideoRenderer::clear() {
    if (display_) {
        display_->clear();
    }
}

void SdlVideoRenderer::handleEvents() {
    if (display_) {
        display_->handleEvents();
    }
}

bool SdlVideoRenderer::shouldQuit() const {
    return display_ ? display_->shouldQuit() : false;
}

bool SdlVideoRenderer::pollCommand(input::PlaybackCommand& command) {
    return display_ ? display_->pollCommand(command) : false;
}

void SdlVideoRenderer::setOverlayState(double position, double duration, float volume, bool paused) {
    if (display_) {
        display_->setOverlayState(position, duration, volume, paused);
    }
}

void SdlVideoRenderer::setSubtitleText(const std::string& text) {
    if (display_) {
        display_->setSubtitleText(text);
    }
}

void SdlVideoRenderer::setHotkeyManager(const input::HotkeyManager& hotkey_manager) {
    if (display_) {
        display_->setHotkeyManager(hotkey_manager);
    }
}

RendererDiagnostics SdlVideoRenderer::getDiagnostics() const {
    if (!display_) {
        return {};
    }

    const Display::FrameCopyStats stats = display_->getFrameCopyStats();
    RendererDiagnostics diagnostics;
    diagnostics.display_copy.frames = stats.frames;
    diagnostics.display_copy.bytes = stats.bytes;
    diagnostics.display_copy.time_us_total = stats.time_us_total;
    diagnostics.display_copy.time_us_max = stats.time_us_max;
    return diagnostics;
}

void SdlVideoRenderer::resetDiagnostics() {
    if (display_) {
        display_->resetFrameCopyStats();
    }
}

bool SdlVideoRenderer::supportsDirectFrameFormat(AVPixelFormat format) const {
    return format == AV_PIX_FMT_YUV420P || format == AV_PIX_FMT_NV12;
}

const char* SdlVideoRenderer::rendererBackendName() const {
    return "SoftwareSDL";
}

}  // namespace vp::render
