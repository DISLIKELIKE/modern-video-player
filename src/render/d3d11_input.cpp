// D3D11VideoRenderer: SDL event handling, control requests, overlay state and diagnostics.
#include "d3d11_video_renderer_impl.h"

namespace vp::render {

void D3D11VideoRenderer::Impl::redrawIfPaused() {
    if (!overlay_paused_.load()) {
        return;
    }
    std::lock_guard<std::mutex> render_lock(render_mutex_);
    renderLocked();
}

void D3D11VideoRenderer::Impl::resetRequests() {
    should_quit_.store(false);
    fullscreen_.store(false);
    last_fullscreen_toggle_ms_.store(0);
    minimized_.store(false);
    commands_.clear();
    key_mapper_.resetVolumeMemory();
    std::lock_guard<std::mutex> request_lock(request_mutex_);
    drag_volume_ = 1.0f;
    dragging_seek_ = false;
    dragging_volume_ = false;
    seek_preview_active_ = false;
    seek_preview_ratio_ = 0.0;
}

void D3D11VideoRenderer::Impl::toggleFullscreen() {
    if (!window_) {
        return;
    }
    const int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now().time_since_epoch())
                               .count();
    const int64_t previous_ms = last_fullscreen_toggle_ms_.load();
    if (now_ms - previous_ms < 250) {
        return;
    }
    last_fullscreen_toggle_ms_.store(now_ms);
    const bool next = !fullscreen_.load();
    if (SDL_SetWindowFullscreen(window_, next ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0) != 0) {
        LOG_WARNING("SDL_SetWindowFullscreen failed: " << SDL_GetError());
        return;
    }
    fullscreen_.store(next);
    updateWindowSizeFromSdl(window_, width_, height_);
    std::lock_guard<std::mutex> render_lock(render_mutex_);
    markHdrOutputDirty();
    resizeSwapChainLocked(width_.load(), height_.load(), current_swapchain_format_);
    renderLocked();
}

void D3D11VideoRenderer::Impl::renderFrame(const core::VideoFrame& frame) {
    if (!frame.valid || !frame.frame) {
        return;
    }
    std::lock_guard<std::mutex> render_lock(render_mutex_);
    if (!current_frame_) {
        current_frame_ = av_frame_alloc();
        if (!current_frame_) {
            return;
        }
    }
    av_frame_unref(current_frame_);
    if (av_frame_ref(current_frame_, frame.frame) < 0) {
        return;
    }
    frame_available_ = true;
}

void D3D11VideoRenderer::Impl::present() {
    std::lock_guard<std::mutex> render_lock(render_mutex_);
    renderLocked();
}

void D3D11VideoRenderer::Impl::clear() {
    std::lock_guard<std::mutex> render_lock(render_mutex_);
    frame_available_ = false;
    if (current_frame_) {
        av_frame_unref(current_frame_);
    }
    renderLocked();
}

void D3D11VideoRenderer::Impl::handleEvents() {
    if (!window_) {
        return;
    }
    if (event_thread_id_ != std::thread::id{} && event_thread_id_ != std::this_thread::get_id()) {
        if (!event_thread_guard_reported_.exchange(true)) {
            LOG_WARNING("D3D11 renderer handleEvents called from non-event thread; ignoring event pump");
        }
        return;
    }
    bool needs_redraw = false;
    SDL_Event event{};
    while (SDL_PollEvent(&event)) {
        switch (event.type) {
        case SDL_QUIT:
            should_quit_.store(true);
            break;
        case SDL_KEYDOWN:
            needs_redraw = handleKeyDown(event.key) || needs_redraw;
            break;
        case SDL_SYSWMEVENT:
            if (input::isWin32FullscreenKey(event)) {
                toggleFullscreen();
            }
            break;
        case SDL_WINDOWEVENT:
            needs_redraw = handleWindowEvent(event.window) || needs_redraw;
            break;
        case SDL_DISPLAYEVENT:
            {
                std::lock_guard<std::mutex> render_lock(render_mutex_);
                markHdrOutputDirty();
                needs_redraw = true;
            }
            break;
        case SDL_DROPFILE:
            input::pushDroppedFile(commands_, event.drop.file);
            break;
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEMOTION:
        case SDL_MOUSEBUTTONUP:
            needs_redraw = handleMouseEvent(event) || needs_redraw;
            break;
        default:
            break;
        }
    }
    if (needs_redraw) {
        redrawIfPaused();
    }
}

/// 窗口尺寸、显示器或可见性变化时重建交换链；返回是否需要重绘。
bool D3D11VideoRenderer::Impl::handleWindowEvent(const SDL_WindowEvent& window_event) {
    const Uint8 type = window_event.event;
    if (type == SDL_WINDOWEVENT_FOCUS_GAINED) {
        SDL_StopTextInput();
    }
    if (type == SDL_WINDOWEVENT_MINIMIZED || type == SDL_WINDOWEVENT_HIDDEN) {
        minimized_.store(true);
        return false;
    }
    if (type != SDL_WINDOWEVENT_MOVED && type != SDL_WINDOWEVENT_DISPLAY_CHANGED &&
        type != SDL_WINDOWEVENT_RESTORED && type != SDL_WINDOWEVENT_SHOWN &&
        type != SDL_WINDOWEVENT_MAXIMIZED && type != SDL_WINDOWEVENT_RESIZED &&
        type != SDL_WINDOWEVENT_SIZE_CHANGED) {
        return false;
    }
    minimized_.store(false);
    updateWindowSizeFromSdl(window_, width_, height_);
    std::lock_guard<std::mutex> render_lock(render_mutex_);
    markHdrOutputDirty();
    resizeSwapChainLocked(width_.load(), height_.load(), current_swapchain_format_);
    return true;
}

/// 控制条鼠标拖动：进度条只预览、松开才提交 seek；音量条拖动即时生效。返回是否需要重绘。
bool D3D11VideoRenderer::Impl::handleMouseEvent(const SDL_Event& event) {
    if (event.type == SDL_MOUSEMOTION) {
        if (!dragging_seek_ && !dragging_volume_) {
            return false;
        }
        const ControlLayout layout = computeControlLayout(width_.load(), height_.load());
        if (dragging_seek_) {
            updateSeekPreviewFromMouse(event.motion.x, layout);
        }
        if (dragging_volume_) {
            updateVolumeFromMouse(event.motion.x, layout);
        }
        return true;
    }
    if (event.button.button != SDL_BUTTON_LEFT) {
        return false;
    }
    if (event.type == SDL_MOUSEBUTTONDOWN) {
        const ControlLayout layout = computeControlLayout(width_.load(), height_.load());
        if (pointInRect(event.button.x, event.button.y, layout.progress_track)) {
            dragging_seek_ = true;
            updateSeekPreviewFromMouse(event.button.x, layout);
            return true;
        }
        if (pointInRect(event.button.x, event.button.y, layout.volume_track)) {
            dragging_volume_ = true;
            updateVolumeFromMouse(event.button.x, layout);
            return true;
        }
        return false;
    }
    bool needs_redraw = false;
    if (dragging_seek_) {
        commitSeekPreview();
        needs_redraw = true;
    }
    if (dragging_volume_) {
        dragging_volume_ = false;
        needs_redraw = true;
    }
    return needs_redraw;
}

void D3D11VideoRenderer::Impl::updateSeekPreviewFromMouse(int mouse_x, const ControlLayout& layout) {
    const double ratio = clampRatio(static_cast<double>(mouse_x - layout.progress_track.x) /
                                    static_cast<double>(std::max(1, layout.progress_track.w)));
    std::lock_guard<std::mutex> request_lock(request_mutex_);
    seek_preview_active_ = true;
    seek_preview_ratio_ = ratio;
}

void D3D11VideoRenderer::Impl::updateVolumeFromMouse(int mouse_x, const ControlLayout& layout) {
    const float volume = static_cast<float>(clampRatio(static_cast<double>(mouse_x - layout.volume_track.x) /
                                                       static_cast<double>(std::max(1, layout.volume_track.w))));
    {
        std::lock_guard<std::mutex> request_lock(request_mutex_);
        drag_volume_ = volume;
    }
    overlay_volume_.store(volume);
    input::PlaybackCommand command;
    command.type = input::PlaybackCommandType::SetVolume;
    command.value = volume;
    commands_.push(command);
}

void D3D11VideoRenderer::Impl::commitSeekPreview() {
    input::PlaybackCommand command;
    command.type = input::PlaybackCommandType::SeekToRatio;
    {
        std::lock_guard<std::mutex> request_lock(request_mutex_);
        command.value = seek_preview_ratio_;
        seek_preview_active_ = false;
    }
    dragging_seek_ = false;
    commands_.push(command);
}

/// 按键交给共享映射器翻译；窗口动作在本地执行，播放动作写入命令队列。返回是否需要重绘。
bool D3D11VideoRenderer::Impl::handleKeyDown(const SDL_KeyboardEvent& key_event) {
    input::KeyPress key;
    key.key_code = static_cast<int>(key_event.keysym.sym);
    key.scancode = static_cast<int>(key_event.keysym.scancode);
    key.ctrl = (key_event.keysym.mod & KMOD_CTRL) != 0;
    const input::KeyPressResult result = key_mapper_.handleKeyPress(key, fullscreen_.load(), overlay_volume_.load());
    if (result.window_effect == input::KeyWindowEffect::ToggleFullscreen) {
        toggleFullscreen();
    } else if (result.window_effect == input::KeyWindowEffect::Quit) {
        should_quit_.store(true);
    }
    if (!result.command) {
        return false;
    }
    bool needs_redraw = false;
    if (result.command->type == input::PlaybackCommandType::SetVolume) {
        overlay_volume_.store(static_cast<float>(result.command->value));
        needs_redraw = true;
    } else if (result.command->type == input::PlaybackCommandType::SeekToRatio) {
        std::lock_guard<std::mutex> request_lock(request_mutex_);
        seek_preview_active_ = false;
    }
    commands_.push(*result.command);
    return needs_redraw;
}

bool D3D11VideoRenderer::Impl::pollCommand(input::PlaybackCommand& command) { return commands_.tryPop(command); }

void D3D11VideoRenderer::Impl::setOverlayState(double position, double duration, float volume, bool paused) {
    overlay_position_.store(std::max(0.0, position));
    overlay_duration_.store(std::max(0.0, duration));
    overlay_volume_.store(clampVolume(volume));
    key_mapper_.noteVolume(clampVolume(volume));
    overlay_paused_.store(paused);
    if (paused) redrawIfPaused();
}
void D3D11VideoRenderer::Impl::setSubtitleClock(double subtitle_time_seconds) {
    const double previous = subtitle_clock_seconds_.exchange(std::max(0.0, subtitle_time_seconds));
    if (overlay_paused_.load() &&
        subtitle_has_animated_content_.load() &&
        std::abs(previous - subtitle_time_seconds) > 0.0005) {
        redrawIfPaused();
    }
}
void D3D11VideoRenderer::Impl::setSubtitleText(const std::string& text) {
    if (text.empty()) {
        setSubtitleItems({});
        return;
    }

    subtitle::SubtitleItem item{};
    item.text = text;
    item.raw_text = text;
    item.style = makePlainSubtitleStyle();
    const size_t visible_length = countUtf16CodeUnits(text);
    if (visible_length > 0) {
        item.runs.push_back(subtitle::SubtitleTextRun{0, visible_length, item.style});
    }
    setSubtitleItems({item});
}
void D3D11VideoRenderer::Impl::setSubtitleItems(const std::vector<subtitle::SubtitleItem>& items) {
    {
        std::lock_guard<std::mutex> subtitle_lock(subtitle_mutex_);
        subtitle_items_ = items;
    }
    subtitle_has_animated_content_.store(subtitleItemsHaveAnimatedRuns(items));
    if (overlay_paused_.load()) {
        redrawIfPaused();
    }
}
void D3D11VideoRenderer::Impl::setHotkeyManager(const input::HotkeyManager& hotkey_manager) { key_mapper_.setHotkeyManager(hotkey_manager); }
RendererDiagnostics D3D11VideoRenderer::Impl::getDiagnostics() const {
    std::lock_guard<std::mutex> render_lock(render_mutex_);
    RendererDiagnostics diagnostics;
    diagnostics.d3d11.hdr_present_requested = hdr_present_requested_;
    diagnostics.d3d11.hdr_present_active = hdr_present_active_;
    diagnostics.d3d11.hdr_content_detected = hdr_content_detected_;
    diagnostics.d3d11.hdr_present_mode = d3d11HdrPresentModeName(hdr_present_mode_);
    diagnostics.d3d11.hdr_present_decision = hdr_present_decision_;
    diagnostics.d3d11.hdr_swapchain_format = dxgiFormatName(current_swapchain_format_);
    diagnostics.d3d11.hdr_output_color_space = dxgiColorSpaceName(current_output_color_space_);
    diagnostics.d3d11.hdr_output_display_index = output_binding_.sdl_display_index;
    diagnostics.d3d11.hdr_output_display_name = output_binding_.sdl_display_name;
    diagnostics.d3d11.hdr_output_device_name = output_binding_.output_device_name;
    diagnostics.d3d11.hdr_output_advanced_color_active = hdr_output_advanced_color_active_;
    diagnostics.d3d11.hdr_output_hdr_active = hdr_output_hdr_active_;
    diagnostics.d3d11.hdr_metadata_available = hdr_metadata_available_;
    diagnostics.d3d11.hdr_metadata_applied = hdr_metadata_applied_;
    diagnostics.d3d11.hdr_metadata_source = hdr_metadata_source_;
    diagnostics.d3d11.hdr_state_reload_count = hdr_state_reload_count_.load();
    diagnostics.d3d11.present_count = present_count_.load();
    diagnostics.d3d11.present_failures = present_failures_.load();
    diagnostics.d3d11.present_time_us_total = present_time_us_total_.load();
    diagnostics.d3d11.present_time_us_max = present_time_us_max_.load();
    diagnostics.d3d11.hdr_error = hdr_error_.empty() ? output_binding_.binding_error : hdr_error_;
    return diagnostics;
}
void D3D11VideoRenderer::Impl::resetDiagnostics() {
    std::lock_guard<std::mutex> render_lock(render_mutex_);
    resetHdrDiagnosticsLocked();
}
bool D3D11VideoRenderer::Impl::supportsNativeFrameFormat(AVPixelFormat format) const { return format == AV_PIX_FMT_D3D11 && device3_ != nullptr && !native_direct_rendering_disabled_.load(); }
NativeDeviceView D3D11VideoRenderer::Impl::nativeDeviceView() const {
    if (!device_) {
        return {};
    }
    return {NativeDeviceKind::D3D11, device_.Get()};
}
bool D3D11VideoRenderer::Impl::deviceLost(std::string* detail) const {
    if (!device_lost_.load()) {
        return false;
    }
    if (detail) {
        std::lock_guard<std::mutex> render_lock(render_mutex_);
        *detail = device_lost_detail_;
    }
    return true;
}

D3D11VideoRenderer::D3D11VideoRenderer() : impl_(std::make_unique<Impl>()) {}
D3D11VideoRenderer::~D3D11VideoRenderer() = default;

}  // namespace vp::render
