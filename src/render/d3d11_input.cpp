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
    toggle_pause_requested_ = false;
    seek_requested_ = false;
    seek_ratio_ = 0.0;
    seek_delta_requested_ = false;
    seek_delta_seconds_ = 0.0;
    volume_change_requested_ = false;
    requested_volume_ = 1.0f;
    speed_change_requested_ = false;
    speed_delta_ = 0.0;
    speed_reset_requested_ = false;
    subtitle_toggle_requested_ = false;
    ab_repeat_start_requested_ = false;
    ab_repeat_end_requested_ = false;
    ab_repeat_clear_requested_ = false;
    screenshot_requested_ = false;
    step_frame_backward_requested_ = false;
    step_frame_forward_requested_ = false;
    subtitle_delay_change_requested_ = false;
    subtitle_delay_delta_seconds_ = 0.0;
    audio_delay_change_requested_ = false;
    audio_delay_delta_seconds_ = 0.0;
    next_chapter_requested_ = false;
    previous_chapter_requested_ = false;
    next_item_requested_ = false;
    previous_item_requested_ = false;
    open_file_requested_ = false;
    open_file_path_.clear();
    last_nonzero_volume_ = 1.0f;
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
        case SDL_KEYDOWN: {
            const SDL_Keycode key_code = event.key.keysym.sym;
            if (key_code == SDLK_ESCAPE) {
                if (fullscreen_.load()) {
                    toggleFullscreen();
                } else {
                    should_quit_.store(true);
                }
                break;
            }
            if (key_code == SDLK_RETURN || key_code == SDLK_KP_ENTER) {
                toggleFullscreen();
                break;
            }
            if (key_code == SDLK_f || event.key.keysym.scancode == SDL_SCANCODE_F) {
                toggleFullscreen();
                break;
            }
            std::optional<input::PlayerAction> action = hotkey_manager_.actionForKey(key_code);
            if (!action && key_code == SDLK_EQUALS) action = input::PlayerAction::VolumeUp;
            if (!action && key_code == SDLK_MINUS) action = input::PlayerAction::VolumeDown;
            if (!action) break;
            std::lock_guard<std::mutex> request_lock(request_mutex_);
            switch (*action) {
            case input::PlayerAction::PlayPause: toggle_pause_requested_ = true; break;
            case input::PlayerAction::SeekBackward:
            case input::PlayerAction::SeekForward: seek_delta_seconds_ += ((*action == input::PlayerAction::SeekForward) ? 1.0 : -1.0) * (((event.key.keysym.mod & KMOD_CTRL) != 0) ? kSeekStepSecondsCtrl : kSeekStepSeconds); seek_delta_requested_ = true; break;
            case input::PlayerAction::VolumeUp:
            case input::PlayerAction::VolumeDown: requested_volume_ = clampVolume(overlay_volume_.load() + ((*action == input::PlayerAction::VolumeUp) ? kVolumeStep : -kVolumeStep)); volume_change_requested_ = true; overlay_volume_.store(requested_volume_); needs_redraw = true; break;
            case input::PlayerAction::ToggleMute: requested_volume_ = overlay_volume_.load() > 0.0001f ? 0.0f : std::max(0.5f, last_nonzero_volume_); volume_change_requested_ = true; overlay_volume_.store(requested_volume_); needs_redraw = true; break;
            case input::PlayerAction::SpeedDown:
            case input::PlayerAction::SpeedUp: speed_delta_ += (*action == input::PlayerAction::SpeedUp) ? kSpeedStep : -kSpeedStep; speed_change_requested_ = true; break;
            case input::PlayerAction::SpeedReset: speed_reset_requested_ = true; break;
            case input::PlayerAction::ToggleSubtitle: subtitle_toggle_requested_ = true; break;
            case input::PlayerAction::SetABRepeatStart: ab_repeat_start_requested_ = true; break;
            case input::PlayerAction::SetABRepeatEnd: ab_repeat_end_requested_ = true; break;
            case input::PlayerAction::ClearABRepeat: ab_repeat_clear_requested_ = true; break;
            case input::PlayerAction::TakeScreenshot: screenshot_requested_ = true; break;
            case input::PlayerAction::StepFrameBackward: step_frame_backward_requested_ = true; break;
            case input::PlayerAction::StepFrameForward: step_frame_forward_requested_ = true; break;
            case input::PlayerAction::SubtitleDelayDown:
            case input::PlayerAction::SubtitleDelayUp: if ((event.key.keysym.mod & KMOD_CTRL) != 0) { audio_delay_delta_seconds_ += (*action == input::PlayerAction::SubtitleDelayUp) ? 0.1 : -0.1; audio_delay_change_requested_ = true; } else { subtitle_delay_delta_seconds_ += (*action == input::PlayerAction::SubtitleDelayUp) ? 0.1 : -0.1; subtitle_delay_change_requested_ = true; } break;
            case input::PlayerAction::PreviousChapter: previous_chapter_requested_ = true; break;
            case input::PlayerAction::NextChapter: next_chapter_requested_ = true; break;
            case input::PlayerAction::PreviousItem: previous_item_requested_ = true; break;
            case input::PlayerAction::NextItem: next_item_requested_ = true; break;
            case input::PlayerAction::ToggleFullscreen: toggleFullscreen(); break;
            case input::PlayerAction::Quit: should_quit_.store(true); break;
            case input::PlayerAction::SeekTo10Percent: case input::PlayerAction::SeekTo20Percent: case input::PlayerAction::SeekTo30Percent: case input::PlayerAction::SeekTo40Percent: case input::PlayerAction::SeekTo50Percent: case input::PlayerAction::SeekTo60Percent: case input::PlayerAction::SeekTo70Percent: case input::PlayerAction::SeekTo80Percent: case input::PlayerAction::SeekTo90Percent: {
                const int ordinal = static_cast<int>(*action) - static_cast<int>(input::PlayerAction::SeekTo10Percent) + 1;
                seek_ratio_ = ordinal / 10.0; seek_requested_ = true; seek_preview_active_ = false; break; }
            }
            break;
        }
        case SDL_SYSWMEVENT:
#if defined(_WIN32)
            if (event.syswm.msg && event.syswm.msg->subsystem == SDL_SYSWM_WINDOWS) {
                constexpr unsigned int kWmKeyDown = 0x0100;
                constexpr unsigned int kWmSysKeyDown = 0x0104;
                const unsigned int message = event.syswm.msg->msg.win.msg;
                const uintptr_t key = static_cast<uintptr_t>(event.syswm.msg->msg.win.wParam);
                if ((message == kWmKeyDown || message == kWmSysKeyDown) &&
                    key == static_cast<uintptr_t>('F')) {
                    toggleFullscreen();
                }
            }
#endif
            break;
        case SDL_WINDOWEVENT:
            if (event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
                SDL_StopTextInput();
            }
            if (event.window.event == SDL_WINDOWEVENT_MINIMIZED || event.window.event == SDL_WINDOWEVENT_HIDDEN) {
                minimized_.store(true);
            } else if (event.window.event == SDL_WINDOWEVENT_MOVED ||
                       event.window.event == SDL_WINDOWEVENT_DISPLAY_CHANGED ||
                       event.window.event == SDL_WINDOWEVENT_RESTORED ||
                       event.window.event == SDL_WINDOWEVENT_SHOWN ||
                       event.window.event == SDL_WINDOWEVENT_MAXIMIZED ||
                       event.window.event == SDL_WINDOWEVENT_RESIZED ||
                       event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                minimized_.store(false);
                updateWindowSizeFromSdl(window_, width_, height_);
                std::lock_guard<std::mutex> render_lock(render_mutex_);
                markHdrOutputDirty();
                resizeSwapChainLocked(width_.load(), height_.load(), current_swapchain_format_);
                needs_redraw = true;
            }
            break;
        case SDL_DISPLAYEVENT:
            {
                std::lock_guard<std::mutex> render_lock(render_mutex_);
                markHdrOutputDirty();
                needs_redraw = true;
            }
            break;
        case SDL_DROPFILE:
            {
                std::lock_guard<std::mutex> request_lock(request_mutex_);
                open_file_path_ = event.drop.file ? event.drop.file : "";
                open_file_requested_ = !open_file_path_.empty();
                if (event.drop.file) {
                    SDL_free(event.drop.file);
                }
            }
            break;
        case SDL_MOUSEBUTTONDOWN:
            if (event.button.button == SDL_BUTTON_LEFT) {
                const ControlLayout layout = computeControlLayout(width_.load(), height_.load());
                if (pointInRect(event.button.x, event.button.y, layout.progress_track)) {
                    dragging_seek_ = true; seek_preview_active_ = true; seek_preview_ratio_ = clampRatio(static_cast<double>(event.button.x - layout.progress_track.x) / static_cast<double>(layout.progress_track.w)); needs_redraw = true;
                } else if (pointInRect(event.button.x, event.button.y, layout.volume_track)) {
                    dragging_volume_ = true; requested_volume_ = static_cast<float>(clampRatio(static_cast<double>(event.button.x - layout.volume_track.x) / static_cast<double>(layout.volume_track.w))); volume_change_requested_ = true; overlay_volume_.store(requested_volume_); needs_redraw = true;
                }
            }
            break;
        case SDL_MOUSEMOTION:
            if (dragging_seek_) { const ControlLayout layout = computeControlLayout(width_.load(), height_.load()); seek_preview_ratio_ = clampRatio(static_cast<double>(event.motion.x - layout.progress_track.x) / static_cast<double>(layout.progress_track.w)); needs_redraw = true; }
            if (dragging_volume_) { const ControlLayout layout = computeControlLayout(width_.load(), height_.load()); requested_volume_ = static_cast<float>(clampRatio(static_cast<double>(event.motion.x - layout.volume_track.x) / static_cast<double>(layout.volume_track.w))); volume_change_requested_ = true; overlay_volume_.store(requested_volume_); needs_redraw = true; }
            break;
        case SDL_MOUSEBUTTONUP:
            if (event.button.button == SDL_BUTTON_LEFT) {
                if (dragging_seek_) { seek_ratio_ = seek_preview_ratio_; seek_requested_ = true; seek_preview_active_ = false; dragging_seek_ = false; needs_redraw = true; }
                if (dragging_volume_) { dragging_volume_ = false; needs_redraw = true; }
            }
            break;
        default:
            break;
        }
    }
    if (needs_redraw) {
        redrawIfPaused();
    }
}

#define VP_CONSUME_FLAG(flag) std::lock_guard<std::mutex> request_lock(request_mutex_); if (!(flag)) return false; (flag) = false; return true;

bool D3D11VideoRenderer::Impl::consumeTogglePauseRequest() { VP_CONSUME_FLAG(toggle_pause_requested_); }
bool D3D11VideoRenderer::Impl::consumeSeekRequest(double& normalized_position) { std::lock_guard<std::mutex> request_lock(request_mutex_); if (!seek_requested_) return false; normalized_position = seek_ratio_; seek_requested_ = false; return true; }
bool D3D11VideoRenderer::Impl::consumeSeekDeltaRequest(double& delta_seconds) { std::lock_guard<std::mutex> request_lock(request_mutex_); if (!seek_delta_requested_) return false; delta_seconds = seek_delta_seconds_; seek_delta_seconds_ = 0.0; seek_delta_requested_ = false; return true; }
bool D3D11VideoRenderer::Impl::consumeVolumeChangeRequest(float& volume) { std::lock_guard<std::mutex> request_lock(request_mutex_); if (!volume_change_requested_) return false; volume = requested_volume_; volume_change_requested_ = false; if (volume > 0.0001f) last_nonzero_volume_ = volume; return true; }
bool D3D11VideoRenderer::Impl::consumeSpeedChangeRequest(double& speed_delta) { std::lock_guard<std::mutex> request_lock(request_mutex_); if (!speed_change_requested_) return false; speed_delta = speed_delta_; speed_delta_ = 0.0; speed_change_requested_ = false; return true; }
bool D3D11VideoRenderer::Impl::consumeResetSpeedRequest() { VP_CONSUME_FLAG(speed_reset_requested_); }
bool D3D11VideoRenderer::Impl::consumeToggleSubtitleRequest() { VP_CONSUME_FLAG(subtitle_toggle_requested_); }
bool D3D11VideoRenderer::Impl::consumeSetABRepeatStartRequest() { VP_CONSUME_FLAG(ab_repeat_start_requested_); }
bool D3D11VideoRenderer::Impl::consumeSetABRepeatEndRequest() { VP_CONSUME_FLAG(ab_repeat_end_requested_); }
bool D3D11VideoRenderer::Impl::consumeClearABRepeatRequest() { VP_CONSUME_FLAG(ab_repeat_clear_requested_); }
bool D3D11VideoRenderer::Impl::consumeScreenshotRequest() { VP_CONSUME_FLAG(screenshot_requested_); }
bool D3D11VideoRenderer::Impl::consumeStepFrameBackwardRequest() { VP_CONSUME_FLAG(step_frame_backward_requested_); }
bool D3D11VideoRenderer::Impl::consumeStepFrameForwardRequest() { VP_CONSUME_FLAG(step_frame_forward_requested_); }
bool D3D11VideoRenderer::Impl::consumePreviousSubtitleTrackRequest() { return false; }
bool D3D11VideoRenderer::Impl::consumeNextSubtitleTrackRequest() { return false; }
bool D3D11VideoRenderer::Impl::consumeSubtitleDelayChangeRequest(double& delta_seconds) { std::lock_guard<std::mutex> request_lock(request_mutex_); if (!subtitle_delay_change_requested_) return false; delta_seconds = subtitle_delay_delta_seconds_; subtitle_delay_delta_seconds_ = 0.0; subtitle_delay_change_requested_ = false; return true; }
bool D3D11VideoRenderer::Impl::consumeAudioDelayChangeRequest(double& delta_seconds) { std::lock_guard<std::mutex> request_lock(request_mutex_); if (!audio_delay_change_requested_) return false; delta_seconds = audio_delay_delta_seconds_; audio_delay_delta_seconds_ = 0.0; audio_delay_change_requested_ = false; return true; }
bool D3D11VideoRenderer::Impl::consumeNextChapterRequest() { VP_CONSUME_FLAG(next_chapter_requested_); }
bool D3D11VideoRenderer::Impl::consumePreviousChapterRequest() { VP_CONSUME_FLAG(previous_chapter_requested_); }
bool D3D11VideoRenderer::Impl::consumeNextItemRequest() { VP_CONSUME_FLAG(next_item_requested_); }
bool D3D11VideoRenderer::Impl::consumePreviousItemRequest() { VP_CONSUME_FLAG(previous_item_requested_); }
bool D3D11VideoRenderer::Impl::consumeOpenFileRequest(std::string& path) {
    std::lock_guard<std::mutex> request_lock(request_mutex_);
    if (!open_file_requested_) return false;
    path = open_file_path_;
    open_file_path_.clear();
    open_file_requested_ = false;
    return !path.empty();
}
#undef VP_CONSUME_FLAG

void D3D11VideoRenderer::Impl::setOverlayState(double position, double duration, float volume, bool paused) { overlay_position_.store(std::max(0.0, position)); overlay_duration_.store(std::max(0.0, duration)); overlay_volume_.store(clampVolume(volume)); overlay_paused_.store(paused); if (paused) redrawIfPaused(); }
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
void D3D11VideoRenderer::Impl::setHotkeyManager(const input::HotkeyManager& hotkey_manager) { std::lock_guard<std::mutex> request_lock(request_mutex_); hotkey_manager_ = hotkey_manager; }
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
