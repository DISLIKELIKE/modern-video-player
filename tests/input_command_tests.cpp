// Non-window tests for the shared key mapping and playback command queue.
#include "input/key_action_mapper.h"
#include "input/playback_command.h"

#define SDL_MAIN_HANDLED
#if __has_include(<SDL2/SDL.h>)
#include <SDL2/SDL.h>
#elif __has_include(<SDL.h>)
#include <SDL.h>
#endif

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using vp::input::KeyActionMapper;
using vp::input::KeyPress;
using vp::input::KeyPressResult;
using vp::input::KeyWindowEffect;
using vp::input::PlaybackCommand;
using vp::input::PlaybackCommandQueue;
using vp::input::PlaybackCommandType;

void expect(bool condition, const std::string& what) {
    if (!condition) {
        throw std::runtime_error(what);
    }
}

bool near(double a, double b) {
    return std::abs(a - b) < 1e-6;
}

PlaybackCommand cmd(PlaybackCommandType type, double value = 0.0) {
    PlaybackCommand command;
    command.type = type;
    command.value = value;
    return command;
}

KeyPressResult press(KeyActionMapper& mapper, int key_code, bool ctrl = false, float volume = 1.0f,
                     bool fullscreen = false) {
    KeyPress key;
    key.key_code = key_code;
    key.ctrl = ctrl;
    return mapper.handleKeyPress(key, fullscreen, volume);
}

void testQueueMergesAdjacentDeltas() {
    PlaybackCommandQueue queue;
    queue.push(cmd(PlaybackCommandType::SeekBy, 5.0));
    queue.push(cmd(PlaybackCommandType::SeekBy, 5.0));
    queue.push(cmd(PlaybackCommandType::TogglePause));
    queue.push(cmd(PlaybackCommandType::SeekBy, -30.0));
    expect(queue.size() == 3, "adjacent SeekBy should merge into one entry");
    PlaybackCommand out;
    expect(queue.tryPop(out) && out.type == PlaybackCommandType::SeekBy && near(out.value, 10.0), "first SeekBy sums to 10");
    expect(queue.tryPop(out) && out.type == PlaybackCommandType::TogglePause, "order is preserved");
    expect(queue.tryPop(out) && near(out.value, -30.0), "non-adjacent SeekBy is kept separate");
    expect(!queue.tryPop(out), "queue drained");
}

void testQueueKeepsLatestAbsolute() {
    PlaybackCommandQueue queue;
    queue.push(cmd(PlaybackCommandType::SetVolume, 0.2));
    queue.push(cmd(PlaybackCommandType::SetVolume, 0.7));
    PlaybackCommand open = cmd(PlaybackCommandType::OpenFile);
    open.path = "a.mp4";
    queue.push(open);
    open.path = "b.mp4";
    queue.push(open);
    PlaybackCommand out;
    expect(queue.size() == 2, "absolute commands collapse");
    expect(queue.tryPop(out) && near(out.value, 0.7), "latest volume wins");
    expect(queue.tryPop(out) && out.path == "b.mp4", "latest dropped file wins");
}

void testQueueDoesNotMergeEvents() {
    PlaybackCommandQueue queue;
    queue.push(cmd(PlaybackCommandType::TogglePause));
    queue.push(cmd(PlaybackCommandType::TogglePause));
    expect(queue.size() == 2, "two pause toggles stay two commands");
}

void testQueueRejectsWhenFull() {
    PlaybackCommandQueue queue;
    for (size_t i = 0; i < PlaybackCommandQueue::kMaxPendingCommands; ++i) {
        queue.push(cmd(i % 2 == 0 ? PlaybackCommandType::NextItem : PlaybackCommandType::PreviousItem));
    }
    expect(!queue.push(cmd(PlaybackCommandType::TogglePause)), "push beyond capacity is rejected");
    expect(queue.size() == PlaybackCommandQueue::kMaxPendingCommands, "size stays at capacity");
}

void testKeyMapping() {
    KeyActionMapper mapper;
    KeyPressResult r = press(mapper, SDLK_RIGHT);
    expect(r.command && r.command->type == PlaybackCommandType::SeekBy && near(r.command->value, 5.0), "Right seeks +5s");
    r = press(mapper, SDLK_LEFT, true);
    expect(r.command && near(r.command->value, -30.0), "Ctrl+Left seeks -30s");
    r = press(mapper, SDLK_UP, false, 0.5f);
    expect(r.command && r.command->type == PlaybackCommandType::SetVolume && near(r.command->value, 0.55), "Up adds 0.05");
    r = press(mapper, SDLK_EQUALS, false, 1.0f);
    expect(r.command && near(r.command->value, 1.0), "= is VolumeUp fallback and clamps at 1");
    r = press(mapper, 'j', true);
    expect(r.command && r.command->type == PlaybackCommandType::ChangeAudioDelay, "Ctrl+J changes audio delay");
    r = press(mapper, 'j');
    expect(r.command && r.command->type == PlaybackCommandType::ChangeSubtitleDelay && near(r.command->value, -0.1),
           "J changes subtitle delay");
    r = press(mapper, '5');
    expect(r.command && r.command->type == PlaybackCommandType::SeekToRatio && near(r.command->value, 0.5), "5 seeks to 50%");
    r = press(mapper, 's');
    expect(r.command && r.command->type == PlaybackCommandType::TakeScreenshot && !r.show_osd, "screenshot without OSD");
}

void testWindowKeys() {
    KeyActionMapper mapper;
    expect(press(mapper, SDLK_ESCAPE).window_effect == KeyWindowEffect::Quit, "Esc quits when windowed");
    expect(press(mapper, SDLK_ESCAPE, false, 1.0f, true).window_effect == KeyWindowEffect::ToggleFullscreen,
           "Esc leaves fullscreen");
    expect(press(mapper, SDLK_RETURN).window_effect == KeyWindowEffect::ToggleFullscreen, "Enter toggles fullscreen");
    const KeyPressResult r = press(mapper, SDLK_F12);
    expect(!r.command && r.window_effect == KeyWindowEffect::None, "unbound key does nothing");
}

void testMuteRestoresPreviousVolume() {
    KeyActionMapper mapper;
    mapper.noteVolume(0.3f);
    KeyPressResult r = press(mapper, 'm', false, 0.3f);
    expect(r.command && near(r.command->value, 0.0), "M mutes");
    r = press(mapper, 'm', false, 0.0f);
    expect(r.command && near(r.command->value, 0.3), "M restores 0.3, not max(0.5, 0.3)");
    mapper.resetVolumeMemory();
    expect(near(mapper.muteToggleTarget(0.0f), 1.0), "after reset unmute restores 1.0");
}

}  // namespace

int main() {
    const struct {
        const char* name;
        void (*fn)();
    } tests[] = {
        {"queue_merges_adjacent_deltas", testQueueMergesAdjacentDeltas},
        {"queue_keeps_latest_absolute", testQueueKeepsLatestAbsolute},
        {"queue_does_not_merge_events", testQueueDoesNotMergeEvents},
        {"queue_rejects_when_full", testQueueRejectsWhenFull},
        {"key_mapping", testKeyMapping},
        {"window_keys", testWindowKeys},
        {"mute_restores_previous_volume", testMuteRestoresPreviousVolume},
    };
    int failed = 0;
    for (const auto& test : tests) {
        try {
            test.fn();
            std::cout << "[PASS] " << test.name << "\n";
        } catch (const std::exception& error) {
            ++failed;
            std::cout << "[FAIL] " << test.name << ": " << error.what() << "\n";
        }
    }
    return failed == 0 ? 0 : 1;
}
