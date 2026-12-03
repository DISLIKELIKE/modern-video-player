#include "app/playback_application.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "app/app_settings.h"
#include "app/playlist_inputs.h"
#include "app/subtitle_policy_text.h"
#include "config/settings_manager.h"
#include "input/playback_input_source.h"
#include "logger.h"
#include "platform/platform_capabilities.h"
#include "platform/scoped_env_override.h"
#include "playlist/playlist_manager.h"
#include "render/renderer_factory.h"
#include "video_player.h"

namespace vp::app {

namespace {

std::unique_ptr<VideoPlayer> g_player;
std::atomic<int> g_quit_signal{0};

// Runs on the console control thread, so it must not touch the player or logger.
void signalHandler(int signal) {
    g_quit_signal.store(signal);
}

bool quitSignalReceived(const char* stage) {
    const int signal = g_quit_signal.load();
    if (signal == 0) {
        return false;
    }
    Logger::info(std::string("[播放应用][退出信号] 收到退出信号，转入正常退出流程；signal=") +
                 std::to_string(signal) + "；阶段=" + stage);
    return true;
}

bool tryResolveInteractiveMediaInput(const std::string& raw_input,
                                     playlist::PlaylistManager& playlist_manager,
                                     std::string& normalized_input,
                                     std::string& error) {
    playlist_manager = playlist::PlaylistManager{};
    normalized_input.clear();
    error.clear();

    if (raw_input.empty()) {
        error = "empty input";
        return false;
    }

    normalized_input = raw_input;
    if (raw_input.find("://") == std::string::npos) {
        std::error_code ec;
        std::filesystem::path fs_path(raw_input);
        if (!std::filesystem::exists(fs_path, ec) || ec) {
            error = "path does not exist";
            return false;
        }

        ec.clear();
        if (!std::filesystem::is_regular_file(fs_path, ec) || ec) {
            error = "path is not a regular file";
            return false;
        }

        ec.clear();
        const std::filesystem::path canonical_path = std::filesystem::weakly_canonical(fs_path, ec);
        normalized_input = (!ec ? canonical_path : fs_path.lexically_normal()).string();
    }

    playlist_manager = buildPlaylistFromInputs({normalized_input});
    if (playlist_manager.empty()) {
        error = "no playable items built from input";
        return false;
    }
    return true;
}

render::VideoRendererPtr createIdleRendererWindow(const input::HotkeyManager& hotkey_manager) {
    render::VideoRendererConfig renderer_config{};
    renderer_config.width = 1280;
    renderer_config.height = 720;
    renderer_config.title = "Modern Video Player - Drop Media Here";

    core::PlaybackOpenRequest idle_request{};
    idle_request.media_info.video_stream_idx = 0;
    idle_request.preferences.prefer_hardware_decode = true;
    idle_request.platform_capabilities = platform::PlatformCapabilitiesProbe::detect();
    const core::PlaybackOpenPlan idle_plan = core::PlaybackStrategy::buildOpenPlan(idle_request);

    std::vector<render::VideoRendererType> renderer_candidates = idle_plan.renderer_candidates;
    if (renderer_candidates.empty()) {
        renderer_candidates.push_back(render::VideoRendererType::SoftwareSDL);
    }

    const auto init_renderer = [&](render::VideoRendererType type) -> render::VideoRendererPtr {
        render::VideoRendererPtr renderer = render::RendererFactory::create(type);
        if (!renderer) {
            return nullptr;
        }
        if (!renderer->init(renderer_config)) {
            Logger::warning(std::string("Idle renderer init failed: ") + rendererTypeName(type));
            return nullptr;
        }
        input::IPlaybackInputSource* input_source = dynamic_cast<input::IPlaybackInputSource*>(renderer.get());
        if (!input_source) {
            Logger::warning(std::string("Idle renderer missing input source interface: ") + rendererTypeName(type));
            renderer->close();
            return nullptr;
        }
        input_source->setHotkeyManager(hotkey_manager);
        renderer->clear();
        renderer->present();
        Logger::info(std::string("Idle renderer initialized: ") + rendererTypeName(type));
        return renderer;
    };

    render::VideoRendererPtr renderer;
    for (render::VideoRendererType type : renderer_candidates) {
        renderer = init_renderer(type);
        if (renderer) {
            break;
        }
        Logger::warning(std::string("Idle renderer candidate failed: ") + rendererTypeName(type));
    }
    return renderer;
}

bool waitForIdlePlaylistSelection(const input::HotkeyManager& hotkey_manager,
                                  playlist::PlaylistManager& playlist_manager,
                                  std::string& normalized_input,
                                  bool& quit_requested) {
    normalized_input.clear();

    render::VideoRendererPtr idle_renderer = createIdleRendererWindow(hotkey_manager);
    if (!idle_renderer) {
        Logger::error("Failed to create idle renderer window");
        quit_requested = true;
        return false;
    }

    Logger::info("Idle window ready; waiting for drag-and-drop media input");
    input::IPlaybackInputSource* idle_input_source =
        dynamic_cast<input::IPlaybackInputSource*>(idle_renderer.get());
    if (!idle_input_source) {
        Logger::error("Idle renderer does not expose playback input source interface");
        quit_requested = true;
        idle_renderer->close();
        return false;
    }

    while (!quit_requested && playlist_manager.empty()) {
        idle_input_source->handleEvents();
        if (quitSignalReceived("空闲等待") || idle_input_source->shouldQuit()) {
            quit_requested = true;
            break;
        }

        std::string dropped_path;
        if (idle_input_source->consumeOpenFileRequest(dropped_path)) {
            std::string error;
            if (!tryResolveInteractiveMediaInput(dropped_path, playlist_manager, normalized_input, error)) {
                Logger::warning("Ignoring dropped input: " + dropped_path + " reason=" + error);
                continue;
            }
            Logger::info("Accepted dropped media: " + normalized_input);
            break;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    idle_renderer->close();
    return !quit_requested && !playlist_manager.empty();
}

}  // namespace

int runPlaybackApplication([[maybe_unused]] int argc,
                           [[maybe_unused]] char* argv[],
                           const PlaybackCliArgs& cli_args) {
    using platform::ScopedEnvOverride;

    Logger::init();

    std::cout << "========================================" << std::endl;
    std::cout << "  Video Player - FFmpeg + SDL2 + C++17" << std::endl;
    std::cout << "========================================" << std::endl;
    std::cout << std::endl;

    Logger::info("Starting Modern Video Player");

    signal(SIGINT, signalHandler);
    signal(SIGTERM, signalHandler);

    const std::string settings_path = "config/player_settings.ini";
    config::SettingsManager settings_manager;
    const AppSettings app_settings = loadAppSettings(settings_manager, settings_path);

    playlist::PlaylistManager playlist_manager = buildPlaylistFromInputs(cli_args.media_inputs);
    const bool interactive_idle_mode = playlist_manager.empty();
    size_t current_index = 0;
    if (!interactive_idle_mode &&
        app_settings.resume_last_playlist &&
        app_settings.last_playlist_index >= 0) {
        const size_t saved_index = static_cast<size_t>(app_settings.last_playlist_index);
        if (saved_index < playlist_manager.size()) {
            current_index = saved_index;
        }
    }

    // CLI output-color overrides are passed to renderers via environment for this process lifetime.
    std::optional<ScopedEnvOverride> opengl_hdr_output_mode_override;
    if (cli_args.has_opengl_hdr_output_mode) {
        opengl_hdr_output_mode_override.emplace("MVP_OPENGL_HDR_OUTPUT_MODE", cli_args.opengl_hdr_output_mode);
        Logger::info("OpenGL HDR output mode from CLI: " + cli_args.opengl_hdr_output_mode);
    }

    std::optional<ScopedEnvOverride> d3d11_hdr_output_mode_override;
    if (cli_args.has_d3d11_hdr_output_mode) {
        d3d11_hdr_output_mode_override.emplace("MVP_D3D11_HDR_OUTPUT_MODE", cli_args.d3d11_hdr_output_mode);
        Logger::info("D3D11 HDR output mode from CLI: " + cli_args.d3d11_hdr_output_mode);
    }

    std::optional<ScopedEnvOverride> opengl_3dlut_override;
    if (!cli_args.opengl_3dlut_file.empty()) {
        opengl_3dlut_override.emplace("MVP_OPENGL_3DLUT_FILE", cli_args.opengl_3dlut_file);
        Logger::info("OpenGL 3D LUT from CLI: " + cli_args.opengl_3dlut_file);
    }

    std::optional<ScopedEnvOverride> opengl_icc_profile_override;
    if (!cli_args.opengl_icc_profile_file.empty()) {
        opengl_icc_profile_override.emplace("MVP_OPENGL_ICC_PROFILE_FILE", cli_args.opengl_icc_profile_file);
        Logger::info("OpenGL ICC profile from CLI: " + cli_args.opengl_icc_profile_file);
    }

    std::optional<ScopedEnvOverride> opengl_auto_icc_override;
    if (cli_args.enable_opengl_auto_icc) {
        opengl_auto_icc_override.emplace("MVP_OPENGL_AUTO_ICC", "1");
        Logger::info("OpenGL auto ICC enabled from CLI");
    }

    g_player = std::make_unique<VideoPlayer>();
    g_player->setVolume(app_settings.volume);
    g_player->setPlaybackSpeed(app_settings.playback_speed);
    g_player->setAudioDelay(app_settings.audio_delay_seconds);
    g_player->setSubtitleDelay(app_settings.subtitle_delay_seconds);
    g_player->setPreferHardwareDecode(app_settings.prefer_hardware_decode);
    g_player->setPreferredRenderer(app_settings.preferred_renderer);
    g_player->setHotkeyManager(app_settings.hotkey_manager);
    subtitle::EmbeddedSubtitleSelectionPolicy subtitle_selection_policy =
        app_settings.embedded_subtitle_selection_policy;
    if (cli_args.has_preferred_subtitle_languages) {
        subtitle_selection_policy.preferred_languages = cli_args.preferred_subtitle_languages;
    }
    if (cli_args.has_subtitle_forced_policy) {
        subtitle_selection_policy.forced_policy = cli_args.subtitle_forced_policy;
    }
    if (cli_args.has_subtitle_sdh_policy) {
        subtitle_selection_policy.sdh_policy = cli_args.subtitle_sdh_policy;
    }
    g_player->setEmbeddedSubtitleSelectionPolicy(subtitle_selection_policy);
    Logger::info("Embedded subtitle selection policy: languages=" +
                 preferredSubtitleLanguagesToConfigValue(subtitle_selection_policy.preferred_languages) +
                 ", forced=" + embeddedSubtitleForcedPolicyName(subtitle_selection_policy.forced_policy) +
                 ", sdh=" + embeddedSubtitleSdhPolicyName(subtitle_selection_policy.sdh_policy));

    if (cli_args.has_preferred_embedded_subtitle_stream_index) {
        g_player->setPreferredEmbeddedSubtitleStreamIndex(cli_args.preferred_embedded_subtitle_stream_index);
        Logger::info("Preferred embedded subtitle stream index from CLI: " +
                     std::to_string(cli_args.preferred_embedded_subtitle_stream_index));
    }

    bool quit_requested = false;
    bool opened_any_media = false;
    std::string session_subtitle_override = cli_args.subtitle_file;

    while (!quit_requested) {
        if (playlist_manager.empty()) {
            if (!interactive_idle_mode) {
                break;
            }

            std::string accepted_input;
            if (!waitForIdlePlaylistSelection(g_player->hotkeyManager(),
                                              playlist_manager,
                                              accepted_input,
                                              quit_requested)) {
                if (quit_requested) {
                    break;
                }
                continue;
            }

            current_index = 0;
            Logger::info("Opening dropped media from idle window: " + accepted_input);
        }

        bool replacement_requested = false;
        std::string replacement_input;
        playlist::PlaylistManager replacement_playlist;

        while (!quit_requested && current_index < playlist_manager.size()) {
            if (quitSignalReceived("打开媒体前")) {
                quit_requested = true;
                break;
            }
            const playlist::PlaylistItem& item = playlist_manager.items()[current_index];
            Logger::info("Opening file: " + item.uri);

            if (!g_player->open(item.uri)) {
                Logger::error("Could not open media file: " + item.uri);
                if (current_index + 1 < playlist_manager.size()) {
                    ++current_index;
                    continue;
                }
                break;
            }

            opened_any_media = true;
            Logger::info("Starting playback...");
            std::cout << "Playing: " << item.uri << std::endl;

            const std::string subtitle_path =
                !session_subtitle_override.empty() ? session_subtitle_override : detectAutoSubtitlePath(item.uri);
            if (!subtitle_path.empty()) {
                if (g_player->loadExternalSubtitle(subtitle_path)) {
                    Logger::info("Loaded external subtitle: " + subtitle_path +
                                 " entries=" + std::to_string(g_player->externalSubtitleCount()));
                } else {
                    Logger::warning("Failed to load external subtitle: " + subtitle_path);
                }
            }

            g_player->play();

            bool next_requested = false;
            bool previous_requested = false;
            while (g_player->isPlaying() || g_player->isPaused()) {
                g_player->pumpEvents();
                if (quitSignalReceived("播放循环") || g_player->consumeQuitRequest()) {
                    quit_requested = true;
                    break;
                }

                std::string dropped_path;
                if (g_player->consumeOpenFileRequest(dropped_path)) {
                    std::string error;
                    if (tryResolveInteractiveMediaInput(dropped_path, replacement_playlist, replacement_input, error)) {
                        replacement_requested = true;
                        Logger::info("Dropped media will replace current playback: " + replacement_input);
                        g_player->stop();
                        break;
                    }
                    Logger::warning("Ignoring dropped input during playback: " + dropped_path + " reason=" + error);
                }

                if (g_player->consumeNextItemRequest()) {
                    next_requested = true;
                    break;
                }
                if (g_player->consumePreviousItemRequest()) {
                    previous_requested = true;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }

            g_player->stop();
            g_player->close();

            if (quit_requested || replacement_requested) {
                break;
            }

            if (previous_requested) {
                if (current_index > 0) {
                    --current_index;
                }
                continue;
            }

            if (next_requested) {
                if (current_index + 1 < playlist_manager.size()) {
                    ++current_index;
                    continue;
                }
                break;
            }

            if (current_index + 1 < playlist_manager.size()) {
                ++current_index;
                continue;
            }
            break;
        }

        if (quit_requested) {
            break;
        }

        if (replacement_requested) {
            playlist_manager = std::move(replacement_playlist);
            current_index = 0;
            session_subtitle_override.clear();
            Logger::info("Switching to dropped media playlist: " + replacement_input);
            continue;
        }

        if (interactive_idle_mode) {
            playlist_manager = playlist::PlaylistManager{};
            current_index = 0;
            continue;
        }

        break;
    }

    const float final_volume = g_player ? g_player->getVolume() : app_settings.volume;
    const double final_speed = g_player ? g_player->getPlaybackSpeed() : app_settings.playback_speed;
    const double final_audio_delay = g_player ? g_player->getAudioDelay() : app_settings.audio_delay_seconds;
    const double final_subtitle_delay = g_player ? g_player->getSubtitleDelay() : app_settings.subtitle_delay_seconds;
    const subtitle::EmbeddedSubtitleSelectionPolicy final_subtitle_policy =
        g_player ? g_player->embeddedSubtitleSelectionPolicy() : app_settings.embedded_subtitle_selection_policy;
    const input::HotkeyManager& final_hotkeys = g_player ? g_player->hotkeyManager() : app_settings.hotkey_manager;
    saveAppSettings(settings_manager,
                    settings_path,
                    final_volume,
                    final_speed,
                    final_audio_delay,
                    final_subtitle_delay,
                    app_settings.prefer_hardware_decode,
                    app_settings.preferred_renderer,
                    app_settings.resume_last_playlist,
                    static_cast<int>(current_index),
                    final_subtitle_policy,
                    final_hotkeys);

    if (!opened_any_media) {
        if (!interactive_idle_mode) {
            Logger::error("No media could be opened");
            Logger::shutdown();
            return 1;
        }

        Logger::info("Player closed without opening media");
        Logger::shutdown();
        return 0;
    }

    Logger::info("Playback finished");
    Logger::shutdown();

    std::cout << std::endl;
    std::cout << "Playback finished." << std::endl;

    return 0;
}

}  // namespace vp::app
