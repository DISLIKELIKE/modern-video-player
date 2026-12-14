// PlayerCore：输入事件、章节、AB 循环与逐帧。
#include "player_core_internal.h"

namespace vp::core {

/// 在暂停态按估算帧间隔执行单帧步进，并尝试命中目标时间附近的视频帧。
bool PlayerCore::stepFrame(int direction) {
    if (!opened_.load() || !demuxer_ || !video_renderer_ || state_.load() != PlaybackState::Paused) {
        return false;
    }
    if (direction == 0) {
        return false;
    }

    const double step_seconds = std::max(1.0 / 240.0, estimateFrameStepSeconds());
    const double current = position_.load();
    const double duration = demuxer_->getMediaInfo().duration;
    double target = current + (direction < 0 ? -step_seconds : step_seconds);
    if (duration > 0.0) {
        target = std::max(0.0, std::min(duration, target));
    } else {
        target = std::max(0.0, target);
    }

    LOG_INFO("Frame step " << (direction < 0 ? "backward" : "forward")
             << ": current=" << current << "s target=" << target << "s step=" << step_seconds << "s");

    seek(target);
    return renderPausedFrameAtOrAfter(target);
}

/// 按最近渲染帧时长、解码器帧率和媒体帧率估算单帧时长。
double PlayerCore::estimateFrameStepSeconds() const {
    const double cached_duration = last_video_frame_duration_.load();
    if (cached_duration > 0.0) {
        return cached_duration;
    }
    const double framerate_step = video_decoder_.frameDurationFromFramerate();
    if (framerate_step > 0.0) {
        return framerate_step;
    }
    if (demuxer_) {
        const double fps = demuxer_->getMediaInfo().fps;
        if (fps > 0.0) {
            return 1.0 / fps;
        }
    }
    return 1.0 / 30.0;
}

/// 在暂停态消费或主动解码一帧，并渲染到不早于目标时间的位置。
bool PlayerCore::renderPausedFrameAtOrAfter(double target_seconds) {
    if (!opened_.load() || !video_renderer_) {
        return false;
    }

    constexpr int kMaxAttempts = 120;
    constexpr double kToleranceSeconds = 0.001;
    // Prefer queued frames before forcing another decode while paused.
    for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
        VideoFrame frame;
        bool have_frame = video_queue_.pop(frame, std::chrono::milliseconds(0));
        if (!have_frame || !frame.valid) {
            have_frame = decodeVideoFrame(frame);
        }
        if (!have_frame || !frame.valid) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }
        if (!isAcceptedTimelineSerial(frame.serial)) {
            counters_.stale_paused_render_frames_dropped.fetch_add(1);
            continue;
        }
        // Skip stale frames until we reach or pass the requested position.
        if (frame.pts + kToleranceSeconds < target_seconds) {
            continue;
        }

        const double frame_pts = frame.pts;
        if (frame.duration > 0.0) {
            last_video_frame_duration_.store(frame.duration);
        }
        position_.store(frame_pts);
        clock_.setTime(frame_pts);
        clock_.setAudioClock(frame_pts);
        clock_.setVideoClock(frame_pts);
        renderFrame(std::move(frame));
        position_.store(frame_pts);
        clock_.setTime(frame_pts);
        clock_.setAudioClock(frame_pts);
        clock_.setVideoClock(frame_pts);
        last_position_emit_ms_.store(0);
        emitPositionChanged(frame_pts);
        return true;
    }

    return false;
}

bool PlayerCore::seekToNextChapter() {
    if (chapter_points_.empty()) {
        return false;
    }

    constexpr double kEpsilonSeconds = 0.2;
    const double current = position_.load();
    const auto next_it = std::upper_bound(chapter_points_.begin(), chapter_points_.end(), current + kEpsilonSeconds);
    if (next_it == chapter_points_.end()) {
        return false;
    }

    const double target = *next_it;
    LOG_INFO("Chapter next: " << current << "s -> " << target << "s");
    seek(target);
    return true;
}

bool PlayerCore::seekToPreviousChapter() {
    if (chapter_points_.empty()) {
        return false;
    }

    constexpr double kEpsilonSeconds = 0.2;
    const double current = position_.load();
    const auto first_not_before = std::lower_bound(chapter_points_.begin(), chapter_points_.end(), current - kEpsilonSeconds);
    if (first_not_before == chapter_points_.begin()) {
        if (current > kEpsilonSeconds) {
            LOG_INFO("Chapter previous: " << current << "s -> 0s");
            seek(0.0);
            return true;
        }
        return false;
    }

    const auto previous_it = std::prev(first_not_before);
    const double target = *previous_it;
    LOG_INFO("Chapter previous: " << current << "s -> " << target << "s");
    seek(target);
    return true;
}

size_t PlayerCore::chapterCount() const {
    return chapter_points_.size();
}

bool PlayerCore::setABRepeatStart() {
    if (!opened_.load()) {
        return false;
    }

    double start = position_.load();
    const double duration = demuxer_ ? demuxer_->getMediaInfo().duration : 0.0;
    if (duration > 0.0) {
        start = std::max(0.0, std::min(duration, start));
    } else {
        start = std::max(0.0, start);
    }

    ab_repeat_start_.store(start);
    ab_repeat_end_.store(-1.0);
    ab_repeat_enabled_.store(false);
    ab_repeat_last_loop_ms_.store(0);
    LOG_INFO("A-B repeat start set: A=" << start << "s");
    return true;
}

bool PlayerCore::setABRepeatEnd() {
    if (!opened_.load()) {
        return false;
    }

    constexpr double kMinSegmentSeconds = 0.2;
    const double start = ab_repeat_start_.load();
    if (start < 0.0) {
        LOG_WARNING("A-B repeat end ignored: A point is not set");
        return false;
    }

    double end = position_.load();
    const double duration = demuxer_ ? demuxer_->getMediaInfo().duration : 0.0;
    if (duration > 0.0) {
        end = std::max(0.0, std::min(duration, end));
    } else {
        end = std::max(0.0, end);
    }

    if (end <= start + kMinSegmentSeconds) {
        LOG_WARNING("A-B repeat end ignored: B(" << end << "s) must be greater than A(" << start << "s)");
        return false;
    }

    ab_repeat_end_.store(end);
    ab_repeat_enabled_.store(true);
    ab_repeat_last_loop_ms_.store(0);
    LOG_INFO("A-B repeat enabled: [" << start << "s, " << end << "s]");
    return true;
}

void PlayerCore::clearABRepeat() {
    const bool had_repeat = ab_repeat_enabled_.load() ||
                            ab_repeat_start_.load() >= 0.0 ||
                            ab_repeat_end_.load() >= 0.0;
    ab_repeat_enabled_.store(false);
    ab_repeat_start_.store(-1.0);
    ab_repeat_end_.store(-1.0);
    ab_repeat_last_loop_ms_.store(0);
    if (had_repeat) {
        LOG_INFO("A-B repeat cleared");
    }
}

bool PlayerCore::isABRepeatEnabled() const {
    return ab_repeat_enabled_.load();
}

double PlayerCore::abRepeatStart() const {
    return ab_repeat_start_.load();
}

double PlayerCore::abRepeatEnd() const {
    return ab_repeat_end_.load();
}

bool PlayerCore::stepFrameBackward() {
    return stepFrame(-1);
}

bool PlayerCore::stepFrameForward() {
    return stepFrame(1);
}

/// 驱动显示层事件泵，按先后顺序取出输入命令并翻译为 seek、音量和播放控制。
void PlayerCore::pumpEvents() {
    serviceDeferredStop();
    if (playback_input_source_) {
        if (event_thread_id_ != std::thread::id{} &&
            event_thread_id_ != std::this_thread::get_id()) {
            if (!event_thread_violation_logged_.exchange(true)) {
                LOG_WARNING("PlayerCore::pumpEvents ignored from non-event thread: expected="
                            << event_thread_id_ << " actual=" << std::this_thread::get_id());
            }
            handleABRepeatLoop();
            return;
        }
        playback_input_source_->handleEvents();

        input::PlaybackCommand command;
        while (playback_input_source_->pollCommand(command)) {
            applyPlaybackCommand(command);
        }

        if (playback_input_source_->shouldQuit()) {
            quit_requested_.store(true);
            stop();
        }
    }

    handleABRepeatLoop();
}

/// 执行一条输入命令；增量为 0 的命令视为无操作。
void PlayerCore::applyPlaybackCommand(const input::PlaybackCommand& command) {
    using input::PlaybackCommandType;
    LOG_DEBUG("[播放核心][输入命令] 执行；命令=" << input::playbackCommandName(command.type)
              << "；值=" << command.value);
    switch (command.type) {
    case PlaybackCommandType::TogglePause:
        if (state_.load() == PlaybackState::Playing) {
            pause();
        } else if (state_.load() == PlaybackState::Paused) {
            play();
        }
        break;
    case PlaybackCommandType::SeekToRatio:
    case PlaybackCommandType::SeekBy:
        applySeekCommand(command);
        break;
    case PlaybackCommandType::SetVolume: setVolume(static_cast<float>(command.value)); break;
    case PlaybackCommandType::ChangeSpeed:
        if (command.value != 0.0) setPlaybackSpeed(getPlaybackSpeed() + command.value);
        break;
    case PlaybackCommandType::ResetSpeed: setPlaybackSpeed(1.0); break;
    case PlaybackCommandType::ChangeSubtitleDelay:
        if (command.value != 0.0) setSubtitleDelay(getSubtitleDelay() + command.value);
        break;
    case PlaybackCommandType::ChangeAudioDelay:
        if (command.value != 0.0) setAudioDelay(getAudioDelay() + command.value);
        break;
    case PlaybackCommandType::ToggleSubtitle: toggleSubtitleEnabled(); break;
    case PlaybackCommandType::SetABRepeatStart: setABRepeatStart(); break;
    case PlaybackCommandType::SetABRepeatEnd: setABRepeatEnd(); break;
    case PlaybackCommandType::ClearABRepeat: clearABRepeat(); break;
    case PlaybackCommandType::TakeScreenshot:
        if (!requestScreenshot()) LOG_WARNING("Screenshot request failed");
        break;
    case PlaybackCommandType::StepFrameBackward:
        if (!stepFrameBackward()) LOG_WARNING("Frame step backward request failed");
        break;
    case PlaybackCommandType::StepFrameForward:
        if (!stepFrameForward()) LOG_WARNING("Frame step forward request failed");
        break;
    case PlaybackCommandType::PreviousSubtitleTrack:
        if (!cycleEmbeddedSubtitleTrack(-1)) LOG_WARNING("Previous embedded subtitle track request failed");
        break;
    case PlaybackCommandType::NextSubtitleTrack:
        if (!cycleEmbeddedSubtitleTrack(1)) LOG_WARNING("Next embedded subtitle track request failed");
        break;
    case PlaybackCommandType::PreviousChapter: seekToPreviousChapter(); break;
    case PlaybackCommandType::NextChapter: seekToNextChapter(); break;
    // The playlist owner decides whether to switch (and stop); the last item keeps playing.
    case PlaybackCommandType::PreviousItem: previous_item_requested_.store(true); break;
    case PlaybackCommandType::NextItem: next_item_requested_.store(true); break;
    case PlaybackCommandType::OpenFile:
        if (!command.path.empty()) {
            std::lock_guard<std::mutex> lock(open_file_request_mutex_);
            open_file_path_ = command.path;
            open_file_requested_ = true;
        }
        break;
    }
}

/// 绝对位置按比例换算为秒；相对位移在当前位置上叠加。时长未知时跳过。
void PlayerCore::applySeekCommand(const input::PlaybackCommand& command) {
    const double duration = demuxer_ ? demuxer_->getMediaInfo().duration : 0.0;
    if (duration <= 0.0) {
        LOG_DEBUG("[播放核心][输入命令] seek 跳过；命令=" << input::playbackCommandName(command.type)
                  << "；原因=媒体时长未知");
        return;
    }
    if (command.type == input::PlaybackCommandType::SeekToRatio) {
        seek(duration * std::max(0.0, std::min(1.0, command.value)));
    } else if (command.value != 0.0) {
        seek(std::max(0.0, std::min(duration, position_.load() + command.value)));
    }
}

/// 从章节元数据重建有序跳转时间点，供上一章/下一章逻辑复用。
void PlayerCore::rebuildChapterPoints() {
    chapter_points_.clear();
    if (!demuxer_) {
        return;
    }

    const MediaInfo& info = demuxer_->getMediaInfo();
    chapter_points_.reserve(info.chapters.size());
    for (const auto& chapter : info.chapters) {
        if (chapter.start >= 0.0) {
            chapter_points_.push_back(chapter.start);
        }
    }

    std::sort(chapter_points_.begin(), chapter_points_.end());
    chapter_points_.erase(std::unique(chapter_points_.begin(), chapter_points_.end(), [](double lhs, double rhs) {
        return std::abs(lhs - rhs) < 0.001;
    }), chapter_points_.end());

    if (!chapter_points_.empty()) {
        LOG_INFO("Detected chapters: " << chapter_points_.size());
    }
}

/// 在播放位置触达 B 点附近时回跳到 A 点，形成闭环播放。
void PlayerCore::handleABRepeatLoop() {
    if (state_.load() != PlaybackState::Playing || !ab_repeat_enabled_.load()) {
        return;
    }

    const double start = ab_repeat_start_.load();
    const double end = ab_repeat_end_.load();
    if (start < 0.0 || end <= start) {
        return;
    }

    constexpr double kLoopTriggerEpsilon = 0.03;
    constexpr int64_t kLoopMinIntervalMs = 120;
    const double current = position_.load();
    if (current + kLoopTriggerEpsilon < end) {
        return;
    }

    const int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    const int64_t last_ms = ab_repeat_last_loop_ms_.load();
    if (last_ms != 0 && (now_ms - last_ms) < kLoopMinIntervalMs) {
        return;
    }
    ab_repeat_last_loop_ms_.store(now_ms);

    LOG_INFO("A-B repeat loop: " << current << "s -> " << start << "s");
    seek(start);
}

bool PlayerCore::consumeQuitRequest() {
    return quit_requested_.exchange(false);
}

bool PlayerCore::consumeNextItemRequest() {
    return next_item_requested_.exchange(false);
}

bool PlayerCore::consumePreviousItemRequest() {
    return previous_item_requested_.exchange(false);
}
bool PlayerCore::consumeOpenFileRequest(std::string& path) {
    std::lock_guard<std::mutex> lock(open_file_request_mutex_);
    if (!open_file_requested_) {
        return false;
    }
    path = open_file_path_;
    open_file_path_.clear();
    open_file_requested_ = false;
    return !path.empty();
}

}  // namespace vp::core
