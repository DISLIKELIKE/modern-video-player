#pragma once

#include <cstddef>
#include <deque>
#include <mutex>
#include <string>

namespace vp::input {

enum class PlaybackCommandType {
    TogglePause,
    SeekToRatio,
    SeekBy,
    SetVolume,
    ChangeSpeed,
    ResetSpeed,
    ToggleSubtitle,
    SetABRepeatStart,
    SetABRepeatEnd,
    ClearABRepeat,
    TakeScreenshot,
    StepFrameBackward,
    StepFrameForward,
    PreviousSubtitleTrack,
    NextSubtitleTrack,
    ChangeSubtitleDelay,
    ChangeAudioDelay,
    PreviousChapter,
    NextChapter,
    PreviousItem,
    NextItem,
    OpenFile
};

// value: SeekToRatio 0..1, SetVolume 0..1, SeekBy/ChangeSpeed/Change*Delay are deltas; path is OpenFile only.
struct PlaybackCommand {
    PlaybackCommandType type{PlaybackCommandType::TogglePause};
    double value{0.0};
    std::string path;
};

const char* playbackCommandName(PlaybackCommandType type);

// Thread-safe FIFO. Adjacent delta commands of the same type are summed;
// adjacent absolute commands (SeekToRatio, SetVolume, OpenFile) keep only the latest.
class PlaybackCommandQueue {
public:
    static constexpr size_t kMaxPendingCommands = 256;

    bool push(PlaybackCommand command);
    bool tryPop(PlaybackCommand& command);
    void clear();
    size_t size() const;

private:
    mutable std::mutex mutex_;
    std::deque<PlaybackCommand> commands_;
};

}  // namespace vp::input
