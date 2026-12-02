#pragma once

#include <string>

#include "config/settings_manager.h"
#include "input/hotkey_manager.h"
#include "render/video_renderer.h"
#include "subtitle/embedded_subtitle_loader.h"

namespace vp::app {

// Persisted playback preferences loaded from and saved to the player INI file.
struct AppSettings {
    float volume{1.0f};
    double playback_speed{1.0};
    double audio_delay_seconds{0.0};
    double subtitle_delay_seconds{0.0};
    bool prefer_hardware_decode{true};
    render::VideoRendererType preferred_renderer{render::VideoRendererType::Auto};
    bool resume_last_playlist{true};
    int last_playlist_index{0};
    subtitle::EmbeddedSubtitleSelectionPolicy embedded_subtitle_selection_policy{};
    input::HotkeyManager hotkey_manager{};
};

const char* rendererTypeName(render::VideoRendererType type);
const char* rendererTypeConfigName(render::VideoRendererType type);
bool parseRendererTypeConfigValue(const std::string& raw_text, render::VideoRendererType& out_type);

// Writes defaults when the file is missing; otherwise clamps loaded values and writes them back to the manager.
AppSettings loadAppSettings(config::SettingsManager& settings_manager, const std::string& settings_path);

void saveAppSettings(config::SettingsManager& settings_manager,
                     const std::string& settings_path,
                     float volume,
                     double playback_speed,
                     double audio_delay_seconds,
                     double subtitle_delay_seconds,
                     bool prefer_hardware_decode,
                     render::VideoRendererType preferred_renderer,
                     bool resume_last_playlist,
                     int last_playlist_index,
                     const subtitle::EmbeddedSubtitleSelectionPolicy& embedded_subtitle_selection_policy,
                     const input::HotkeyManager& hotkey_manager);

// Returns a sibling .ass/.ssa/.srt with the same stem for local files, or empty.
std::string detectAutoSubtitlePath(const std::string& media_uri);

}  // namespace vp::app
