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
                          static_cast<unsigned short>(event.key.keysym.mod));
            break;
        case SDL_SYSWMEVENT:
            if (input::isWin32FullscreenKey(event)) {
                requestFullscreenToggle();
            }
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
            input::pushDroppedFile(commands_, event.drop.file);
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

/// 按键交给共享映射器翻译；窗口动作在本地执行，播放动作写入命令队列并刷新 OSD。
void OpenGLVideoRenderer::Impl::handleKeyDown(int key_code, SDL_Scancode scancode, unsigned short modifiers) {
    input::KeyPress key;
    key.key_code = key_code;
    key.scancode = static_cast<int>(scancode);
    key.ctrl = (modifiers & KMOD_CTRL) != 0;
    const input::KeyPressResult result = key_mapper_.handleKeyPress(key, fullscreen_.load(), overlay_volume_.load());
    if (result.window_effect == input::KeyWindowEffect::ToggleFullscreen) {
        requestFullscreenToggle();
    } else if (result.window_effect == input::KeyWindowEffect::Quit) {
        should_quit_.store(true);
    }
    if (result.command) {
        if (result.command->type == input::PlaybackCommandType::SetVolume) {
            overlay_volume_.store(static_cast<float>(result.command->value));
        }
        commands_.push(*result.command);
    }
    if (result.show_osd) {
        showOsdFor();
        requestRedraw();
    }
}

void OpenGLVideoRenderer::Impl::handleMouseButtonDown(int mouse_x, int mouse_y, uint8_t button) {
    if (button != SDL_BUTTON_LEFT) return;

    showOsdFor();
    bool request_fullscreen_toggle = false;
    std::optional<input::PlaybackCommand> command;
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
            command = makeCommand(input::PlaybackCommandType::PreviousItem);
        } else if (hover_play_button_) {
            command = makeCommand(input::PlaybackCommandType::TogglePause);
        } else if (hover_next_item_button_) {
            command = makeCommand(input::PlaybackCommandType::NextItem);
        } else if (hover_subtitle_previous_button_) {
            command = makeCommand(input::PlaybackCommandType::PreviousSubtitleTrack);
        } else if (hover_subtitle_next_button_) {
            command = makeCommand(input::PlaybackCommandType::NextSubtitleTrack);
        } else if (hover_mute_button_) {
            const float next = key_mapper_.muteToggleTarget(overlay_volume_.load());
            command = makeCommand(input::PlaybackCommandType::SetVolume, next);
            drag_volume_ = next;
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
            command = volumeCommandFromMouseLocked(mouse_x, layout);
        }
    }
    if (command) {
        commands_.push(*command);
    }
    if (request_fullscreen_toggle) {
        requestFullscreenToggle();
    }
    requestRedraw();
}

void OpenGLVideoRenderer::Impl::handleMouseMotion(int mouse_x, int mouse_y) {
    showOsdFor();
    std::optional<input::PlaybackCommand> command;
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
            command = volumeCommandFromMouseLocked(mouse_x, layout);
        }
    }
    if (command) {
        commands_.push(*command);
    }
    requestRedraw();
}

void OpenGLVideoRenderer::Impl::handleMouseButtonUp(uint8_t button) {
    if (button != SDL_BUTTON_LEFT) return;

    showOsdFor();
    std::optional<input::PlaybackCommand> command;
    {
        std::lock_guard<std::mutex> lock(request_mutex_);
        if (dragging_seek_) {
            command = makeCommand(input::PlaybackCommandType::SeekToRatio, seek_preview_ratio_);
            seek_preview_active_ = false;
            dragging_seek_ = false;
        }
        if (dragging_volume_) {
            dragging_volume_ = false;
        }
    }
    if (command) {
        commands_.push(*command);
    }
    requestRedraw();
}

input::PlaybackCommand OpenGLVideoRenderer::Impl::makeCommand(input::PlaybackCommandType type, double value) {
    input::PlaybackCommand command;
    command.type = type;
    command.value = value;
    return command;
}

input::PlaybackCommand OpenGLVideoRenderer::Impl::volumeCommandFromMouseLocked(int mouse_x, const ControlLayout& layout) {
    const float next_volume = static_cast<float>(clampRatio(static_cast<double>(mouse_x - layout.volume_track.x) /
                                                            static_cast<double>(std::max(1, layout.volume_track.w))));
    drag_volume_ = next_volume;
    overlay_volume_.store(next_volume);
    return makeCommand(input::PlaybackCommandType::SetVolume, next_volume);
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

bool OpenGLVideoRenderer::Impl::pollCommand(input::PlaybackCommand& command) { return commands_.tryPop(command); }

void OpenGLVideoRenderer::Impl::setOverlayState(double position, double duration, float volume, bool paused) {
    overlay_position_.store(std::max(0.0, position));
    overlay_duration_.store(std::max(0.0, duration));
    overlay_volume_.store(clampVolume(volume));
    key_mapper_.noteVolume(clampVolume(volume));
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
    key_mapper_.setHotkeyManager(hotkey_manager);
}

}  // namespace vp::render
