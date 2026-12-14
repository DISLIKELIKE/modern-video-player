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

void printVersion() {
    std::cout << vp::build::kProductName << ' ' << vp::build::kVersion << std::endl;
}

namespace {

// Each entry is printed as "       <program_name><suffix>".
constexpr const char* kPlaybackUsageForms[] = {
    " [media_files...] --subtitle <subtitle.(srt|ass|ssa)>",
    " [media_files...] --subtitle-track <stream_index>",
    " [media_files...] --subtitle-language <lang[,lang2...]|none>",
    " [media_files...] --subtitle-forced <auto|prefer|avoid|only> --subtitle-sdh <auto|prefer|avoid|only>",
    " [media_files...] --opengl-hdr-output-mode <auto|off|force>",
    " [media_files...] --d3d11-hdr-output-mode <auto|off|force>",
    " [media_files...] --opengl-3dlut <cube_lut_file>",
    " [media_files...] --opengl-icc-profile <icc_profile_file>",
    " [media_files...] --opengl-auto-icc",
    " <playlist.m3u8>",
    " --capabilities",
};

constexpr const char* kCheckUsageForms[] = {
    " --probe-file <media_file> [--json]",
    " --subtitle-sync-check <subtitle.(srt|ass|ssa)>",
    " --subtitle-style-check <subtitle.(srt|ass|ssa)>",
    " --embedded-subtitle-check <media_file>",
    " --bitmap-subtitle-check <media_file> [stream_index]",
    " --bitmap-subtitle-stress-check",
    " --embedded-subtitle-list <media_file>",
    " --embedded-subtitle-select-check <media_file> <stream_index>",
    " --embedded-subtitle-policy-check <media_file> [lang_list] [forced_policy] [sdh_policy]",
    " --subtitle-ownership-check <media_file>",
    " --attachment-font-check <media_file>",
    " --directwrite-font-collection-check <media_file>",
    " --playlist-flow-check <media1> <media2> <media3> <media4> <media5> [more...]",
    " --settings-persistence-check [settings_file]",
    " --renderer-fallback-check <media_file>",
    " --windows-backend-check <media_file>",
    " --chapter-nav-check <media_file>",
    " --ab-repeat-check <media_file>",
    " --frame-step-check <media_file>",
    " --delay-adjust-check <media_file> <subtitle.(srt|ass|ssa)>",
    " --numeric-seek-check <media_file>",
    " --seek-burst-serial-check <media_file> [seek_count]",
    " --paused-seek-serial-check <media_file> [seek_count]",
    " --close-reopen-serial-check <media_file> [sample_ms]",
    " --serial-failsession-regression-check <media_file> [seek_count] [paused_seek_count] [sample_ms]",
    " --forced-failsession-check <media_file> [sample_ms]",
    " --device-lost-check <media_file> [sample_ms]",
    " --d3d11-diagnostics",
    " --d3d11-hdr-output-check <media_file> [sample_ms]",
    " --opengl-diagnostics",
    " --vulkan-diagnostics",
    " --opengl-output-color-check <media_file> <cube_lut_file> [sample_ms]",
    " --opengl-output-color-icc-check <media_file> [sample_ms]",
    " --version",
    " --performance-log-check <media_file> [sample_ms]",
    " --interaction-freeze-check <media_file> [sample_ms]",
    " --linux-software-audio-check <media_file> [sample_ms]",
    " --linux-opengl-playback-check <media_file> [sample_ms]",
    " --linux-opengl-fallback-check <media_file> [sample_ms]",
    " --linux-vaapi-fallback-check <media_file> [sample_ms]",
    " --libass-shaping-check <subtitle.(ass|ssa)>",
    " --embedded-subtitle-live-packet-check <media_file> [stream_index] [max_packets]",
    " --linux-audio-backend-smoke <media_file> [sample_ms]",
    " --core-playback-behavior-check <media_file> [sample_ms]",
    " --ui-interaction-check <media_file> [sample_ms]",
    " --software-video-decode-check <media_file> [sample_ms]",
    " --software-video-send-probe <media_file> [send_timeout_ms]",
    " --1080p60-check <media_file> [sample_ms]",
    " --4k-playback-check <media_file> [sample_ms]",
    " --high-bitrate-check <media_file> [sample_ms]",
    " --long-playback-check <media_file> [sample_ms]",
    " --plugin-check [plugin_dir_or_file]",
    " --streaming-buffer-check <playlist_url> [segment_limit] [target_buffer_bytes]",
    " --adaptive-bitrate-check <manifest_url> <bandwidth_samples_csv> [segment_limit] [target_buffer_bytes]",
    " --screenshot-check <media_file>",
    " --evaluate-target <width> <height> <fps> <audio_channels> <video_bitrate_mbps>",
};

constexpr const char* kControlLines[] = {
    "  SPACE - Play/Pause",
    "  ENTER/F or ALT+ENTER - Toggle Fullscreen",
    "  ESC - Exit Fullscreen (or Quit when windowed)",
    "  Q - Quit",
    "  LEFT/RIGHT - Seek -/+5s",
    "  CTRL+LEFT/CTRL+RIGHT - Seek -/+30s",
    "  PAGEUP/PAGEDOWN - Previous/Next media in playlist",
    "  HOME/END - Previous/Next chapter",
    "  A/B/C - Set A point / Set B point / Clear A-B repeat",
    "  S - Save screenshot",
    "  , / . - Step backward / forward one frame when paused",
    "  J / K - Subtitle delay -/+100ms",
    "  CTRL+J / CTRL+K - Audio delay -/+100ms",
    "  1..9 - Jump to 10%..90% of media",
    "  [/ ] / R - Speed down/up/reset",
    "  V - Toggle subtitles on/off",
    "  M - Mute/Unmute",
    "  Mouse drag progress bar - Seek",
    "  Mouse drag volume bar - Volume",
    "  +/- or Up/Down - Adjust volume",
    "  Custom hotkeys: config/player_settings.ini (hotkey.*)",
    "  Renderer preference: config/player_settings.ini (renderer.preferred_backend)",
    "  Restore defaults: set hotkey.restore_defaults=true then restart",
};

template <size_t N>
void printUsageForms(const char* program_name, const char* const (&forms)[N]) {
    for (const char* form : forms) {
        std::cout << "       " << program_name << form << std::endl;
    }
}

}  // namespace

/// 打印 CLI 用法、验证命令和播放器交互快捷键说明。
void printUsage(const char* program_name) {
    std::cout << vp::build::kProductName << ' ' << vp::build::kVersion << std::endl;
    std::cout << std::endl;
    std::cout << "Usage: " << program_name << " [video_file] [more_video_files...]" << std::endl;
    printUsageForms(program_name, kPlaybackUsageForms);
    std::cout << "Launch without media to open an idle window, then drag files into it to play." << std::endl;
    printUsageForms(program_name, kCheckUsageForms);
    std::cout << std::endl;
    std::cout << "Controls:" << std::endl;
    for (const char* line : kControlLines) {
        std::cout << line << std::endl;
    }
    std::cout << std::endl;
}

namespace {

int usageError(char* argv[]) {
    printUsage(argv[0]);
    return 1;
}

int exitCodeFor(bool ok) {
    return ok ? 0 : 2;
}

// Keeps the caller's default when argv[index] is absent.
bool parseOptionalInt(int argc, char* argv[], int index, int& value) {
    return argc <= index || tryParseInt(argv[index], value);
}

template <bool (*Check)()>
int runNoArgCommand(int argc, char* argv[]) {
    if (argc != 2) {
        return usageError(argv);
    }
    return exitCodeFor(Check());
}

template <bool (*Check)(const std::string&)>
int runFileCommand(int argc, char* argv[]) {
    if (argc != 3) {
        return usageError(argv);
    }
    return exitCodeFor(Check(argv[2]));
}

// <file> [int]
template <bool (*Check)(const std::string&, int), int DefaultValue>
int runFileIntCommand(int argc, char* argv[]) {
    if (argc != 3 && argc != 4) {
        return usageError(argv);
    }
    int value = DefaultValue;
    if (!parseOptionalInt(argc, argv, 3, value)) {
        return usageError(argv);
    }
    return exitCodeFor(Check(argv[2], value));
}

int runVersionCommand(int, char*[]) {
    printVersion();
    return 0;
}

int runCapabilitiesCommand(int, char*[]) {
    printCapabilityMatrix();
    return 0;
}

int runEvaluateTargetCommand(int argc, char* argv[]) {
    if (argc < 7) {
        return usageError(argv);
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
        return usageError(argv);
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

int runProbeFileCommand(int argc, char* argv[]) {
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
        return usageError(argv);
    }

    if (media_path.empty()) {
        return usageError(argv);
    }

    const ProbeReport report = collectFileProbeReport(media_path);
    if (output_json) {
        printFileProbeJsonReport(report);
    } else {
        printFileProbeTextReport(report);
    }
    return report.exit_code;
}

int runEmbeddedSubtitleSelectCommand(int argc, char* argv[]) {
    if (argc != 4) {
        return usageError(argv);
    }
    int stream_index = -1;
    if (!tryParseInt(argv[3], stream_index)) {
        return usageError(argv);
    }
    return exitCodeFor(diagnostics::runEmbeddedSubtitleSelectCheck(argv[2], stream_index));
}

int runEmbeddedSubtitlePolicyCommand(int argc, char* argv[]) {
    if (argc < 3 || argc > 6) {
        return usageError(argv);
    }
    subtitle::EmbeddedSubtitleSelectionPolicy policy{};
    if (argc >= 4 && !parsePreferredSubtitleLanguages(argv[3], policy.preferred_languages)) {
        return usageError(argv);
    }
    if (argc >= 5 && !parseEmbeddedSubtitleForcedPolicy(argv[4], policy.forced_policy)) {
        return usageError(argv);
    }
    if (argc >= 6 && !parseEmbeddedSubtitleSdhPolicy(argv[5], policy.sdh_policy)) {
        return usageError(argv);
    }
    return exitCodeFor(runEmbeddedSubtitlePolicyCheck(argv[2], policy));
}

int runPlaylistFlowCommand(int argc, char* argv[]) {
    if (argc < 3) {
        return usageError(argv);
    }
    std::vector<std::string> media_inputs;
    media_inputs.reserve(static_cast<size_t>(argc - 2));
    for (int i = 2; i < argc; ++i) {
        media_inputs.push_back(argv[i]);
    }
    return exitCodeFor(runPlaylistFlowCheck(media_inputs));
}

int runSettingsPersistenceCommand(int argc, char* argv[]) {
    if (argc > 3) {
        return usageError(argv);
    }
    const std::string override_path = (argc == 3) ? argv[2] : std::string{};
    return exitCodeFor(runSettingsPersistenceCheck(override_path));
}

int runWindowsBackendSessionCommand(int argc, char* argv[]) {
    if (argc != 4) {
        return usageError(argv);
    }
    runWindowsBackendSessionCheckAndExit(argv[2], argv[3]);
}

int runWindowsBackendCommand(int argc, char* argv[]) {
    if (argc != 3) {
        return usageError(argv);
    }
    return exitCodeFor(runWindowsBackendPlaybackCheck(argv[0], argv[2]));
}

int runDelayAdjustCommand(int argc, char* argv[]) {
    if (argc != 4) {
        return usageError(argv);
    }
    return exitCodeFor(runDelayAdjustCheck(argv[2], argv[3]));
}

int runSerialFailSessionRegressionCommand(int argc, char* argv[]) {
    if (argc < 3 || argc > 6) {
        return usageError(argv);
    }
    int seek_count = 6;
    int paused_seek_count = 4;
    int sample_ms = 900;
    if (!parseOptionalInt(argc, argv, 3, seek_count) ||
        !parseOptionalInt(argc, argv, 4, paused_seek_count) ||
        !parseOptionalInt(argc, argv, 5, sample_ms)) {
        return usageError(argv);
    }
    return exitCodeFor(runSerialFailSessionRegressionCheck(argv[2], seek_count, paused_seek_count, sample_ms));
}

int runOpenGLOutputColorCommand(int argc, char* argv[]) {
    if (argc != 4 && argc != 5) {
        return usageError(argv);
    }
    int sample_ms = 1200;
    if (!parseOptionalInt(argc, argv, 4, sample_ms)) {
        return usageError(argv);
    }
    return exitCodeFor(runOpenGLOutputColorCheck(argv[2], argv[3], sample_ms));
}

int runEmbeddedSubtitleLivePacketCommand(int argc, char* argv[]) {
    if (argc != 3 && argc != 4 && argc != 5) {
        return usageError(argv);
    }
    int stream_index = -1;
    int max_packets = 120;
    if (!parseOptionalInt(argc, argv, 3, stream_index) ||
        !parseOptionalInt(argc, argv, 4, max_packets)) {
        return usageError(argv);
    }
    return exitCodeFor(runEmbeddedSubtitleLivePacketCheck(argv[2], stream_index, max_packets));
}

int runSoftwareVideoDecodeCommand(int argc, char* argv[]) {
    if (argc != 3 && argc != 4) {
        return usageError(argv);
    }
    int sample_ms = 2000;
    if (!parseOptionalInt(argc, argv, 3, sample_ms)) {
        return usageError(argv);
    }
    runSoftwareVideoDecodeCheckAndExit(argv[2], sample_ms);
}

int runSoftwareVideoSendProbeCommand(int argc, char* argv[]) {
    if (argc != 3 && argc != 4) {
        return usageError(argv);
    }
    int send_timeout_ms = 1500;
    if (!parseOptionalInt(argc, argv, 3, send_timeout_ms)) {
        return usageError(argv);
    }
    runSoftwareVideoSendProbeAndExit(argv[2], send_timeout_ms);
}

int run4kPlaybackCommand(int argc, char* argv[]) {
    if (argc != 3 && argc != 4) {
        return usageError(argv);
    }
    int sample_ms = 2000;
    if (!parseOptionalInt(argc, argv, 3, sample_ms)) {
        return usageError(argv);
    }
    return exitCodeFor(run4kPlaybackCheck(argv[0], argv[2], sample_ms));
}

int runPluginCommand(int argc, char* argv[]) {
    if (argc > 3) {
        return usageError(argv);
    }
    const std::string plugin_input = (argc == 3) ? argv[2] : std::string{};
    return exitCodeFor(runPluginCheck(argv[0], plugin_input));
}

int runStreamingBufferCommand(int argc, char* argv[]) {
    if (argc != 3 && argc != 4 && argc != 5) {
        return usageError(argv);
    }
    int segment_limit = 3;
    int target_buffer_bytes = 256;
    if (!parseOptionalInt(argc, argv, 3, segment_limit) ||
        !parseOptionalInt(argc, argv, 4, target_buffer_bytes)) {
        return usageError(argv);
    }
    return exitCodeFor(runStreamingBufferCheck(argv[2], segment_limit, target_buffer_bytes));
}

int runAdaptiveBitrateCommand(int argc, char* argv[]) {
    if (argc != 4 && argc != 5 && argc != 6) {
        return usageError(argv);
    }
    int segment_limit = 2;
    int target_buffer_bytes = 256;
    if (!parseOptionalInt(argc, argv, 4, segment_limit) ||
        !parseOptionalInt(argc, argv, 5, target_buffer_bytes)) {
        return usageError(argv);
    }
    return exitCodeFor(runAdaptiveBitrateCheck(argv[2], argv[3], segment_limit, target_buffer_bytes));
}

struct CliCommand {
    const char* name;
    int (*run)(int argc, char* argv[]);
};

const CliCommand kCliCommands[] = {
    {"--version", runVersionCommand},
    {"--capabilities", runCapabilitiesCommand},
    {"--evaluate-target", runEvaluateTargetCommand},
    {"--probe-file", runProbeFileCommand},
    {"--subtitle-sync-check", runFileCommand<runSubtitleSyncCheck>},
    {"--subtitle-style-check", runFileCommand<runSubtitleStyleCheck>},
    {"--embedded-subtitle-check", runFileCommand<diagnostics::runEmbeddedSubtitleCheck>},
    {"--bitmap-subtitle-check", runFileIntCommand<runBitmapSubtitleCheck, -1>},
    {"--bitmap-subtitle-stress-check", runNoArgCommand<runBitmapSubtitleStressCheck>},
    {"--embedded-subtitle-list", runFileCommand<diagnostics::runEmbeddedSubtitleListCheck>},
    {"--embedded-subtitle-select-check", runEmbeddedSubtitleSelectCommand},
    {"--embedded-subtitle-policy-check", runEmbeddedSubtitlePolicyCommand},
    {"--subtitle-ownership-check", runFileCommand<runSubtitleOwnershipCheck>},
    {"--attachment-font-check", runFileCommand<runAttachmentFontCheck>},
    {"--directwrite-font-collection-check", runFileCommand<runDirectWriteFontCollectionCheck>},
    {"--playlist-flow-check", runPlaylistFlowCommand},
    {"--settings-persistence-check", runSettingsPersistenceCommand},
    {"--renderer-fallback-check", runFileCommand<runRendererFallbackCheck>},
    {"--windows-backend-session-check", runWindowsBackendSessionCommand},
    {"--windows-backend-check", runWindowsBackendCommand},
    {"--chapter-nav-check", runFileCommand<runChapterNavigationCheck>},
    {"--ab-repeat-check", runFileCommand<runABRepeatCheck>},
    {"--frame-step-check", runFileCommand<runFrameStepCheck>},
    {"--delay-adjust-check", runDelayAdjustCommand},
    {"--numeric-seek-check", runFileCommand<runNumericSeekCheck>},
    {"--seek-burst-serial-check", runFileIntCommand<runSeekBurstSerialCheck, 6>},
    {"--paused-seek-serial-check", runFileIntCommand<runPausedSeekSerialCheck, 4>},
    {"--close-reopen-serial-check", runFileIntCommand<runCloseReopenSerialCheck, 900>},
    {"--serial-failsession-regression-check", runSerialFailSessionRegressionCommand},
    {"--forced-failsession-check", runFileIntCommand<runForcedFailSessionCheck, 1500>},
    {"--device-lost-check", runFileIntCommand<runDeviceLostCheck, 4000>},
    {"--d3d11-diagnostics", runNoArgCommand<runD3D11Diagnostics>},
    {"--d3d11-hdr-output-check", runFileIntCommand<runD3D11HdrOutputCheck, 1200>},
    {"--opengl-diagnostics", runNoArgCommand<runOpenGLDiagnostics>},
    {"--vulkan-diagnostics", runNoArgCommand<runVulkanDiagnostics>},
    {"--opengl-output-color-check", runOpenGLOutputColorCommand},
    {"--opengl-output-color-icc-check", runFileIntCommand<runOpenGLOutputColorIccCheck, 1200>},
    {"--performance-log-check", runFileIntCommand<runPerformanceLogCheck, 1500>},
    {"--interaction-freeze-check", runFileIntCommand<runInteractionFreezeCheck, 1800>},
    {"--linux-software-audio-check", runFileIntCommand<runLinuxSoftwareAudioCheck, 1800>},
    {"--linux-opengl-playback-check", runFileIntCommand<runLinuxOpenGLPlaybackCheck, 1800>},
    {"--linux-opengl-fallback-check", runFileIntCommand<runLinuxOpenGLFallbackCheck, 1800>},
    {"--linux-vaapi-fallback-check", runFileIntCommand<runLinuxVaapiFallbackCheck, 1800>},
    {"--libass-shaping-check", runFileCommand<diagnostics::runLibassShapingCheck>},
    {"--embedded-subtitle-live-packet-check", runEmbeddedSubtitleLivePacketCommand},
    {"--linux-audio-backend-smoke", runFileIntCommand<runLinuxAudioBackendSmoke, 1800>},
    {"--core-playback-behavior-check", runFileIntCommand<runCorePlaybackBehaviorCheck, 1800>},
    {"--ui-interaction-check", runFileIntCommand<runUiInteractionCheck, 1800>},
    {"--software-video-decode-check", runSoftwareVideoDecodeCommand},
    {"--software-video-send-probe", runSoftwareVideoSendProbeCommand},
    {"--1080p60-check", runFileIntCommand<run1080p60Check, 5000>},
    {"--4k-playback-check", run4kPlaybackCommand},
    {"--high-bitrate-check", runFileIntCommand<runHighBitrateCheck, 3000>},
    {"--long-playback-check", runFileIntCommand<runLongPlaybackCheck, 10000>},
    {"--plugin-check", runPluginCommand},
    {"--streaming-buffer-check", runStreamingBufferCommand},
    {"--adaptive-bitrate-check", runAdaptiveBitrateCommand},
    {"--screenshot-check", runFileCommand<diagnostics::runScreenshotCheck>},
};

}  // namespace

/// 程序主入口；分发 CLI 检查命令或进入正常播放模式。
int main(int argc, char* argv[]) {
    if (argc >= 2) {
        const std::string command = argv[1];
        for (const CliCommand& entry : kCliCommands) {
            if (command == entry.name) {
                return entry.run(argc, argv);
            }
        }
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
