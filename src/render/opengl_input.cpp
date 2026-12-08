// OpenGLVideoRenderer: SDL event handling and playback control requests.
#include "opengl_video_renderer_impl.h"

namespace vp::render {

void OpenGLVideoRenderer::Impl::pumpEvents() {
    SDL_Event event{};
    while (SDL_PollEvent(&event)) {
        switch (event.type) {
        case SDL_QUIT: should_quit_.store(true); break;
        case SDL_KEYDOWN:
            handleKeyDown(static_cast<int>(event.key.keysym.sym),
                          event.key.keysym.scancode,
                          static_cast<unsigned short>(event.key.keysym.mod),
                          event.key.repeat != 0);
            break;
        case SDL_SYSWMEVENT:
#if defined(_WIN32)
            if (event.syswm.msg && event.syswm.msg->subsystem == SDL_SYSWM_WINDOWS) {
                constexpr unsigned int kWmKeyDown = 0x0100;
                constexpr unsigned int kWmSysKeyDown = 0x0104;
                const unsigned int message = event.syswm.msg->msg.win.msg;
                const uintptr_t key = static_cast<uintptr_t>(event.syswm.msg->msg.win.wParam);
                if ((message == kWmKeyDown || message == kWmSysKeyDown) &&
                    key == static_cast<uintptr_t>('F')) {
                    requestFullscreenToggle();
                }
            }
#endif
            break;
        case SDL_WINDOWEVENT:
            if (event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) SDL_StopTextInput();
            if (event.window.event == SDL_WINDOWEVENT_MINIMIZED || event.window.event == SDL_WINDOWEVENT_HIDDEN) minimized_.store(true);
            else if (event.window.event == SDL_WINDOWEVENT_RESTORED || event.window.event == SDL_WINDOWEVENT_SHOWN ||
                     event.window.event == SDL_WINDOWEVENT_MAXIMIZED || event.window.event == SDL_WINDOWEVENT_RESIZED ||
                     event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                minimized_.store(false);
                requestRedraw();
            }
            if (event.window.event == SDL_WINDOWEVENT_RESIZED || event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
                event.window.event == SDL_WINDOWEVENT_MAXIMIZED || event.window.event == SDL_WINDOWEVENT_RESTORED) {
                updateWindowSizeFromSdl(window_, width_, height_);
                markOutputColorBindingDirty();
                requestRedraw();
            }
            if (event.window.event == SDL_WINDOWEVENT_MOVED || event.window.event == SDL_WINDOWEVENT_SHOWN ||
                event.window.event == SDL_WINDOWEVENT_RESTORED || event.window.event == SDL_WINDOWEVENT_MAXIMIZED) {
                markOutputColorBindingDirty();
            }
#if defined(SDL_WINDOWEVENT_DISPLAY_CHANGED)
            if (event.window.event == SDL_WINDOWEVENT_DISPLAY_CHANGED) {
                markOutputColorBindingDirty();
                requestRedraw();
            }
#endif
            if (event.window.event == SDL_WINDOWEVENT_LEAVE || event.window.event == SDL_WINDOWEVENT_HIDDEN) {
                {
                    std::lock_guard<std::mutex> lock(request_mutex_);
                    hover_panel_ = false;
                    hover_previous_item_button_ = false;
                    hover_play_button_ = false;
                    hover_next_item_button_ = false;
                    hover_subtitle_previous_button_ = false;
                    hover_subtitle_next_button_ = false;
                    hover_progress_ = false;
                    hover_mute_button_ = false;
                    hover_volume_ = false;
                    hover_fullscreen_button_ = false;
                }
                requestRedraw();
            }
            break;
        case SDL_DROPFILE:
            {
                std::lock_guard<std::mutex> lock(request_mutex_);
                open_file_path_ = event.drop.file ? event.drop.file : "";
                open_file_requested_ = !open_file_path_.empty();
                if (event.drop.file) {
                    SDL_free(event.drop.file);
                }
            }
            break;
        case SDL_MOUSEBUTTONDOWN:
            handleMouseButtonDown(event.button.x, event.button.y, event.button.button);
            break;
        case SDL_MOUSEMOTION:
            handleMouseMotion(event.motion.x, event.motion.y);
            break;
        case SDL_MOUSEBUTTONUP:
            handleMouseButtonUp(event.button.button);
            break;
        default: break;
        }
    }
}

void OpenGLVideoRenderer::Impl::handleEvents() {
    if (!window_) {
        return;
    }
    if (event_thread_id_ != std::thread::id{} && event_thread_id_ != std::this_thread::get_id()) {
        if (!event_thread_guard_reported_.exchange(true)) {
            LOG_WARNING("OpenGL renderer handleEvents called from non-event thread; ignoring event pump");
        }
        return;
    }

    // SDL events are pumped on the main thread to avoid thread-affinity stalls
    // during mouse/window interaction on some platforms.
    pumpEvents();

    if (fullscreen_toggle_requested_.exchange(false)) {
        const bool next_fullscreen = !fullscreen_.load();
        if (SDL_SetWindowFullscreen(window_, next_fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0) == 0) {
            fullscreen_.store(next_fullscreen);
        } else {
            LOG_WARNING("OpenGL fullscreen toggle failed: " << SDL_GetError());
        }
        updateWindowSizeFromSdl(window_, width_, height_);
        minimized_.store(false);
        markOutputColorBindingDirty();
        requestRedraw();
    }
}

void OpenGLVideoRenderer::Impl::handleKeyDown(int key_code,
                                              SDL_Scancode scancode,
                                              unsigned short modifiers,
                                              bool is_repeat) {
    if (is_repeat) return;
    if (key_code == SDLK_ESCAPE) {
        if (fullscreen_.load()) requestFullscreenToggle();
        else should_quit_.store(true);
        return;
    }
    if (key_code == SDLK_RETURN || key_code == SDLK_KP_ENTER) {
        requestFullscreenToggle();
        return;
    }
    if (key_code == SDLK_f || scancode == SDL_SCANCODE_F) {
        requestFullscreenToggle();
        return;
    }
    std::optional<input::PlayerAction> action;
    {
        std::lock_guard<std::mutex> lock(request_mutex_);
        action = hotkey_manager_.actionForKey(key_code);
    }
    if (!action && key_code == SDLK_EQUALS) action = input::PlayerAction::VolumeUp;
    else if (!action && key_code == SDLK_MINUS) action = input::PlayerAction::VolumeDown;
    if (action) applyAction(*action, modifiers);
}

void OpenGLVideoRenderer::Impl::handleMouseButtonDown(int mouse_x, int mouse_y, uint8_t button) {
    if (button != SDL_BUTTON_LEFT) return;

    showOsdFor();
    bool request_fullscreen_toggle = false;
    {
        std::lock_guard<std::mutex> lock(request_mutex_);
        const ControlLayout layout = computeControlLayout(width_.load(), height_.load());
        hover_panel_ = pointInRect(mouse_x, mouse_y, layout.panel);
        hover_previous_item_button_ = pointInRect(mouse_x, mouse_y, layout.previous_item_button);
        hover_play_button_ = pointInRect(mouse_x, mouse_y, layout.play_button);
        hover_next_item_button_ = pointInRect(mouse_x, mouse_y, layout.next_item_button);
        hover_subtitle_previous_button_ = pointInRect(mouse_x, mouse_y, layout.subtitle_previous_button);
        hover_subtitle_next_button_ = pointInRect(mouse_x, mouse_y, layout.subtitle_next_button);
        hover_progress_ = pointInRect(mouse_x, mouse_y, layout.progress_hit_box);
        hover_mute_button_ = pointInRect(mouse_x, mouse_y, layout.mute_button);
        hover_volume_ = pointInRect(mouse_x, mouse_y, layout.volume_hit_box);
        hover_fullscreen_button_ = pointInRect(mouse_x, mouse_y, layout.fullscreen_button);
        if (hover_previous_item_button_) {
            requests_.previous_item_requested = true;
        } else if (hover_play_button_) {
            requests_.toggle_pause_requested = true;
        } else if (hover_next_item_button_) {
            requests_.next_item_requested = true;
        } else if (hover_subtitle_previous_button_) {
            requests_.previous_subtitle_track_requested = true;
        } else if (hover_subtitle_next_button_) {
            requests_.next_subtitle_track_requested = true;
        } else if (hover_mute_button_) {
            const float current = clampVolume(overlay_volume_.load());
            float next = current > 0.0001f ? 0.0f : std::max(0.5f, clampVolume(last_nonzero_volume_));
            if (current > 0.0001f) {
                last_nonzero_volume_ = current;
            }
            requests_.requested_volume = next;
            requests_.volume_change_requested = true;
            overlay_volume_.store(next);
        } else if (hover_fullscreen_button_) {
            request_fullscreen_toggle = true;
        } else if (overlay_duration_.load() > 0.001 && hover_progress_) {
            dragging_seek_ = true;
            seek_preview_active_ = true;
            seek_preview_ratio_ = clampRatio(static_cast<double>(mouse_x - layout.progress_track.x) /
                                             static_cast<double>(std::max(1, layout.progress_track.w)));
        } else if (hover_volume_) {
            dragging_volume_ = true;
            const float next_volume = static_cast<float>(clampRatio(static_cast<double>(mouse_x - layout.volume_track.x) /
                                                                    static_cast<double>(std::max(1, layout.volume_track.w))));
            requests_.requested_volume = next_volume;
            requests_.volume_change_requested = true;
            overlay_volume_.store(next_volume);
        }
    }
    if (request_fullscreen_toggle) {
        requestFullscreenToggle();
    }
    requestRedraw();
}

void OpenGLVideoRenderer::Impl::handleMouseMotion(int mouse_x, int mouse_y) {
    showOsdFor();
    {
        std::lock_guard<std::mutex> lock(request_mutex_);
        const ControlLayout layout = computeControlLayout(width_.load(), height_.load());
        hover_panel_ = pointInRect(mouse_x, mouse_y, layout.panel);
        hover_previous_item_button_ = pointInRect(mouse_x, mouse_y, layout.previous_item_button);
        hover_play_button_ = pointInRect(mouse_x, mouse_y, layout.play_button);
        hover_next_item_button_ = pointInRect(mouse_x, mouse_y, layout.next_item_button);
        hover_subtitle_previous_button_ = pointInRect(mouse_x, mouse_y, layout.subtitle_previous_button);
        hover_subtitle_next_button_ = pointInRect(mouse_x, mouse_y, layout.subtitle_next_button);
        hover_progress_ = pointInRect(mouse_x, mouse_y, layout.progress_hit_box);
        hover_mute_button_ = pointInRect(mouse_x, mouse_y, layout.mute_button);
        hover_volume_ = pointInRect(mouse_x, mouse_y, layout.volume_hit_box);
        hover_fullscreen_button_ = pointInRect(mouse_x, mouse_y, layout.fullscreen_button);
        if (dragging_seek_) {
            seek_preview_ratio_ = clampRatio(static_cast<double>(mouse_x - layout.progress_track.x) /
                                             static_cast<double>(std::max(1, layout.progress_track.w)));
        }
        if (dragging_volume_) {
            const float next_volume = static_cast<float>(clampRatio(static_cast<double>(mouse_x - layout.volume_track.x) /
                                                                    static_cast<double>(std::max(1, layout.volume_track.w))));
            requests_.requested_volume = next_volume;
            requests_.volume_change_requested = true;
            overlay_volume_.store(next_volume);
        }
    }
    requestRedraw();
}

void OpenGLVideoRenderer::Impl::handleMouseButtonUp(uint8_t button) {
    if (button != SDL_BUTTON_LEFT) return;

    showOsdFor();
    {
        std::lock_guard<std::mutex> lock(request_mutex_);
        if (dragging_seek_) {
            requests_.seek_ratio = seek_preview_ratio_;
            requests_.seek_requested = true;
            seek_preview_active_ = false;
            dragging_seek_ = false;
        }
        if (dragging_volume_) {
            dragging_volume_ = false;
        }
    }
    requestRedraw();
}

void OpenGLVideoRenderer::Impl::applyAction(input::PlayerAction action, unsigned short modifiers) {
    bool should_show_osd = false;
    {
        std::lock_guard<std::mutex> lock(request_mutex_);
        switch (action) {
        case input::PlayerAction::PlayPause: requests_.toggle_pause_requested = true; should_show_osd = true; break;
        case input::PlayerAction::SeekBackward:
        case input::PlayerAction::SeekForward: {
            const double delta = ((modifiers & KMOD_CTRL) != 0) ? kSeekStepSecondsCtrl : kSeekStepSeconds;
            requests_.seek_delta_seconds += action == input::PlayerAction::SeekForward ? delta : -delta;
            requests_.seek_delta_requested = true; should_show_osd = true; break; }
        case input::PlayerAction::VolumeUp:
        case input::PlayerAction::VolumeDown: {
            const float next = clampVolume(overlay_volume_.load() + (action == input::PlayerAction::VolumeUp ? 1.0f : -1.0f) * kVolumeStep);
            requests_.requested_volume = next; requests_.volume_change_requested = true; overlay_volume_.store(next);
            if (next > 0.0001f) last_nonzero_volume_ = next; should_show_osd = true; break; }
        case input::PlayerAction::ToggleMute: {
            const float current = clampVolume(overlay_volume_.load());
            float next = current > 0.0001f ? 0.0f : std::max(0.5f, clampVolume(last_nonzero_volume_));
            if (current > 0.0001f) last_nonzero_volume_ = current;
            requests_.requested_volume = next; requests_.volume_change_requested = true; overlay_volume_.store(next); should_show_osd = true; break; }
        case input::PlayerAction::SpeedDown:
        case input::PlayerAction::SpeedUp: requests_.speed_delta += action == input::PlayerAction::SpeedUp ? kSpeedStep : -kSpeedStep; requests_.speed_change_requested = true; should_show_osd = true; break;
        case input::PlayerAction::SpeedReset: requests_.speed_reset_requested = true; should_show_osd = true; break;
        case input::PlayerAction::SetABRepeatStart: requests_.ab_repeat_start_requested = true; should_show_osd = true; break;
        case input::PlayerAction::SetABRepeatEnd: requests_.ab_repeat_end_requested = true; should_show_osd = true; break;
        case input::PlayerAction::ClearABRepeat: requests_.ab_repeat_clear_requested = true; should_show_osd = true; break;
        case input::PlayerAction::TakeScreenshot: requests_.screenshot_requested = true; break;
        case input::PlayerAction::StepFrameBackward: requests_.step_frame_backward_requested = true; should_show_osd = true; break;
        case input::PlayerAction::StepFrameForward: requests_.step_frame_forward_requested = true; should_show_osd = true; break;
        case input::PlayerAction::SubtitleDelayDown:
        case input::PlayerAction::SubtitleDelayUp: {
            const double delta = action == input::PlayerAction::SubtitleDelayUp ? 0.1 : -0.1;
            if ((modifiers & KMOD_CTRL) != 0) { requests_.audio_delay_delta_seconds += delta; requests_.audio_delay_change_requested = true; }
            else { requests_.subtitle_delay_delta_seconds += delta; requests_.subtitle_delay_change_requested = true; }
            should_show_osd = true; break; }
        case input::PlayerAction::SeekTo10Percent: case input::PlayerAction::SeekTo20Percent: case input::PlayerAction::SeekTo30Percent:
        case input::PlayerAction::SeekTo40Percent: case input::PlayerAction::SeekTo50Percent: case input::PlayerAction::SeekTo60Percent:
        case input::PlayerAction::SeekTo70Percent: case input::PlayerAction::SeekTo80Percent: case input::PlayerAction::SeekTo90Percent:
            requests_.seek_ratio = (static_cast<int>(action) - static_cast<int>(input::PlayerAction::SeekTo10Percent) + 1) / 10.0;
            requests_.seek_requested = true; should_show_osd = true; break;
        case input::PlayerAction::PreviousChapter: requests_.previous_chapter_requested = true; should_show_osd = true; break;
        case input::PlayerAction::NextChapter: requests_.next_chapter_requested = true; should_show_osd = true; break;
        case input::PlayerAction::PreviousItem: requests_.previous_item_requested = true; should_show_osd = true; break;
        case input::PlayerAction::NextItem: requests_.next_item_requested = true; should_show_osd = true; break;
        case input::PlayerAction::ToggleSubtitle: requests_.subtitle_toggle_requested = true; should_show_osd = true; break;
        case input::PlayerAction::ToggleFullscreen: requestFullscreenToggle(); should_show_osd = true; break;
        case input::PlayerAction::Quit: should_quit_.store(true); break;
        }
    }
    if (should_show_osd) {
        showOsdFor();
        requestRedraw();
    }
}

void OpenGLVideoRenderer::Impl::requestFullscreenToggle() {
    const int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now().time_since_epoch())
                               .count();
    const int64_t previous_ms = last_fullscreen_toggle_request_ms_.load();
    if (now_ms - previous_ms < 250) {
        return;
    }
    last_fullscreen_toggle_request_ms_.store(now_ms);
    fullscreen_toggle_requested_.store(true);
    frame_cv_.notify_one();
}

bool OpenGLVideoRenderer::Impl::consumeFlagRequest(bool& flag) {
    std::lock_guard<std::mutex> lock(request_mutex_);
    if (!flag) return false;
    flag = false;
    return true;
}

bool OpenGLVideoRenderer::Impl::consumeDoubleRequest(bool& requested, double& value, double& out) {
    std::lock_guard<std::mutex> lock(request_mutex_);
    if (!requested) return false;
    out = value;
    value = 0.0;
    requested = false;
    return true;
}

bool OpenGLVideoRenderer::Impl::consumeFloatRequest(bool& requested, float& value, float& out) {
    std::lock_guard<std::mutex> lock(request_mutex_);
    if (!requested) return false;
    out = value;
    requested = false;
    return true;
}

bool OpenGLVideoRenderer::Impl::consumeTogglePauseRequest() { return consumeFlagRequest(requests_.toggle_pause_requested); }
bool OpenGLVideoRenderer::Impl::consumeSeekRequest(double& normalized_position) { return consumeDoubleRequest(requests_.seek_requested, requests_.seek_ratio, normalized_position); }
bool OpenGLVideoRenderer::Impl::consumeSeekDeltaRequest(double& delta_seconds) { return consumeDoubleRequest(requests_.seek_delta_requested, requests_.seek_delta_seconds, delta_seconds); }
bool OpenGLVideoRenderer::Impl::consumeVolumeChangeRequest(float& volume) { const bool ok = consumeFloatRequest(requests_.volume_change_requested, requests_.requested_volume, volume); if (ok && volume > 0.0001f) last_nonzero_volume_ = volume; return ok; }
bool OpenGLVideoRenderer::Impl::consumeSpeedChangeRequest(double& speed_delta) { return consumeDoubleRequest(requests_.speed_change_requested, requests_.speed_delta, speed_delta); }
bool OpenGLVideoRenderer::Impl::consumeResetSpeedRequest() { return consumeFlagRequest(requests_.speed_reset_requested); }
bool OpenGLVideoRenderer::Impl::consumeToggleSubtitleRequest() { return consumeFlagRequest(requests_.subtitle_toggle_requested); }
bool OpenGLVideoRenderer::Impl::consumeSetABRepeatStartRequest() { return consumeFlagRequest(requests_.ab_repeat_start_requested); }
bool OpenGLVideoRenderer::Impl::consumeSetABRepeatEndRequest() { return consumeFlagRequest(requests_.ab_repeat_end_requested); }
bool OpenGLVideoRenderer::Impl::consumeClearABRepeatRequest() { return consumeFlagRequest(requests_.ab_repeat_clear_requested); }
bool OpenGLVideoRenderer::Impl::consumeScreenshotRequest() { return consumeFlagRequest(requests_.screenshot_requested); }
bool OpenGLVideoRenderer::Impl::consumeStepFrameBackwardRequest() { return consumeFlagRequest(requests_.step_frame_backward_requested); }
bool OpenGLVideoRenderer::Impl::consumeStepFrameForwardRequest() { return consumeFlagRequest(requests_.step_frame_forward_requested); }
bool OpenGLVideoRenderer::Impl::consumePreviousSubtitleTrackRequest() { return consumeFlagRequest(requests_.previous_subtitle_track_requested); }
bool OpenGLVideoRenderer::Impl::consumeNextSubtitleTrackRequest() { return consumeFlagRequest(requests_.next_subtitle_track_requested); }
bool OpenGLVideoRenderer::Impl::consumeSubtitleDelayChangeRequest(double& delta_seconds) { return consumeDoubleRequest(requests_.subtitle_delay_change_requested, requests_.subtitle_delay_delta_seconds, delta_seconds); }
bool OpenGLVideoRenderer::Impl::consumeAudioDelayChangeRequest(double& delta_seconds) { return consumeDoubleRequest(requests_.audio_delay_change_requested, requests_.audio_delay_delta_seconds, delta_seconds); }
bool OpenGLVideoRenderer::Impl::consumeNextChapterRequest() { return consumeFlagRequest(requests_.next_chapter_requested); }
bool OpenGLVideoRenderer::Impl::consumePreviousChapterRequest() { return consumeFlagRequest(requests_.previous_chapter_requested); }
bool OpenGLVideoRenderer::Impl::consumeNextItemRequest() { return consumeFlagRequest(requests_.next_item_requested); }
bool OpenGLVideoRenderer::Impl::consumePreviousItemRequest() { return consumeFlagRequest(requests_.previous_item_requested); }
bool OpenGLVideoRenderer::Impl::consumeOpenFileRequest(std::string& path) {
    std::lock_guard<std::mutex> lock(request_mutex_);
    if (!open_file_requested_) return false;
    path = open_file_path_;
    open_file_path_.clear();
    open_file_requested_ = false;
    return !path.empty();
}
void OpenGLVideoRenderer::Impl::setOverlayState(double position, double duration, float volume, bool paused) {
    overlay_position_.store(std::max(0.0, position));
    overlay_duration_.store(std::max(0.0, duration));
    overlay_volume_.store(clampVolume(volume));
    overlay_paused_.store(paused);
    if (paused) requestRedraw();
}

void OpenGLVideoRenderer::Impl::setSubtitleClock(double subtitle_time_seconds) {
    const double previous = subtitle_clock_seconds_.exchange(std::max(0.0, subtitle_time_seconds));
    if (overlay_paused_.load() &&
        subtitle_has_animated_content_.load() &&
        std::abs(previous - subtitle_time_seconds) > 0.0005) {
        requestRedraw();
    }
}

void OpenGLVideoRenderer::Impl::setSubtitleText(const std::string& text) {
    if (text.empty()) { setSubtitleItems({}); return; }
    subtitle::SubtitleItem item{};
    item.text = text;
    item.raw_text = text;
    item.style.style_name = "plain";
    item.style.font_family = "Microsoft YaHei UI";
    item.style.font_size = 36.0;
    item.style.bold = true;
    item.style.primary_color = subtitle::SubtitleColor(255, 255, 255, 252);
    item.style.secondary_color = subtitle::SubtitleColor(255, 210, 64, 252);
    item.style.outline_color = subtitle::SubtitleColor(0, 0, 0, 255);
    item.style.background_color = subtitle::SubtitleColor(4, 4, 4, 148);
    item.style.alignment = 2;
    item.style.margin_l = 24;
    item.style.margin_r = 24;
    item.style.margin_v = 24;
    item.style.border_style = 3;
    item.style.outline = 2.0;
    item.style.shadow = 2.0;
    item.style.outline_x = 2.0;
    item.style.outline_y = 2.0;
    item.style.shadow_x = 2.0;
    item.style.shadow_y = 2.0;
    setSubtitleItems({item});
}

void OpenGLVideoRenderer::Impl::setSubtitleItems(const std::vector<subtitle::SubtitleItem>& items) {
    {
        std::lock_guard<std::mutex> lock(subtitle_mutex_);
        subtitle_items_ = items;
    }
    subtitle_has_animated_content_.store(subtitleItemsHaveAnimatedRuns(items));
    subtitle_generation_.fetch_add(1);
    requestRedrawIfPaused();
}

void OpenGLVideoRenderer::Impl::setSubtitleTrackState(int current_ordinal, int track_count) {
    const int safe_track_count = std::max(0, track_count);
    const int safe_current_ordinal = safe_track_count > 0 ? std::clamp(current_ordinal, 1, safe_track_count) : 0;
    const int previous_current_ordinal = subtitle_track_current_ordinal_.load();
    const int previous_track_count = subtitle_track_count_.load();
    subtitle_track_current_ordinal_.store(safe_current_ordinal);
    subtitle_track_count_.store(safe_track_count);
    if (safe_current_ordinal != previous_current_ordinal || safe_track_count != previous_track_count) {
        std::string feedback_text = "Subtitle Track: none";
        if (safe_current_ordinal > 0 && safe_track_count > 0) {
            feedback_text = "Subtitle Track " + std::to_string(safe_current_ordinal) + "/" +
                            std::to_string(safe_track_count);
            std::lock_guard<std::mutex> lock(subtitle_mutex_);
            if (safe_current_ordinal <= static_cast<int>(subtitle_track_labels_.size())) {
                const std::string& label = subtitle_track_labels_[static_cast<size_t>(safe_current_ordinal - 1)];
                if (!label.empty()) {
                    feedback_text += ": " + label;
                }
            }
            subtitle_track_feedback_text_ = feedback_text;
        } else {
            std::lock_guard<std::mutex> lock(subtitle_mutex_);
            subtitle_track_feedback_text_ = feedback_text;
        }
        subtitle_track_feedback_until_ms_.store(monotonicMsNow() + 1600);
        showOsdFor();
    }
    requestRedrawIfPaused();
}

void OpenGLVideoRenderer::Impl::setSubtitleTrackCatalog(const std::vector<std::string>& track_labels, int current_ordinal) {
    const int safe_track_count = static_cast<int>(track_labels.size());
    const int safe_current_ordinal =
        safe_track_count > 0 ? std::clamp(current_ordinal, 1, safe_track_count) : 0;
    {
        std::lock_guard<std::mutex> lock(subtitle_mutex_);
        subtitle_track_labels_ = track_labels;
    }
    subtitle_track_count_.store(safe_track_count);
    subtitle_track_current_ordinal_.store(safe_current_ordinal);
    requestRedrawIfPaused();
}

void OpenGLVideoRenderer::Impl::setHotkeyManager(const input::HotkeyManager& hotkey_manager) {
    std::lock_guard<std::mutex> lock(request_mutex_);
    hotkey_manager_ = hotkey_manager;
}

}  // namespace vp::render
