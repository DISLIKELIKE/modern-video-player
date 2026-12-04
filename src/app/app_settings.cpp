#include "app/app_settings.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <system_error>
#include <utility>
#include <vector>

#include "app/playlist_inputs.h"
#include "app/subtitle_policy_text.h"
#include "ascii_text.h"
#include "logger.h"

namespace vp::app {

namespace {

std::string hotkeySettingKey(input::PlayerAction action) {
    return "hotkey." + input::HotkeyManager::actionConfigKey(action);
}

// Restores hotkey bindings; invalid tokens keep defaults, any conflict resets all to defaults.
void loadHotkeySettings(config::SettingsManager& settings_manager, input::HotkeyManager& hotkey_manager) {
    const bool restore_defaults_requested = settings_manager.getBool("hotkey.restore_defaults").value_or(false);
    if (restore_defaults_requested) {
        hotkey_manager.resetToDefaults();
        settings_manager.setBool("hotkey.restore_defaults", false);
        LOG_INFO("Hotkey restore requested, applied default bindings");
        return;
    }

    input::HotkeyManager candidate = hotkey_manager;
    bool invalid_hotkey_found = false;
    for (const input::PlayerAction action : input::HotkeyManager::allActions()) {
        const std::string key = hotkeySettingKey(action);
        const auto token = settings_manager.getString(key);
        if (!token) {
            continue;
        }

        const auto key_code = input::HotkeyManager::keyCodeFromToken(*token);
        if (!key_code) {
            LOG_WARNING("Invalid hotkey token for " << key << ": " << *token << ", keeping default binding");
            invalid_hotkey_found = true;
            continue;
        }
        candidate.bind(action, *key_code);
    }

    const auto conflicts = candidate.findConflicts();
    if (!conflicts.empty()) {
        for (const auto& [first_action, second_action] : conflicts) {
            const auto key_code = candidate.keyForAction(first_action);
            const std::string key_token = key_code ? input::HotkeyManager::keyCodeToToken(*key_code) : "UNKNOWN";
            LOG_WARNING("Hotkey conflict detected on key " << key_token
                        << ": " << input::HotkeyManager::actionConfigKey(first_action)
                        << " <-> " << input::HotkeyManager::actionConfigKey(second_action));
        }
        hotkey_manager.resetToDefaults();
        LOG_WARNING("Hotkey conflicts detected, restored default bindings");
        settings_manager.setBool("hotkey.restore_defaults", false);
        return;
    }

    hotkey_manager = candidate;
    if (invalid_hotkey_found) {
        LOG_WARNING("Some hotkey settings are invalid and were ignored");
    }
}

void syncHotkeySettings(config::SettingsManager& settings_manager, const input::HotkeyManager& hotkey_manager) {
    for (const input::PlayerAction action : input::HotkeyManager::allActions()) {
        const auto key_code = hotkey_manager.keyForAction(action);
        if (!key_code) {
            continue;
        }
        settings_manager.setString(hotkeySettingKey(action), input::HotkeyManager::keyCodeToToken(*key_code));
    }
}

}  // namespace

const char* rendererTypeName(render::VideoRendererType type) {
    switch (type) {
    case render::VideoRendererType::SoftwareSDL:
        return "SoftwareSDL";
    case render::VideoRendererType::D3D11:
        return "D3D11";
    case render::VideoRendererType::OpenGL:
        return "OpenGL";
    case render::VideoRendererType::Vulkan:
        return "Vulkan";
    case render::VideoRendererType::Auto:
    default:
        return "Auto";
    }
}

const char* rendererTypeConfigName(render::VideoRendererType type) {
    switch (type) {
    case render::VideoRendererType::SoftwareSDL:
        return "software";
    case render::VideoRendererType::D3D11:
        return "d3d11";
    case render::VideoRendererType::OpenGL:
        return "opengl";
    case render::VideoRendererType::Vulkan:
        return "vulkan";
    case render::VideoRendererType::Auto:
    default:
        return "auto";
    }
}

bool parseRendererTypeConfigValue(const std::string& raw_text, render::VideoRendererType& out_type) {
    const std::string normalized = detail::toLowerAscii(raw_text);
    if (normalized == "auto" || normalized == "default") {
        out_type = render::VideoRendererType::Auto;
        return true;
    }
    if (normalized == "software" || normalized == "softwaresdl" || normalized == "sdl") {
        out_type = render::VideoRendererType::SoftwareSDL;
        return true;
    }
    if (normalized == "d3d11" || normalized == "direct3d11") {
        out_type = render::VideoRendererType::D3D11;
        return true;
    }
    if (normalized == "opengl" || normalized == "gl") {
        out_type = render::VideoRendererType::OpenGL;
        return true;
    }
    if (normalized == "vulkan" || normalized == "vk") {
        out_type = render::VideoRendererType::Vulkan;
        return true;
    }
    return false;
}

AppSettings loadAppSettings(config::SettingsManager& settings_manager, const std::string& settings_path) {
    AppSettings settings{};

    const bool loaded = settings_manager.loadIni(settings_path);
    if (!loaded) {
        settings_manager.setInt("player.volume_percent", 100);
        settings_manager.setDouble("player.playback_speed", 1.0);
        settings_manager.setInt("player.audio_delay_ms", 0);
        settings_manager.setInt("player.subtitle_delay_ms", 0);
        settings_manager.setBool("decoder.prefer_hardware_decode", true);
        settings_manager.setString("renderer.preferred_backend", rendererTypeConfigName(settings.preferred_renderer));
        settings_manager.setBool("player.resume_last_playlist", true);
        settings_manager.setInt("player.last_playlist_index", 0);
        settings_manager.setString("subtitle.preferred_languages", "none");
        settings_manager.setString("subtitle.forced_policy", "auto");
        settings_manager.setString("subtitle.sdh_policy", "auto");
        settings_manager.setBool("hotkey.restore_defaults", false);
        syncHotkeySettings(settings_manager, settings.hotkey_manager);
        return settings;
    }

    if (const auto volume_percent = settings_manager.getInt("player.volume_percent")) {
        settings.volume = std::max(0.0f, std::min(1.0f, static_cast<float>(*volume_percent) / 100.0f));
    }
    if (const auto speed = settings_manager.getDouble("player.playback_speed")) {
        settings.playback_speed = std::max(0.5, std::min(2.0, *speed));
    }
    if (const auto audio_delay_ms = settings_manager.getInt("player.audio_delay_ms")) {
        settings.audio_delay_seconds = std::max(-5.0, std::min(5.0, static_cast<double>(*audio_delay_ms) / 1000.0));
    }
    if (const auto subtitle_delay_ms = settings_manager.getInt("player.subtitle_delay_ms")) {
        settings.subtitle_delay_seconds =
            std::max(-5.0, std::min(5.0, static_cast<double>(*subtitle_delay_ms) / 1000.0));
    }
    if (const auto prefer_hardware = settings_manager.getBool("decoder.prefer_hardware_decode")) {
        settings.prefer_hardware_decode = *prefer_hardware;
    }
    if (const auto preferred_renderer = settings_manager.getString("renderer.preferred_backend")) {
        render::VideoRendererType parsed_renderer = render::VideoRendererType::Auto;
        if (parseRendererTypeConfigValue(*preferred_renderer, parsed_renderer)) {
            settings.preferred_renderer = parsed_renderer;
        }
    }
    if (const auto resume_last = settings_manager.getBool("player.resume_last_playlist")) {
        settings.resume_last_playlist = *resume_last;
    }
    if (const auto index = settings_manager.getInt("player.last_playlist_index")) {
        settings.last_playlist_index = std::max(0, *index);
    }
    if (const auto preferred_languages = settings_manager.getString("subtitle.preferred_languages")) {
        std::vector<std::string> parsed_languages;
        if (parsePreferredSubtitleLanguages(*preferred_languages, parsed_languages)) {
            settings.embedded_subtitle_selection_policy.preferred_languages = std::move(parsed_languages);
        }
    }
    if (const auto forced_policy = settings_manager.getString("subtitle.forced_policy")) {
        subtitle::EmbeddedSubtitleForcedPolicy parsed_forced_policy{};
        if (parseEmbeddedSubtitleForcedPolicy(*forced_policy, parsed_forced_policy)) {
            settings.embedded_subtitle_selection_policy.forced_policy = parsed_forced_policy;
        }
    }
    if (const auto sdh_policy = settings_manager.getString("subtitle.sdh_policy")) {
        subtitle::EmbeddedSubtitleSdhPolicy parsed_sdh_policy{};
        if (parseEmbeddedSubtitleSdhPolicy(*sdh_policy, parsed_sdh_policy)) {
            settings.embedded_subtitle_selection_policy.sdh_policy = parsed_sdh_policy;
        }
    }
    loadHotkeySettings(settings_manager, settings.hotkey_manager);

    settings_manager.setInt("player.volume_percent", static_cast<int>(std::lround(settings.volume * 100.0f)));
    settings_manager.setDouble("player.playback_speed", settings.playback_speed);
    settings_manager.setInt("player.audio_delay_ms",
                            static_cast<int>(std::lround(settings.audio_delay_seconds * 1000.0)));
    settings_manager.setInt("player.subtitle_delay_ms",
                            static_cast<int>(std::lround(settings.subtitle_delay_seconds * 1000.0)));
    settings_manager.setBool("decoder.prefer_hardware_decode", settings.prefer_hardware_decode);
    settings_manager.setString("renderer.preferred_backend", rendererTypeConfigName(settings.preferred_renderer));
    settings_manager.setBool("player.resume_last_playlist", settings.resume_last_playlist);
    settings_manager.setInt("player.last_playlist_index", settings.last_playlist_index);
    settings_manager.setString("subtitle.preferred_languages",
                               preferredSubtitleLanguagesToConfigValue(
                                   settings.embedded_subtitle_selection_policy.preferred_languages));
    settings_manager.setString("subtitle.forced_policy",
                               embeddedSubtitleForcedPolicyName(settings.embedded_subtitle_selection_policy.forced_policy));
    settings_manager.setString("subtitle.sdh_policy",
                               embeddedSubtitleSdhPolicyName(settings.embedded_subtitle_selection_policy.sdh_policy));
    settings_manager.setBool("hotkey.restore_defaults", false);
    syncHotkeySettings(settings_manager, settings.hotkey_manager);

    return settings;
}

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
                     const input::HotkeyManager& hotkey_manager) {
    const float clamped_volume = std::max(0.0f, std::min(1.0f, volume));
    const double clamped_speed = std::max(0.5, std::min(2.0, playback_speed));
    const double clamped_audio_delay = std::max(-5.0, std::min(5.0, audio_delay_seconds));
    const double clamped_subtitle_delay = std::max(-5.0, std::min(5.0, subtitle_delay_seconds));

    settings_manager.setInt("player.volume_percent", static_cast<int>(std::lround(clamped_volume * 100.0f)));
    settings_manager.setDouble("player.playback_speed", clamped_speed);
    settings_manager.setInt("player.audio_delay_ms", static_cast<int>(std::lround(clamped_audio_delay * 1000.0)));
    settings_manager.setInt("player.subtitle_delay_ms",
                            static_cast<int>(std::lround(clamped_subtitle_delay * 1000.0)));
    settings_manager.setBool("decoder.prefer_hardware_decode", prefer_hardware_decode);
    settings_manager.setString("renderer.preferred_backend", rendererTypeConfigName(preferred_renderer));
    settings_manager.setBool("player.resume_last_playlist", resume_last_playlist);
    settings_manager.setInt("player.last_playlist_index", std::max(0, last_playlist_index));
    settings_manager.setString("subtitle.preferred_languages",
                               preferredSubtitleLanguagesToConfigValue(
                                   embedded_subtitle_selection_policy.preferred_languages));
    settings_manager.setString("subtitle.forced_policy",
                               embeddedSubtitleForcedPolicyName(embedded_subtitle_selection_policy.forced_policy));
    settings_manager.setString("subtitle.sdh_policy",
                               embeddedSubtitleSdhPolicyName(embedded_subtitle_selection_policy.sdh_policy));
    syncHotkeySettings(settings_manager, hotkey_manager);

    if (!settings_manager.saveIni(settings_path)) {
        LOG_WARNING("Failed to save settings file: " << settings_path);
    }
}

std::string detectAutoSubtitlePath(const std::string& media_uri) {
    if (media_uri.find("://") != std::string::npos) {
        return {};
    }

    std::error_code ec;
    const std::filesystem::path candidate = pathFromUtf8(media_uri);
    for (const char* extension : {".ass", ".ssa", ".srt"}) {
        std::filesystem::path subtitle_candidate = candidate;
        subtitle_candidate.replace_extension(extension);
        if (std::filesystem::exists(subtitle_candidate, ec) && !ec &&
            std::filesystem::is_regular_file(subtitle_candidate, ec) && !ec) {
            return subtitle_candidate.u8string();
        }
        ec.clear();
    }
    return {};
}

}  // namespace vp::app
