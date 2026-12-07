#include "diagnostics/settings_checks.h"

#include <cmath>
#include <filesystem>
#include <iostream>
#include <system_error>
#include <vector>

#include "app/app_settings.h"
#include "config/settings_manager.h"

namespace vp::diagnostics {

namespace {

const char* boolText(bool value) {
    return value ? "true" : "false";
}

}  // namespace

bool runSettingsPersistenceCheck(const std::string& settings_path_override) {
    std::error_code ec;
    std::filesystem::path check_path;
    if (!settings_path_override.empty()) {
        check_path = std::filesystem::path(settings_path_override);
    } else {
        check_path = std::filesystem::temp_directory_path(ec) / "modern_video_player_settings_check.ini";
        if (ec || check_path.empty()) {
            check_path = std::filesystem::path("build") / "modern_video_player_settings_check.ini";
        }
    }

    const std::string check_path_text = check_path.string();
    if (check_path.has_parent_path()) {
        std::filesystem::create_directories(check_path.parent_path(), ec);
    }
    std::filesystem::remove(check_path, ec);
    ec.clear();

    constexpr float expected_volume = 0.37f;
    constexpr double expected_speed = 1.25;
    constexpr double expected_audio_delay = 0.2;
    constexpr double expected_subtitle_delay = -0.3;
    constexpr bool expected_prefer_hardware_decode = false;
    constexpr render::VideoRendererType expected_renderer = render::VideoRendererType::OpenGL;
    constexpr bool expected_resume_last_playlist = false;
    constexpr int expected_playlist_index = 3;
    constexpr int expected_subtitle_key = 'x';
    const std::vector<std::string> expected_subtitle_languages = {"zh-cn", "en"};
    constexpr subtitle::EmbeddedSubtitleForcedPolicy expected_subtitle_forced_policy =
        subtitle::EmbeddedSubtitleForcedPolicy::PreferForced;
    constexpr subtitle::EmbeddedSubtitleSdhPolicy expected_subtitle_sdh_policy =
        subtitle::EmbeddedSubtitleSdhPolicy::AvoidSdh;

    config::SettingsManager writer_manager;
    app::AppSettings initial = app::loadAppSettings(writer_manager, check_path_text);
    input::HotkeyManager expected_hotkeys = initial.hotkey_manager;
    expected_hotkeys.bind(input::PlayerAction::ToggleSubtitle, expected_subtitle_key);
    subtitle::EmbeddedSubtitleSelectionPolicy expected_subtitle_policy{};
    expected_subtitle_policy.preferred_languages = expected_subtitle_languages;
    expected_subtitle_policy.forced_policy = expected_subtitle_forced_policy;
    expected_subtitle_policy.sdh_policy = expected_subtitle_sdh_policy;

    app::AppSettings expected = initial;
    expected.volume = expected_volume;
    expected.playback_speed = expected_speed;
    expected.audio_delay_seconds = expected_audio_delay;
    expected.subtitle_delay_seconds = expected_subtitle_delay;
    expected.prefer_hardware_decode = expected_prefer_hardware_decode;
    expected.preferred_renderer = expected_renderer;
    expected.resume_last_playlist = expected_resume_last_playlist;
    expected.last_playlist_index = expected_playlist_index;
    expected.embedded_subtitle_selection_policy = expected_subtitle_policy;
    expected.hotkey_manager = expected_hotkeys;
    app::saveAppSettings(writer_manager, check_path_text, expected);

    config::SettingsManager reader_manager;
    app::AppSettings restored = app::loadAppSettings(reader_manager, check_path_text);

    const bool volume_ok = std::abs(restored.volume - expected_volume) < 1e-6f;
    const bool speed_ok = std::abs(restored.playback_speed - expected_speed) < 1e-9;
    const bool audio_delay_ok = std::abs(restored.audio_delay_seconds - expected_audio_delay) < 1e-9;
    const bool subtitle_delay_ok = std::abs(restored.subtitle_delay_seconds - expected_subtitle_delay) < 1e-9;
    const bool decode_pref_ok = restored.prefer_hardware_decode == expected_prefer_hardware_decode;
    const bool renderer_pref_ok = restored.preferred_renderer == expected_renderer;
    const bool resume_ok = restored.resume_last_playlist == expected_resume_last_playlist;
    const bool index_ok = restored.last_playlist_index == expected_playlist_index;
    const bool subtitle_languages_ok =
        restored.embedded_subtitle_selection_policy.preferred_languages == expected_subtitle_languages;
    const bool subtitle_forced_policy_ok =
        restored.embedded_subtitle_selection_policy.forced_policy == expected_subtitle_forced_policy;
    const bool subtitle_sdh_policy_ok =
        restored.embedded_subtitle_selection_policy.sdh_policy == expected_subtitle_sdh_policy;

    const auto subtitle_key = restored.hotkey_manager.keyForAction(input::PlayerAction::ToggleSubtitle);
    const bool hotkey_ok = subtitle_key.has_value() && *subtitle_key == expected_subtitle_key;

    const bool result = volume_ok && speed_ok && audio_delay_ok && subtitle_delay_ok && decode_pref_ok &&
                        renderer_pref_ok && resume_ok && index_ok && subtitle_languages_ok &&
                        subtitle_forced_policy_ok && subtitle_sdh_policy_ok && hotkey_ok;

    const std::string p = "settings-persistence-check";
    std::cout << p << ".path=" << check_path_text << std::endl;
    std::cout << p << ".volume_ok=" << boolText(volume_ok) << std::endl;
    std::cout << p << ".speed_ok=" << boolText(speed_ok) << std::endl;
    std::cout << p << ".audio_delay_ok=" << boolText(audio_delay_ok) << std::endl;
    std::cout << p << ".subtitle_delay_ok=" << boolText(subtitle_delay_ok) << std::endl;
    std::cout << p << ".decode_pref_ok=" << boolText(decode_pref_ok) << std::endl;
    std::cout << p << ".renderer_pref_ok=" << boolText(renderer_pref_ok) << std::endl;
    std::cout << p << ".resume_ok=" << boolText(resume_ok) << std::endl;
    std::cout << p << ".index_ok=" << boolText(index_ok) << std::endl;
    std::cout << p << ".subtitle_languages_ok=" << boolText(subtitle_languages_ok) << std::endl;
    std::cout << p << ".subtitle_forced_policy_ok=" << boolText(subtitle_forced_policy_ok) << std::endl;
    std::cout << p << ".subtitle_sdh_policy_ok=" << boolText(subtitle_sdh_policy_ok) << std::endl;
    std::cout << p << ".hotkey_ok=" << boolText(hotkey_ok) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;

    std::filesystem::remove(check_path, ec);
    return result;
}

}  // namespace vp::diagnostics
