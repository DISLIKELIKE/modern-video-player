#include "video_player.h"
#include "app/app_settings.h"
#include "app/cli_args.h"
#include "app/playback_application.h"
#include "app/playlist_inputs.h"
#include "app/subtitle_policy_text.h"

#include "config/settings_manager.h"

#include "diagnostics/backend_checks.h"
#include "diagnostics/backend_session.h"
#include "diagnostics/diagnostic_support.h"
#include "diagnostics/interaction_checks.h"
#include "diagnostics/linux_checks.h"
#include "diagnostics/performance_checks.h"
#include "diagnostics/playback_checks.h"
#include "diagnostics/plugin_check.h"
#include "diagnostics/probe_report.h"
#include "diagnostics/screenshot_check.h"
#include "diagnostics/serial_checks.h"
#include "diagnostics/settings_checks.h"
#include "diagnostics/software_decode_checks.h"
#include "diagnostics/streaming_checks.h"
#include "diagnostics/subtitle_checks.h"

#include "demuxer.h"

#include "filters/filter_registry.h"

#include "media/format_support.h"
#include "media/ffmpeg_channel_layout_compat.h"

#include "playlist/playlist_manager.h"

#include "plugin/plugin_manager.h"

#include "logger.h"
#include "input/playback_input_source.h"

#include "mvp_version.h"

#include "render/renderer_factory.h"

#include "streaming/adaptive_bitrate_selector.h"

#include "streaming/dash_manifest_parser.h"

#include "streaming/hls_manifest_parser.h"

#include "streaming/http_stream_downloader.h"

#include "subtitle/subtitle_font_registry.h"

#include "subtitle/embedded_subtitle_loader.h"
#include "subtitle/libass_probe.h"

#include "subtitle/subtitle_parser.h"

#include "subtitle/subtitle_timeline.h"

#include "thread_safe_queue.h"

#if __has_include(<SDL2/SDL.h>)
#include <SDL2/SDL.h>
#elif __has_include(<SDL.h>)
#include <SDL.h>
#else
#error "SDL2 headers not found"
#endif



extern "C" {

#include <libavutil/error.h>

#include <libavutil/log.h>

}



#include <atomic>

#include <algorithm>

#include <chrono>

#include <csignal>

#include <cctype>

#include <cmath>

#include <cstdio>

#include <cstdlib>

#include <ctime>

#include <filesystem>

#include <fstream>

#include <functional>

#include <iomanip>

#include <iostream>

#include <limits>

#include <memory>

#include <set>

#include <sstream>

#include <system_error>

#include <thread>

#include <vector>



#if defined(_WIN32)

#ifndef NOMINMAX

#define NOMINMAX

#endif

#include <windows.h>
#include <dwrite.h>
#include <wrl/client.h>

#endif



using namespace vp;
using vp::app::PlaybackCliArgs;
using vp::app::parseEmbeddedSubtitleForcedPolicy;
using vp::app::parseEmbeddedSubtitleSdhPolicy;
using vp::app::parsePlaybackCliArgs;
using vp::app::parsePreferredSubtitleLanguages;
using namespace vp::diagnostics;



namespace {



std::string coverageLevel(size_t hit, size_t total) {

    if (total == 0 || hit == 0) {

        return "FAIL";

    }

    if (hit == total) {

        return "PASS";

    }

    return "PARTIAL";

}



void printCoverageLine(const std::string& category, size_t hit, size_t total, const std::vector<std::string>& missing) {

    std::cout << std::left << std::setw(12) << category

              << " " << std::setw(8) << coverageLevel(hit, total)

              << " (" << hit << "/" << total << ")";

    if (!missing.empty()) {

        std::cout << " missing: " << joinTopN(missing, 8);

    }

    std::cout << std::endl;

}



/// 打印运行时容器/编码能力与主流格式覆盖矩阵。

void printCapabilityMatrix() {

    const auto report = media::FormatSupport::queryRuntimeCapabilities();



    const std::vector<std::string> required_containers = {

        "mp4", "mkv", "mov", "avi", "webm", "flv", "ts", "m2ts"

    };

    const std::vector<std::string> required_video = {

        "h264", "hevc", "vp9", "av1", "mpeg2video"

    };

    const std::vector<std::string> required_audio = {

        "aac", "mp3", "ac3", "eac3", "dts", "flac", "opus", "vorbis", "pcm_s16le"

    };



    auto collect_missing = [](const std::vector<std::string>& required,

                              const std::function<bool(const std::string&)>& checker,

                              size_t& hit_out) {

        std::vector<std::string> missing;

        hit_out = 0;

        for (const auto& item : required) {

            if (checker(item)) {

                ++hit_out;

            } else {

                missing.push_back(item);

            }

        }

        return missing;

    };



    size_t container_hit = 0;

    const auto missing_containers = collect_missing(

        required_containers,

        [](const std::string& item) { return media::FormatSupport::isContainerSupported(item); },

        container_hit);

    size_t video_hit = 0;

    const auto missing_video = collect_missing(

        required_video,

        [](const std::string& item) { return media::FormatSupport::isVideoCodecLikelySupported(item); },

        video_hit);

    size_t audio_hit = 0;

    const auto missing_audio = collect_missing(

        required_audio,

        [](const std::string& item) { return media::FormatSupport::isAudioCodecLikelySupported(item); },

        audio_hit);



    std::cout << "=== Runtime Capability Report ===" << std::endl;

    std::cout << "Containers detected: " << report.containers.size() << std::endl;

    std::cout << "Video decoders detected: " << report.video_codecs.size() << std::endl;

    std::cout << "Audio decoders detected: " << report.audio_codecs.size() << std::endl;

    std::cout << std::endl;



    std::cout << "Top containers : " << joinTopN(report.containers) << std::endl;

    std::cout << "Top vcodecs    : " << joinTopN(report.video_codecs) << std::endl;

    std::cout << "Top acodecs    : " << joinTopN(report.audio_codecs) << std::endl;

    std::cout << std::endl;



    std::cout << "=== Mainstream Coverage Matrix ===" << std::endl;

    printCoverageLine("Container", container_hit, required_containers.size(), missing_containers);

    printCoverageLine("VideoCodec", video_hit, required_video.size(), missing_video);

    printCoverageLine("AudioCodec", audio_hit, required_audio.size(), missing_audio);

}



void printTargetDecision(const media::PlaybackCapabilityTarget& target) {

    const auto decision = media::FormatSupport::evaluatePlaybackTarget(target);

    std::cout << "=== Playback Target Evaluation ===" << std::endl;

    std::cout << "Target: " << target.width << "x" << target.height

              << " @" << target.fps << "fps, "

              << target.audio_channels << "ch, "

              << (target.video_bitrate / 1000000ULL) << "Mbps" << std::endl;

    std::cout << "suitable_for_realtime: " << (decision.suitable_for_realtime ? "true" : "false") << std::endl;

    std::cout << "recommends_hardware_decode: " << (decision.recommends_hardware_decode ? "true" : "false") << std::endl;

    std::cout << "recommends_d3d11_renderer: " << (decision.recommends_d3d11_renderer ? "true" : "false") << std::endl;

    std::cout << "reason: " << decision.reason << std::endl;

}



}  // namespace



/// 打印 CLI 用法、验证命令和播放器交互快捷键说明。

void printVersion() {

    std::cout << vp::build::kProductName << ' ' << vp::build::kVersion << std::endl;

}

void printUsage(const char* program_name) {

    std::cout << vp::build::kProductName << ' ' << vp::build::kVersion << std::endl;

    std::cout << std::endl;

    std::cout << "Usage: " << program_name << " [video_file] [more_video_files...]" << std::endl;

    std::cout << "       " << program_name << " [media_files...] --subtitle <subtitle.(srt|ass|ssa)>" << std::endl;
    std::cout << "       " << program_name << " [media_files...] --subtitle-track <stream_index>" << std::endl;
    std::cout << "       " << program_name << " [media_files...] --subtitle-language <lang[,lang2...]|none>" << std::endl;
    std::cout << "       " << program_name << " [media_files...] --subtitle-forced <auto|prefer|avoid|only> --subtitle-sdh <auto|prefer|avoid|only>" << std::endl;
    std::cout << "       " << program_name << " [media_files...] --opengl-hdr-output-mode <auto|off|force>" << std::endl;
    std::cout << "       " << program_name << " [media_files...] --d3d11-hdr-output-mode <auto|off|force>" << std::endl;
    std::cout << "       " << program_name << " [media_files...] --opengl-3dlut <cube_lut_file>" << std::endl;
    std::cout << "       " << program_name << " [media_files...] --opengl-icc-profile <icc_profile_file>" << std::endl;
    std::cout << "       " << program_name << " [media_files...] --opengl-auto-icc" << std::endl;

    std::cout << "       " << program_name << " <playlist.m3u8>" << std::endl;

    std::cout << "       " << program_name << " --capabilities" << std::endl;

    std::cout << "Launch without media to open an idle window, then drag files into it to play." << std::endl;

    std::cout << "       " << program_name << " --probe-file <media_file> [--json]" << std::endl;

    std::cout << "       " << program_name << " --subtitle-sync-check <subtitle.(srt|ass|ssa)>" << std::endl;

    std::cout << "       " << program_name << " --subtitle-style-check <subtitle.(srt|ass|ssa)>" << std::endl;

    std::cout << "       " << program_name << " --embedded-subtitle-check <media_file>" << std::endl;
    std::cout << "       " << program_name << " --bitmap-subtitle-check <media_file> [stream_index]" << std::endl;
    std::cout << "       " << program_name << " --bitmap-subtitle-stress-check" << std::endl;
    std::cout << "       " << program_name << " --embedded-subtitle-list <media_file>" << std::endl;
    std::cout << "       " << program_name << " --embedded-subtitle-select-check <media_file> <stream_index>" << std::endl;
    std::cout << "       " << program_name << " --embedded-subtitle-policy-check <media_file> [lang_list] [forced_policy] [sdh_policy]" << std::endl;
    std::cout << "       " << program_name << " --subtitle-ownership-check <media_file>" << std::endl;

    std::cout << "       " << program_name << " --attachment-font-check <media_file>" << std::endl;
    std::cout << "       " << program_name << " --directwrite-font-collection-check <media_file>" << std::endl;

    std::cout << "       " << program_name << " --playlist-flow-check <media1> <media2> <media3> <media4> <media5> [more...]" << std::endl;

    std::cout << "       " << program_name << " --settings-persistence-check [settings_file]" << std::endl;

    std::cout << "       " << program_name << " --renderer-fallback-check <media_file>" << std::endl;

    std::cout << "       " << program_name << " --windows-backend-check <media_file>" << std::endl;

    std::cout << "       " << program_name << " --chapter-nav-check <media_file>" << std::endl;

    std::cout << "       " << program_name << " --ab-repeat-check <media_file>" << std::endl;

    std::cout << "       " << program_name << " --frame-step-check <media_file>" << std::endl;

    std::cout << "       " << program_name << " --delay-adjust-check <media_file> <subtitle.(srt|ass|ssa)>" << std::endl;

    std::cout << "       " << program_name << " --numeric-seek-check <media_file>" << std::endl;

    std::cout << "       " << program_name << " --seek-burst-serial-check <media_file> [seek_count]" << std::endl;

    std::cout << "       " << program_name << " --paused-seek-serial-check <media_file> [seek_count]" << std::endl;

    std::cout << "       " << program_name << " --close-reopen-serial-check <media_file> [sample_ms]" << std::endl;

    std::cout << "       " << program_name
              << " --serial-failsession-regression-check <media_file> [seek_count] [paused_seek_count] [sample_ms]"
              << std::endl;

    std::cout << "       " << program_name << " --forced-failsession-check <media_file> [sample_ms]" << std::endl;
    std::cout << "       " << program_name << " --device-lost-check <media_file> [sample_ms]" << std::endl;

    std::cout << "       " << program_name << " --d3d11-diagnostics" << std::endl;
    std::cout << "       " << program_name << " --d3d11-hdr-output-check <media_file> [sample_ms]" << std::endl;
    std::cout << "       " << program_name << " --opengl-diagnostics" << std::endl;
    std::cout << "       " << program_name << " --vulkan-diagnostics" << std::endl;
    std::cout << "       " << program_name << " --opengl-output-color-check <media_file> <cube_lut_file> [sample_ms]" << std::endl;
    std::cout << "       " << program_name << " --opengl-output-color-icc-check <media_file> [sample_ms]" << std::endl;

    std::cout << "       " << program_name << " --version" << std::endl;

    std::cout << "       " << program_name << " --performance-log-check <media_file> [sample_ms]" << std::endl;
    std::cout << "       " << program_name << " --interaction-freeze-check <media_file> [sample_ms]" << std::endl;
    std::cout << "       " << program_name << " --linux-software-audio-check <media_file> [sample_ms]" << std::endl;
    std::cout << "       " << program_name << " --linux-opengl-playback-check <media_file> [sample_ms]" << std::endl;
    std::cout << "       " << program_name << " --linux-opengl-fallback-check <media_file> [sample_ms]" << std::endl;
    std::cout << "       " << program_name << " --linux-vaapi-fallback-check <media_file> [sample_ms]" << std::endl;
    std::cout << "       " << program_name << " --libass-shaping-check <subtitle.(ass|ssa)>" << std::endl;
    std::cout << "       " << program_name
              << " --embedded-subtitle-live-packet-check <media_file> [stream_index] [max_packets]" << std::endl;
    std::cout << "       " << program_name << " --linux-audio-backend-smoke <media_file> [sample_ms]" << std::endl;
    std::cout << "       " << program_name << " --core-playback-behavior-check <media_file> [sample_ms]" << std::endl;
    std::cout << "       " << program_name << " --ui-interaction-check <media_file> [sample_ms]" << std::endl;

    std::cout << "       " << program_name << " --software-video-decode-check <media_file> [sample_ms]" << std::endl;

    std::cout << "       " << program_name << " --software-video-send-probe <media_file> [send_timeout_ms]" << std::endl;

    std::cout << "       " << program_name << " --1080p60-check <media_file> [sample_ms]" << std::endl;

    std::cout << "       " << program_name << " --4k-playback-check <media_file> [sample_ms]" << std::endl;

    std::cout << "       " << program_name << " --high-bitrate-check <media_file> [sample_ms]" << std::endl;

    std::cout << "       " << program_name << " --long-playback-check <media_file> [sample_ms]" << std::endl;

    std::cout << "       " << program_name << " --plugin-check [plugin_dir_or_file]" << std::endl;

    std::cout << "       " << program_name << " --streaming-buffer-check <playlist_url> [segment_limit] [target_buffer_bytes]" << std::endl;

    std::cout << "       " << program_name << " --adaptive-bitrate-check <manifest_url> <bandwidth_samples_csv> [segment_limit] [target_buffer_bytes]" << std::endl;

    std::cout << "       " << program_name << " --screenshot-check <media_file>" << std::endl;

    std::cout << "       " << program_name

              << " --evaluate-target <width> <height> <fps> <audio_channels> <video_bitrate_mbps>" << std::endl;

    std::cout << std::endl;

    std::cout << "Controls:" << std::endl;

    std::cout << "  SPACE - Play/Pause" << std::endl;

    std::cout << "  ENTER/F or ALT+ENTER - Toggle Fullscreen" << std::endl;

    std::cout << "  ESC - Exit Fullscreen (or Quit when windowed)" << std::endl;

    std::cout << "  Q - Quit" << std::endl;

    std::cout << "  LEFT/RIGHT - Seek -/+5s" << std::endl;

    std::cout << "  CTRL+LEFT/CTRL+RIGHT - Seek -/+30s" << std::endl;

    std::cout << "  PAGEUP/PAGEDOWN - Previous/Next media in playlist" << std::endl;

    std::cout << "  HOME/END - Previous/Next chapter" << std::endl;

    std::cout << "  A/B/C - Set A point / Set B point / Clear A-B repeat" << std::endl;

    std::cout << "  S - Save screenshot" << std::endl;

    std::cout << "  , / . - Step backward / forward one frame when paused" << std::endl;

    std::cout << "  J / K - Subtitle delay -/+100ms" << std::endl;

    std::cout << "  CTRL+J / CTRL+K - Audio delay -/+100ms" << std::endl;

    std::cout << "  1..9 - Jump to 10%..90% of media" << std::endl;

    std::cout << "  [/ ] / R - Speed down/up/reset" << std::endl;

    std::cout << "  V - Toggle subtitles on/off" << std::endl;

    std::cout << "  M - Mute/Unmute" << std::endl;

    std::cout << "  Mouse drag progress bar - Seek" << std::endl;

    std::cout << "  Mouse drag volume bar - Volume" << std::endl;

    std::cout << "  +/- or Up/Down - Adjust volume" << std::endl;

    std::cout << "  Custom hotkeys: config/player_settings.ini (hotkey.*)" << std::endl;

    std::cout << "  Renderer preference: config/player_settings.ini (renderer.preferred_backend)" << std::endl;

    std::cout << "  Restore defaults: set hotkey.restore_defaults=true then restart" << std::endl;

    std::cout << std::endl;

}



/// 程序主入口；分发 CLI 检查命令或进入正常播放模式。

int main(int argc, char* argv[]) {

    if (argc >= 2 && std::string(argv[1]) == "--version") {

        printVersion();

        return 0;

    }

    if (argc >= 2 && std::string(argv[1]) == "--capabilities") {

        printCapabilityMatrix();

        return 0;

    }



    if (argc >= 2 && std::string(argv[1]) == "--evaluate-target") {

        if (argc < 7) {

            printUsage(argv[0]);

            return 1;

        }



        int width = 0;

        int height = 0;

        int channels = 0;

        double fps = 0.0;

        double bitrate_mbps = 0.0;

        if (!tryParseInt(argv[2], width) ||

            !tryParseInt(argv[3], height) ||

            !tryParseDouble(argv[4], fps) ||

            !tryParseInt(argv[5], channels) ||

            !tryParseDouble(argv[6], bitrate_mbps)) {

            printUsage(argv[0]);

            return 1;

        }



        media::PlaybackCapabilityTarget target{};

        target.width = width;

        target.height = height;

        target.fps = fps;

        target.audio_channels = channels;

        target.video_bitrate = static_cast<uint64_t>(std::max(0.0, bitrate_mbps) * 1000000.0);

        printTargetDecision(target);

        return 0;

    }



    if (argc >= 2 && std::string(argv[1]) == "--probe-file") {

        std::string media_path;

        bool output_json = false;



        for (int i = 2; i < argc; ++i) {

            const std::string arg = argv[i];

            if (arg == "--json") {

                output_json = true;

                continue;

            }

            if (media_path.empty()) {

                media_path = arg;

                continue;

            }

            printUsage(argv[0]);

            return 1;

        }



        if (media_path.empty()) {

            printUsage(argv[0]);

            return 1;

        }



        const ProbeReport report = collectFileProbeReport(media_path);

        if (output_json) {

            printFileProbeJsonReport(report);

        } else {

            printFileProbeTextReport(report);

        }

        return report.exit_code;

    }



    if (argc >= 2 && std::string(argv[1]) == "--subtitle-sync-check") {

        if (argc != 3) {

            printUsage(argv[0]);

            return 1;

        }

        return runSubtitleSyncCheck(argv[2]) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--subtitle-style-check") {

        if (argc != 3) {

            printUsage(argv[0]);

            return 1;

        }

        return runSubtitleStyleCheck(argv[2]) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--embedded-subtitle-check") {

        if (argc != 3) {

            printUsage(argv[0]);

            return 1;

        }

        return diagnostics::runEmbeddedSubtitleCheck(argv[2]) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--bitmap-subtitle-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int stream_index = -1;
        if (argc == 4 && !tryParseInt(argv[3], stream_index)) {

            printUsage(argv[0]);

            return 1;

        }

        return runBitmapSubtitleCheck(argv[2], stream_index) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--bitmap-subtitle-stress-check") {

        if (argc != 2) {

            printUsage(argv[0]);

            return 1;

        }

        return runBitmapSubtitleStressCheck() ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--embedded-subtitle-list") {

        if (argc != 3) {

            printUsage(argv[0]);

            return 1;

        }

        return diagnostics::runEmbeddedSubtitleListCheck(argv[2]) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--embedded-subtitle-select-check") {

        if (argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int stream_index = -1;
        if (!tryParseInt(argv[3], stream_index)) {

            printUsage(argv[0]);

            return 1;

        }

        return diagnostics::runEmbeddedSubtitleSelectCheck(argv[2], stream_index) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--embedded-subtitle-policy-check") {

        if (argc < 3 || argc > 6) {

            printUsage(argv[0]);

            return 1;

        }

        subtitle::EmbeddedSubtitleSelectionPolicy policy{};
        if (argc >= 4 && !parsePreferredSubtitleLanguages(argv[3], policy.preferred_languages)) {

            printUsage(argv[0]);

            return 1;

        }
        if (argc >= 5 && !parseEmbeddedSubtitleForcedPolicy(argv[4], policy.forced_policy)) {

            printUsage(argv[0]);

            return 1;

        }
        if (argc >= 6 && !parseEmbeddedSubtitleSdhPolicy(argv[5], policy.sdh_policy)) {

            printUsage(argv[0]);

            return 1;

        }

        return runEmbeddedSubtitlePolicyCheck(argv[2], policy) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--subtitle-ownership-check") {

        if (argc != 3) {

            printUsage(argv[0]);

            return 1;

        }

        return runSubtitleOwnershipCheck(argv[2]) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--attachment-font-check") {

        if (argc != 3) {

            printUsage(argv[0]);

            return 1;

        }

        return runAttachmentFontCheck(argv[2]) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--directwrite-font-collection-check") {

        if (argc != 3) {

            printUsage(argv[0]);

            return 1;

        }

        return runDirectWriteFontCollectionCheck(argv[2]) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--playlist-flow-check") {

        if (argc < 3) {

            printUsage(argv[0]);

            return 1;

        }

        std::vector<std::string> media_inputs;

        media_inputs.reserve(static_cast<size_t>(argc - 2));

        for (int i = 2; i < argc; ++i) {

            media_inputs.push_back(argv[i]);

        }

        return runPlaylistFlowCheck(media_inputs) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--settings-persistence-check") {

        if (argc > 3) {

            printUsage(argv[0]);

            return 1;

        }

        const std::string override_path = (argc == 3) ? argv[2] : std::string{};

        return runSettingsPersistenceCheck(override_path) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--renderer-fallback-check") {

        if (argc != 3) {

            printUsage(argv[0]);

            return 1;

        }

        return runRendererFallbackCheck(argv[2]) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--windows-backend-session-check") {

        if (argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        runWindowsBackendSessionCheckAndExit(argv[2], argv[3]);

    }



    if (argc >= 2 && std::string(argv[1]) == "--windows-backend-check") {

        if (argc != 3) {

            printUsage(argv[0]);

            return 1;

        }

        return runWindowsBackendPlaybackCheck(argv[0], argv[2]) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--chapter-nav-check") {

        if (argc != 3) {

            printUsage(argv[0]);

            return 1;

        }

        return runChapterNavigationCheck(argv[2]) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--ab-repeat-check") {

        if (argc != 3) {

            printUsage(argv[0]);

            return 1;

        }

        return runABRepeatCheck(argv[2]) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--frame-step-check") {

        if (argc != 3) {

            printUsage(argv[0]);

            return 1;

        }

        return runFrameStepCheck(argv[2]) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--delay-adjust-check") {

        if (argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        return runDelayAdjustCheck(argv[2], argv[3]) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--numeric-seek-check") {

        if (argc != 3) {

            printUsage(argv[0]);

            return 1;

        }

        return runNumericSeekCheck(argv[2]) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--seek-burst-serial-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int seek_count = 6;

        if (argc == 4 && !tryParseInt(argv[3], seek_count)) {

            printUsage(argv[0]);

            return 1;

        }

        return runSeekBurstSerialCheck(argv[2], seek_count) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--paused-seek-serial-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int seek_count = 4;

        if (argc == 4 && !tryParseInt(argv[3], seek_count)) {

            printUsage(argv[0]);

            return 1;

        }

        return runPausedSeekSerialCheck(argv[2], seek_count) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--close-reopen-serial-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 900;

        if (argc == 4 && !tryParseInt(argv[3], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return runCloseReopenSerialCheck(argv[2], sample_ms) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--serial-failsession-regression-check") {

        if (argc < 3 || argc > 6) {

            printUsage(argv[0]);

            return 1;

        }

        int seek_count = 6;
        int paused_seek_count = 4;
        int sample_ms = 900;

        if (argc >= 4 && !tryParseInt(argv[3], seek_count)) {

            printUsage(argv[0]);

            return 1;

        }

        if (argc >= 5 && !tryParseInt(argv[4], paused_seek_count)) {

            printUsage(argv[0]);

            return 1;

        }

        if (argc >= 6 && !tryParseInt(argv[5], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return runSerialFailSessionRegressionCheck(argv[2], seek_count, paused_seek_count, sample_ms) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--forced-failsession-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 1500;

        if (argc == 4 && !tryParseInt(argv[3], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return runForcedFailSessionCheck(argv[2], sample_ms) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--device-lost-check") {

        int sample_ms = 4000;
        if ((argc != 3 && argc != 4) || (argc == 4 && !tryParseInt(argv[3], sample_ms))) {

            printUsage(argv[0]);

            return 1;

        }

        return runDeviceLostCheck(argv[2], sample_ms) ? 0 : 2;

    }


    if (argc >= 2 && std::string(argv[1]) == "--d3d11-diagnostics") {

        if (argc != 2) {

            printUsage(argv[0]);

            return 1;

        }

        return runD3D11Diagnostics() ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--d3d11-hdr-output-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 1200;

        if (argc == 4 && !tryParseInt(argv[3], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return runD3D11HdrOutputCheck(argv[2], sample_ms) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--opengl-diagnostics") {

        if (argc != 2) {

            printUsage(argv[0]);

            return 1;

        }

        return runOpenGLDiagnostics() ? 0 : 2;

    }
    if (argc >= 2 && std::string(argv[1]) == "--vulkan-diagnostics") {

        if (argc != 2) {

            printUsage(argv[0]);

            return 1;

        }

        return runVulkanDiagnostics() ? 0 : 2;

    }
    if (argc >= 2 && std::string(argv[1]) == "--opengl-output-color-check") {

        if (argc != 4 && argc != 5) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 1200;

        if (argc == 5 && !tryParseInt(argv[4], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return runOpenGLOutputColorCheck(argv[2], argv[3], sample_ms) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--opengl-output-color-icc-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 1200;

        if (argc == 4 && !tryParseInt(argv[3], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return runOpenGLOutputColorIccCheck(argv[2], sample_ms) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--performance-log-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 1500;

        if (argc == 4 && !tryParseInt(argv[3], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return runPerformanceLogCheck(argv[2], sample_ms) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--interaction-freeze-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 1800;

        if (argc == 4 && !tryParseInt(argv[3], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return runInteractionFreezeCheck(argv[2], sample_ms) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--linux-software-audio-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 1800;

        if (argc == 4 && !tryParseInt(argv[3], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return runLinuxSoftwareAudioCheck(argv[2], sample_ms) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--linux-opengl-playback-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 1800;

        if (argc == 4 && !tryParseInt(argv[3], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return runLinuxOpenGLPlaybackCheck(argv[2], sample_ms) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--linux-opengl-fallback-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 1800;

        if (argc == 4 && !tryParseInt(argv[3], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return runLinuxOpenGLFallbackCheck(argv[2], sample_ms) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--linux-vaapi-fallback-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 1800;

        if (argc == 4 && !tryParseInt(argv[3], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return runLinuxVaapiFallbackCheck(argv[2], sample_ms) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--libass-shaping-check") {

        if (argc != 3) {

            printUsage(argv[0]);

            return 1;

        }

        return diagnostics::runLibassShapingCheck(argv[2]) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--embedded-subtitle-live-packet-check") {

        if (argc != 3 && argc != 4 && argc != 5) {

            printUsage(argv[0]);

            return 1;

        }

        int stream_index = -1;
        int max_packets = 120;
        if (argc >= 4 && !tryParseInt(argv[3], stream_index)) {

            printUsage(argv[0]);

            return 1;

        }
        if (argc == 5 && !tryParseInt(argv[4], max_packets)) {

            printUsage(argv[0]);

            return 1;

        }

        return runEmbeddedSubtitleLivePacketCheck(argv[2], stream_index, max_packets) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--linux-audio-backend-smoke") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 1800;

        if (argc == 4 && !tryParseInt(argv[3], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return runLinuxAudioBackendSmoke(argv[2], sample_ms) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--core-playback-behavior-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 1800;

        if (argc == 4 && !tryParseInt(argv[3], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return runCorePlaybackBehaviorCheck(argv[2], sample_ms) ? 0 : 2;

    }

    if (argc >= 2 && std::string(argv[1]) == "--ui-interaction-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 1800;

        if (argc == 4 && !tryParseInt(argv[3], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return runUiInteractionCheck(argv[2], sample_ms) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--software-video-decode-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 2000;

        if (argc == 4 && !tryParseInt(argv[3], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        runSoftwareVideoDecodeCheckAndExit(argv[2], sample_ms);

    }

    if (argc >= 2 && std::string(argv[1]) == "--software-video-send-probe") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int send_timeout_ms = 1500;

        if (argc == 4 && !tryParseInt(argv[3], send_timeout_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        runSoftwareVideoSendProbeAndExit(argv[2], send_timeout_ms);

    }

    if (argc >= 2 && std::string(argv[1]) == "--1080p60-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 5000;

        if (argc == 4 && !tryParseInt(argv[3], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return run1080p60Check(argv[2], sample_ms) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--4k-playback-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 2000;

        if (argc == 4 && !tryParseInt(argv[3], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return run4kPlaybackCheck(argv[0], argv[2], sample_ms) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--high-bitrate-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 3000;

        if (argc == 4 && !tryParseInt(argv[3], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return runHighBitrateCheck(argv[2], sample_ms) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--long-playback-check") {

        if (argc != 3 && argc != 4) {

            printUsage(argv[0]);

            return 1;

        }

        int sample_ms = 10000;

        if (argc == 4 && !tryParseInt(argv[3], sample_ms)) {

            printUsage(argv[0]);

            return 1;

        }

        return runLongPlaybackCheck(argv[2], sample_ms) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--plugin-check") {

        if (argc > 3) {

            printUsage(argv[0]);

            return 1;

        }

        const std::string plugin_input = (argc == 3) ? argv[2] : std::string{};

        return runPluginCheck(argv[0], plugin_input) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--streaming-buffer-check") {

        if (argc != 3 && argc != 4 && argc != 5) {

            printUsage(argv[0]);

            return 1;

        }

        int segment_limit = 3;

        int target_buffer_bytes = 256;

        if (argc >= 4 && !tryParseInt(argv[3], segment_limit)) {

            printUsage(argv[0]);

            return 1;

        }

        if (argc == 5 && !tryParseInt(argv[4], target_buffer_bytes)) {

            printUsage(argv[0]);

            return 1;

        }

        return runStreamingBufferCheck(argv[2], segment_limit, target_buffer_bytes) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--adaptive-bitrate-check") {

        if (argc != 4 && argc != 5 && argc != 6) {

            printUsage(argv[0]);

            return 1;

        }

        int segment_limit = 2;

        int target_buffer_bytes = 256;

        if (argc >= 5 && !tryParseInt(argv[4], segment_limit)) {

            printUsage(argv[0]);

            return 1;

        }

        if (argc == 6 && !tryParseInt(argv[5], target_buffer_bytes)) {

            printUsage(argv[0]);

            return 1;

        }

        return runAdaptiveBitrateCheck(argv[2], argv[3], segment_limit, target_buffer_bytes) ? 0 : 2;

    }



    if (argc >= 2 && std::string(argv[1]) == "--screenshot-check") {

        if (argc != 3) {

            printUsage(argv[0]);

            return 1;

        }

        return diagnostics::runScreenshotCheck(argv[2]) ? 0 : 2;

    }

    

    PlaybackCliArgs cli_args;

    std::string cli_error;

    if (!parsePlaybackCliArgs(argc, argv, cli_args, cli_error)) {

        std::cerr << "Argument error: " << cli_error << std::endl;

        printUsage(argv[0]);

        return 1;

    }

    return vp::app::runPlaybackApplication(argc, argv, cli_args);
}
