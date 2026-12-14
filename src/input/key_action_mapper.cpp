#include "input/key_action_mapper.h"

#if __has_include(<SDL2/SDL.h>)
#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>
#elif __has_include(<SDL.h>)
#include <SDL.h>
#include <SDL_syswm.h>
#else
#error "SDL2 headers not found"
#endif

#include <algorithm>
#include <utility>

#include "logger.h"

namespace vp::input {

namespace {

constexpr float kVolumeStep = 0.05f;
constexpr float kAudibleVolumeThreshold = 0.0001f;
constexpr float kUnmuteFallbackVolume = 0.5f;
constexpr double kSeekStepSeconds = 5.0;
constexpr double kSeekStepSecondsCtrl = 30.0;
constexpr double kSpeedStep = 0.1;
constexpr double kDelayStepSeconds = 0.1;
constexpr double kSeekPercentStep = 0.1;

float clampUnitVolume(float value) {
    return std::max(0.0f, std::min(1.0f, value));
}

PlaybackCommand makeCommand(PlaybackCommandType type, double value = 0.0) {
    PlaybackCommand command;
    command.type = type;
    command.value = value;
    return command;
}

std::optional<PlaybackCommandType> simpleCommandFor(PlayerAction action) {
    switch (action) {
    case PlayerAction::PlayPause: return PlaybackCommandType::TogglePause;
    case PlayerAction::SpeedReset: return PlaybackCommandType::ResetSpeed;
    case PlayerAction::SetABRepeatStart: return PlaybackCommandType::SetABRepeatStart;
    case PlayerAction::SetABRepeatEnd: return PlaybackCommandType::SetABRepeatEnd;
    case PlayerAction::ClearABRepeat: return PlaybackCommandType::ClearABRepeat;
    case PlayerAction::TakeScreenshot: return PlaybackCommandType::TakeScreenshot;
    case PlayerAction::StepFrameBackward: return PlaybackCommandType::StepFrameBackward;
    case PlayerAction::StepFrameForward: return PlaybackCommandType::StepFrameForward;
    case PlayerAction::PreviousChapter: return PlaybackCommandType::PreviousChapter;
    case PlayerAction::NextChapter: return PlaybackCommandType::NextChapter;
    case PlayerAction::PreviousItem: return PlaybackCommandType::PreviousItem;
    case PlayerAction::NextItem: return PlaybackCommandType::NextItem;
    case PlayerAction::ToggleSubtitle: return PlaybackCommandType::ToggleSubtitle;
    default: return std::nullopt;
    }
}

bool isSeekPercentAction(PlayerAction action) {
    const int ordinal = static_cast<int>(action) - static_cast<int>(PlayerAction::SeekTo10Percent);
    return ordinal >= 0 && ordinal < 9;
}

}  // namespace

void KeyActionMapper::setHotkeyManager(const HotkeyManager& hotkey_manager) {
    std::lock_guard<std::mutex> lock(mutex_);
    hotkey_manager_ = hotkey_manager;
}

void KeyActionMapper::resetVolumeMemory() {
    std::lock_guard<std::mutex> lock(mutex_);
    last_nonzero_volume_ = 1.0f;
}

/// 记录最近一次可闻音量，供取消静音时恢复。
void KeyActionMapper::noteVolume(float volume) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (volume > kAudibleVolumeThreshold) {
        last_nonzero_volume_ = clampUnitVolume(volume);
    }
}

/// 计算静音切换后的目标音量：有声则静音并记住原值；已静音则恢复原值，没有记录时用 0.5。
float KeyActionMapper::muteToggleTarget(float current_volume) {
    std::lock_guard<std::mutex> lock(mutex_);
    return muteToggleTargetLocked(current_volume);
}

float KeyActionMapper::muteToggleTargetLocked(float current_volume) {
    const float current = clampUnitVolume(current_volume);
    if (current > kAudibleVolumeThreshold) {
        last_nonzero_volume_ = current;
        return 0.0f;
    }
    const float restored = clampUnitVolume(last_nonzero_volume_);
    return restored > kAudibleVolumeThreshold ? restored : kUnmuteFallbackVolume;
}

/// 把一次按键翻译为窗口动作或播放命令；三个渲染后端共用，保证按键行为一致。
KeyPressResult KeyActionMapper::handleKeyPress(const KeyPress& key, bool fullscreen, float current_volume) {
    KeyPressResult result;
    if (key.key_code == SDLK_ESCAPE) {
        result.window_effect = fullscreen ? KeyWindowEffect::ToggleFullscreen : KeyWindowEffect::Quit;
        return result;
    }
    if (key.key_code == SDLK_RETURN || key.key_code == SDLK_KP_ENTER || key.key_code == SDLK_f ||
        key.scancode == SDL_SCANCODE_F) {
        result.window_effect = KeyWindowEffect::ToggleFullscreen;
        return result;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    std::optional<PlayerAction> action = hotkey_manager_.actionForKey(key.key_code);
    if (!action && key.key_code == SDLK_EQUALS) {
        action = PlayerAction::VolumeUp;
    } else if (!action && key.key_code == SDLK_MINUS) {
        action = PlayerAction::VolumeDown;
    }
    if (!action) {
        return result;
    }
    return resultForAction(*action, key.ctrl, current_volume);
}

KeyPressResult KeyActionMapper::resultForAction(PlayerAction action, bool ctrl, float current_volume) {
    KeyPressResult result;
    result.show_osd = action != PlayerAction::TakeScreenshot && action != PlayerAction::Quit;
    if (const auto simple = simpleCommandFor(action)) {
        result.command = makeCommand(*simple);
        return result;
    }
    if (isSeekPercentAction(action)) {
        const int ordinal = static_cast<int>(action) - static_cast<int>(PlayerAction::SeekTo10Percent) + 1;
        result.command = makeCommand(PlaybackCommandType::SeekToRatio, ordinal * kSeekPercentStep);
        return result;
    }
    switch (action) {
    case PlayerAction::SeekBackward:
    case PlayerAction::SeekForward: {
        const double step = ctrl ? kSeekStepSecondsCtrl : kSeekStepSeconds;
        result.command = makeCommand(PlaybackCommandType::SeekBy, action == PlayerAction::SeekForward ? step : -step);
        break;
    }
    case PlayerAction::VolumeUp:
    case PlayerAction::VolumeDown: {
        const float direction = action == PlayerAction::VolumeUp ? 1.0f : -1.0f;
        const float next = clampUnitVolume(current_volume + direction * kVolumeStep);
        if (next > kAudibleVolumeThreshold) {
            last_nonzero_volume_ = next;
        }
        result.command = makeCommand(PlaybackCommandType::SetVolume, next);
        break;
    }
    case PlayerAction::ToggleMute:
        result.command = makeCommand(PlaybackCommandType::SetVolume, muteToggleTargetLocked(current_volume));
        break;
    case PlayerAction::SpeedDown:
    case PlayerAction::SpeedUp:
        result.command = makeCommand(PlaybackCommandType::ChangeSpeed,
                                     action == PlayerAction::SpeedUp ? kSpeedStep : -kSpeedStep);
        break;
    case PlayerAction::SubtitleDelayDown:
    case PlayerAction::SubtitleDelayUp: {
        const double delta = action == PlayerAction::SubtitleDelayUp ? kDelayStepSeconds : -kDelayStepSeconds;
        result.command = makeCommand(ctrl ? PlaybackCommandType::ChangeAudioDelay
                                          : PlaybackCommandType::ChangeSubtitleDelay, delta);
        break;
    }
    case PlayerAction::ToggleFullscreen:
        result.window_effect = KeyWindowEffect::ToggleFullscreen;
        break;
    case PlayerAction::Quit:
        result.window_effect = KeyWindowEffect::Quit;
        break;
    default:
        LOG_WARNING("[输入映射][按键] 未处理的按键动作；动作=" << HotkeyManager::actionConfigKey(action)
                    << "；结果=跳过");
        break;
    }
    return result;
}

void pushDroppedFile(PlaybackCommandQueue& queue, char* sdl_drop_file) {
    if (!sdl_drop_file) {
        return;
    }
    PlaybackCommand command;
    command.type = PlaybackCommandType::OpenFile;
    command.path = sdl_drop_file;
    SDL_free(sdl_drop_file);
    if (command.path.empty()) {
        LOG_WARNING("[输入命令][拖放] 拖放路径为空；结果=跳过");
        return;
    }
    LOG_INFO("[输入命令][拖放] 收到拖放文件；路径=" << command.path);
    queue.push(std::move(command));
}

bool isWin32FullscreenKey(const SDL_Event& event) {
#if defined(_WIN32)
    if (event.type != SDL_SYSWMEVENT || !event.syswm.msg || event.syswm.msg->subsystem != SDL_SYSWM_WINDOWS) {
        return false;
    }
    constexpr unsigned int kWmKeyDown = 0x0100;
    constexpr unsigned int kWmSysKeyDown = 0x0104;
    const unsigned int message = event.syswm.msg->msg.win.msg;
    const uintptr_t key = static_cast<uintptr_t>(event.syswm.msg->msg.win.wParam);
    return (message == kWmKeyDown || message == kWmSysKeyDown) && key == static_cast<uintptr_t>('F');
#else
    (void)event;
    return false;
#endif
}

}  // namespace vp::input
