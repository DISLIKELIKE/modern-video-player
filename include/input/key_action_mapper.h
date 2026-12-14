#pragma once

#include <mutex>
#include <optional>

#include "input/hotkey_manager.h"
#include "input/playback_command.h"

union SDL_Event;

namespace vp::input {

enum class KeyWindowEffect {
    None,
    ToggleFullscreen,
    Quit
};

struct KeyPress {
    int key_code{0};
    int scancode{0};
    bool ctrl{false};
};

struct KeyPressResult {
    KeyWindowEffect window_effect{KeyWindowEffect::None};
    std::optional<PlaybackCommand> command;
    bool show_osd{false};
};

// Shared key-to-command translation for every renderer backend. Thread-safe.
class KeyActionMapper {
public:
    void setHotkeyManager(const HotkeyManager& hotkey_manager);
    void resetVolumeMemory();
    void noteVolume(float volume);
    float muteToggleTarget(float current_volume);
    KeyPressResult handleKeyPress(const KeyPress& key, bool fullscreen, float current_volume);

private:
    KeyPressResult resultForAction(PlayerAction action, bool ctrl, float current_volume);
    float muteToggleTargetLocked(float current_volume);

    std::mutex mutex_;
    HotkeyManager hotkey_manager_{};
    float last_nonzero_volume_{1.0f};
};

// Queues an OpenFile command for an SDL_DROPFILE path and releases it with SDL_free.
void pushDroppedFile(PlaybackCommandQueue& queue, char* sdl_drop_file);

// True for a raw Win32 WM_KEYDOWN/WM_SYSKEYDOWN of 'F' delivered as SDL_SYSWMEVENT (bypasses IME).
bool isWin32FullscreenKey(const SDL_Event& event);

}  // namespace vp::input
