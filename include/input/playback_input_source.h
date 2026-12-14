#pragma once

#include "input/hotkey_manager.h"
#include "input/playback_command.h"

namespace vp::input {

class IPlaybackInputSource {
public:
    virtual ~IPlaybackInputSource() = default;

    virtual void handleEvents() = 0;
    virtual bool shouldQuit() const = 0;

    // Pops the oldest pending command; returns false when the queue is empty.
    virtual bool pollCommand(PlaybackCommand& command) = 0;

    virtual void setHotkeyManager(const HotkeyManager& hotkey_manager) = 0;
};

}  // namespace vp::input
