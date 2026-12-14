#include "input/playback_command.h"

#include <utility>

#include "logger.h"

namespace vp::input {

namespace {

bool isDeltaCommand(PlaybackCommandType type) {
    return type == PlaybackCommandType::SeekBy || type == PlaybackCommandType::ChangeSpeed ||
           type == PlaybackCommandType::ChangeSubtitleDelay || type == PlaybackCommandType::ChangeAudioDelay;
}

bool isAbsoluteCommand(PlaybackCommandType type) {
    return type == PlaybackCommandType::SeekToRatio || type == PlaybackCommandType::SetVolume ||
           type == PlaybackCommandType::OpenFile;
}

}  // namespace

const char* playbackCommandName(PlaybackCommandType type) {
    switch (type) {
    case PlaybackCommandType::TogglePause: return "TogglePause";
    case PlaybackCommandType::SeekToRatio: return "SeekToRatio";
    case PlaybackCommandType::SeekBy: return "SeekBy";
    case PlaybackCommandType::SetVolume: return "SetVolume";
    case PlaybackCommandType::ChangeSpeed: return "ChangeSpeed";
    case PlaybackCommandType::ResetSpeed: return "ResetSpeed";
    case PlaybackCommandType::ToggleSubtitle: return "ToggleSubtitle";
    case PlaybackCommandType::SetABRepeatStart: return "SetABRepeatStart";
    case PlaybackCommandType::SetABRepeatEnd: return "SetABRepeatEnd";
    case PlaybackCommandType::ClearABRepeat: return "ClearABRepeat";
    case PlaybackCommandType::TakeScreenshot: return "TakeScreenshot";
    case PlaybackCommandType::StepFrameBackward: return "StepFrameBackward";
    case PlaybackCommandType::StepFrameForward: return "StepFrameForward";
    case PlaybackCommandType::PreviousSubtitleTrack: return "PreviousSubtitleTrack";
    case PlaybackCommandType::NextSubtitleTrack: return "NextSubtitleTrack";
    case PlaybackCommandType::ChangeSubtitleDelay: return "ChangeSubtitleDelay";
    case PlaybackCommandType::ChangeAudioDelay: return "ChangeAudioDelay";
    case PlaybackCommandType::PreviousChapter: return "PreviousChapter";
    case PlaybackCommandType::NextChapter: return "NextChapter";
    case PlaybackCommandType::PreviousItem: return "PreviousItem";
    case PlaybackCommandType::NextItem: return "NextItem";
    case PlaybackCommandType::OpenFile: return "OpenFile";
    }
    return "Unknown";
}

/// 追加一条输入命令；与队尾同类的增量命令累加、绝对值命令覆盖，队列满时丢弃并告警。
bool PlaybackCommandQueue::push(PlaybackCommand command) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!commands_.empty() && commands_.back().type == command.type) {
        PlaybackCommand& last = commands_.back();
        if (isDeltaCommand(command.type)) {
            last.value += command.value;
            return true;
        }
        if (isAbsoluteCommand(command.type)) {
            last = std::move(command);
            return true;
        }
    }
    if (commands_.size() >= kMaxPendingCommands) {
        LOG_WARNING("[输入命令][入队] 命令队列已满；命令=" << playbackCommandName(command.type)
                    << "；队列长度=" << commands_.size() << "；结果=丢弃；原因=消费端未及时处理");
        return false;
    }
    commands_.push_back(std::move(command));
    return true;
}

bool PlaybackCommandQueue::tryPop(PlaybackCommand& command) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (commands_.empty()) {
        return false;
    }
    command = std::move(commands_.front());
    commands_.pop_front();
    return true;
}

void PlaybackCommandQueue::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    commands_.clear();
}

size_t PlaybackCommandQueue::size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return commands_.size();
}

}  // namespace vp::input
