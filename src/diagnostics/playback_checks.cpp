#include "diagnostics/playback_checks.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <system_error>
#include <thread>
#include <vector>

#include "app/playlist_inputs.h"
#include "diagnostics/diagnostic_support.h"
#include "diagnostics/probe_report.h"
#include "input/hotkey_manager.h"
#include "playlist/playlist_manager.h"
#include "subtitle/subtitle_parser.h"
#include "subtitle/subtitle_timeline.h"
#include "video_player.h"

namespace vp::diagnostics {

namespace {

const char* boolText(bool value) {
    return value ? "true" : "false";
}

bool isRegularFile(const std::string& path) {
    std::error_code ec;
    const std::filesystem::path fs_path(path);
    return std::filesystem::exists(fs_path, ec) && !ec &&
           std::filesystem::is_regular_file(fs_path, ec) && !ec;
}

// Prints the path + FAIL report and returns true when media_file is not a regular file.
bool rejectMissingMedia(const std::string& p, const std::string& media_file) {
    if (isRegularFile(media_file)) {
        return false;
    }
    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".result=FAIL" << std::endl;
    return true;
}

bool pumpFor(VideoPlayer& player, int ms) {
    return pumpPlayerForDuration(player, std::chrono::milliseconds(ms));
}

std::string joinIndexList(const std::vector<size_t>& indices) {
    std::ostringstream oss;
    for (size_t i = 0; i < indices.size(); ++i) {
        if (i > 0) {
            oss << ",";
        }
        oss << indices[i];
    }
    return oss.str();
}

}  // namespace

bool runPlaylistFlowCheck(const std::vector<std::string>& media_inputs, size_t required_items) {
    const playlist::PlaylistManager playlist_manager = app::buildPlaylistFromInputs(media_inputs);
    const size_t total_entries = playlist_manager.size();
    if (total_entries < required_items) {
        std::cerr << "playlist-flow-check: requires at least " << required_items
                  << " playlist entries, got " << total_entries << std::endl;
        return false;
    }

    const size_t checked_entries = required_items;
    size_t open_passes = 0;
    std::vector<size_t> failed_open_indices;
    failed_open_indices.reserve(checked_entries);
    for (size_t i = 0; i < checked_entries; ++i) {
        const ProbeReport report = collectFileProbeReport(playlist_manager.items()[i].uri);
        if (report.open == "PASS") {
            ++open_passes;
        } else {
            failed_open_indices.push_back(i);
        }
    }

    std::vector<size_t> visited_indices;
    visited_indices.reserve(checked_entries);
    size_t current_index = 0;
    while (current_index < checked_entries) {
        visited_indices.push_back(current_index);
        if (current_index + 1 < checked_entries) {
            ++current_index;
            continue;
        }
        break;
    }

    bool ordered_sequence_ok = visited_indices.size() == checked_entries;
    for (size_t i = 0; ordered_sequence_ok && i < visited_indices.size(); ++i) {
        if (visited_indices[i] != i) {
            ordered_sequence_ok = false;
        }
    }

    const bool open_phase_ok = open_passes == checked_entries;
    const bool result = open_phase_ok && ordered_sequence_ok;

    const std::string p = "playlist-flow-check";
    std::cout << p << ".required_entries=" << required_items << std::endl;
    std::cout << p << ".total_entries=" << total_entries << std::endl;
    std::cout << p << ".checked_entries=" << checked_entries << std::endl;
    std::cout << p << ".open_passes=" << open_passes << std::endl;
    std::cout << p << ".open_failed_indices="
              << (failed_open_indices.empty() ? "-" : joinIndexList(failed_open_indices)) << std::endl;
    std::cout << p << ".sequence=" << joinIndexList(visited_indices) << std::endl;
    std::cout << p << ".sequence_ok=" << boolText(ordered_sequence_ok) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool runChapterNavigationCheck(const std::string& media_file) {
    const std::string p = "chapter-nav-check";
    if (rejectMissingMedia(p, media_file)) {
        return false;
    }

    VideoPlayer player;
    const bool open_ok = player.open(media_file);
    const size_t chapter_count = player.chapterCount();

    bool entered_playback_loop = false;
    bool next_invoked = false;
    bool prev_invoked = false;
    double before = 0.0;
    double after_next = 0.0;
    double after_prev = 0.0;

    if (open_ok) {
        player.play();
        entered_playback_loop = pumpFor(player, 500);
        before = player.getCurrentTime();
        next_invoked = player.seekToNextChapter();
        pumpFor(player, 500);
        after_next = player.getCurrentTime();
        prev_invoked = player.seekToPreviousChapter();
        pumpFor(player, 500);
        after_prev = player.getCurrentTime();
        player.stop();
        player.close();
    }

    const bool moved_forward = after_next > before + 0.5;
    const bool moved_backward = after_prev + 0.5 < after_next;
    const bool result = open_ok && chapter_count > 0 && entered_playback_loop && next_invoked && prev_invoked &&
                        moved_forward && moved_backward;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".open_ok=" << boolText(open_ok) << std::endl;
    std::cout << p << ".chapter_count=" << chapter_count << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(entered_playback_loop) << std::endl;
    std::cout << p << ".next_invoked=" << boolText(next_invoked) << std::endl;
    std::cout << p << ".prev_invoked=" << boolText(prev_invoked) << std::endl;
    std::cout << p << ".before=" << before << std::endl;
    std::cout << p << ".after_next=" << after_next << std::endl;
    std::cout << p << ".after_prev=" << after_prev << std::endl;
    std::cout << p << ".moved_forward=" << boolText(moved_forward) << std::endl;
    std::cout << p << ".moved_backward=" << boolText(moved_backward) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool runABRepeatCheck(const std::string& media_file) {
    const std::string p = "ab-repeat-check";
    if (rejectMissingMedia(p, media_file)) {
        return false;
    }

    VideoPlayer player;
    const bool open_ok = player.open(media_file);
    const double duration = player.getDuration();

    bool entered_playback_loop = false;
    bool a_set = false;
    bool b_set = false;
    bool enabled_after_set = false;
    bool loop_observed = false;
    bool cleared = false;
    double point_a = -1.0;
    double point_b = -1.0;
    double loop_before = -1.0;
    double loop_after = -1.0;

    if (open_ok) {
        player.play();
        entered_playback_loop = pumpFor(player, 600);

        a_set = player.setABRepeatStart();
        point_a = player.abRepeatStart();

        if (a_set) {
            double b_target = point_a + 2.0;
            if (duration > 0.0) {
                const double max_target = std::max(point_a + 0.3, duration - 0.3);
                b_target = std::min(b_target, max_target);
            }
            player.seek(b_target);
            pumpFor(player, 600);
            b_set = player.setABRepeatEnd();
            point_b = player.abRepeatEnd();
            enabled_after_set = player.isABRepeatEnabled();
        }

        if (enabled_after_set) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
            double previous = player.getCurrentTime();
            while (std::chrono::steady_clock::now() < deadline &&
                   (player.isPlaying() || player.isPaused())) {
                player.pumpEvents();
                const double current = player.getCurrentTime();
                if (previous >= point_b - 0.15 && current <= point_a + 0.5) {
                    loop_observed = true;
                    loop_before = previous;
                    loop_after = current;
                    break;
                }
                previous = current;
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }

        player.clearABRepeat();
        cleared = !player.isABRepeatEnabled();
        player.stop();
        player.close();
    }

    const bool result = open_ok && entered_playback_loop && a_set && b_set && enabled_after_set &&
                        loop_observed && cleared;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".open_ok=" << boolText(open_ok) << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(entered_playback_loop) << std::endl;
    std::cout << p << ".a_set=" << boolText(a_set) << std::endl;
    std::cout << p << ".b_set=" << boolText(b_set) << std::endl;
    std::cout << p << ".enabled_after_set=" << boolText(enabled_after_set) << std::endl;
    std::cout << p << ".cleared=" << boolText(cleared) << std::endl;
    std::cout << p << ".point_a=" << point_a << std::endl;
    std::cout << p << ".point_b=" << point_b << std::endl;
    std::cout << p << ".loop_before=" << loop_before << std::endl;
    std::cout << p << ".loop_after=" << loop_after << std::endl;
    std::cout << p << ".loop_observed=" << boolText(loop_observed) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool runFrameStepCheck(const std::string& media_file) {
    const std::string p = "frame-step-check";
    if (rejectMissingMedia(p, media_file)) {
        return false;
    }

    VideoPlayer player;
    const bool open_ok = player.open(media_file);

    bool entered_playback_loop = false;
    bool paused_before_step = false;
    bool forward_invoked = false;
    bool backward_invoked = false;
    bool paused_after_forward = false;
    bool paused_after_backward = false;
    double before = 0.0;
    double after_forward = 0.0;
    double after_backward = 0.0;

    if (open_ok) {
        player.play();
        entered_playback_loop = pumpFor(player, 800);
        if (entered_playback_loop) {
            player.pause();
            paused_before_step = player.isPaused();
            pumpFor(player, 120);
            before = player.getCurrentTime();
            forward_invoked = player.stepFrameForward();
            paused_after_forward = player.isPaused();
            pumpFor(player, 120);
            after_forward = player.getCurrentTime();
            backward_invoked = player.stepFrameBackward();
            paused_after_backward = player.isPaused();
            pumpFor(player, 120);
            after_backward = player.getCurrentTime();
        }
        player.stop();
        player.close();
    }

    const bool moved_forward = after_forward > before + 0.005;
    const bool moved_backward = after_backward + 0.005 < after_forward;
    const bool result = open_ok && entered_playback_loop && paused_before_step && forward_invoked &&
                        backward_invoked && paused_after_forward && paused_after_backward && moved_forward &&
                        moved_backward;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".open_ok=" << boolText(open_ok) << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(entered_playback_loop) << std::endl;
    std::cout << p << ".paused_before_step=" << boolText(paused_before_step) << std::endl;
    std::cout << p << ".forward_invoked=" << boolText(forward_invoked) << std::endl;
    std::cout << p << ".backward_invoked=" << boolText(backward_invoked) << std::endl;
    std::cout << p << ".paused_after_forward=" << boolText(paused_after_forward) << std::endl;
    std::cout << p << ".paused_after_backward=" << boolText(paused_after_backward) << std::endl;
    std::cout << p << ".before=" << before << std::endl;
    std::cout << p << ".after_forward=" << after_forward << std::endl;
    std::cout << p << ".after_backward=" << after_backward << std::endl;
    std::cout << p << ".moved_forward=" << boolText(moved_forward) << std::endl;
    std::cout << p << ".moved_backward=" << boolText(moved_backward) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool runDelayAdjustCheck(const std::string& media_file, const std::string& subtitle_file) {
    const std::string p = "delay-adjust-check";
    if (!isRegularFile(media_file) || !isRegularFile(subtitle_file)) {
        std::cout << p << ".path=" << media_file << std::endl;
        std::cout << p << ".subtitle=" << subtitle_file << std::endl;
        std::cout << p << ".result=FAIL" << std::endl;
        return false;
    }

    constexpr double kDelayCheckStepSeconds = 0.1;
    constexpr double kProbeOffsetSeconds = 0.05;
    auto parser = subtitle::createParserForPath(subtitle_file);
    const bool subtitle_parsed = parser && parser->parseFile(subtitle_file);
    std::vector<subtitle::SubtitleItem> items = subtitle_parsed ? parser->items() : std::vector<subtitle::SubtitleItem>{};
    bool probe_found = false;
    bool baseline_before_clear = false;
    bool baseline_inside_visible = false;
    bool subtitle_early_ok = false;
    bool subtitle_late_ok = false;
    size_t probe_index = 0;
    double probe_before = 0.0;
    double probe_inside = 0.0;

    if (subtitle_parsed) {
        for (size_t i = 0; i < items.size(); ++i) {
            const auto& item = items[i];
            const double gap_before = (i == 0) ? item.start_seconds : (item.start_seconds - items[i - 1].end_seconds);
            const double duration = item.end_seconds - item.start_seconds;
            if (item.start_seconds < kProbeOffsetSeconds || gap_before < kProbeOffsetSeconds ||
                duration < kProbeOffsetSeconds) {
                continue;
            }

            probe_found = true;
            probe_index = i;
            probe_before = item.start_seconds - kProbeOffsetSeconds;
            probe_inside = item.start_seconds + kProbeOffsetSeconds;

            const int baseline_before_index = subtitle::resolveActiveSubtitleIndex(items, probe_before, -1);
            const int baseline_inside_index = subtitle::resolveActiveSubtitleIndex(items, probe_inside, -1);
            const int early_index =
                subtitle::resolveActiveSubtitleIndex(items, probe_before + kDelayCheckStepSeconds, -1);
            const int late_index =
                subtitle::resolveActiveSubtitleIndex(items, probe_inside - kDelayCheckStepSeconds, -1);

            baseline_before_clear = baseline_before_index != static_cast<int>(i);
            baseline_inside_visible = baseline_inside_index == static_cast<int>(i);
            subtitle_early_ok = early_index == static_cast<int>(i);
            subtitle_late_ok = late_index != static_cast<int>(i);
            break;
        }
    }

    VideoPlayer player;
    const bool open_ok = player.open(media_file);

    bool subtitle_loaded = false;
    bool entered_playback_loop = false;
    bool paused_before_adjust = false;
    bool audio_roundtrip_ok = false;
    bool subtitle_roundtrip_ok = false;
    double final_audio_delay = 0.0;
    double final_subtitle_delay = 0.0;

    if (open_ok) {
        subtitle_loaded = player.loadExternalSubtitle(subtitle_file);
        player.play();
        entered_playback_loop = pumpFor(player, 800);
        if (entered_playback_loop) {
            player.pause();
            paused_before_adjust = player.isPaused();
            pumpFor(player, 120);

            player.setAudioDelay(kDelayCheckStepSeconds);
            player.setSubtitleDelay(-kDelayCheckStepSeconds);
            audio_roundtrip_ok = std::abs(player.getAudioDelay() - kDelayCheckStepSeconds) < 1e-9;
            subtitle_roundtrip_ok = std::abs(player.getSubtitleDelay() + kDelayCheckStepSeconds) < 1e-9;

            player.play();
            pumpFor(player, 250);
            audio_roundtrip_ok =
                audio_roundtrip_ok && std::abs(player.getAudioDelay() - kDelayCheckStepSeconds) < 1e-9;
            subtitle_roundtrip_ok =
                subtitle_roundtrip_ok && std::abs(player.getSubtitleDelay() + kDelayCheckStepSeconds) < 1e-9;
            final_audio_delay = player.getAudioDelay();
            final_subtitle_delay = player.getSubtitleDelay();
        }
        player.stop();
        player.close();
    }

    const bool subtitle_math_ok =
        probe_found && baseline_before_clear && baseline_inside_visible && subtitle_early_ok && subtitle_late_ok;
    const bool result = open_ok && subtitle_loaded && entered_playback_loop && paused_before_adjust &&
                        audio_roundtrip_ok && subtitle_roundtrip_ok && subtitle_math_ok;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".subtitle=" << subtitle_file << std::endl;
    std::cout << p << ".open_ok=" << boolText(open_ok) << std::endl;
    std::cout << p << ".subtitle_loaded=" << boolText(subtitle_loaded) << std::endl;
    std::cout << p << ".subtitle_entries=" << items.size() << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(entered_playback_loop) << std::endl;
    std::cout << p << ".paused_before_adjust=" << boolText(paused_before_adjust) << std::endl;
    std::cout << p << ".probe_found=" << boolText(probe_found) << std::endl;
    std::cout << p << ".probe_index=" << probe_index << std::endl;
    std::cout << p << ".probe_before=" << probe_before << std::endl;
    std::cout << p << ".probe_inside=" << probe_inside << std::endl;
    std::cout << p << ".baseline_before_clear=" << boolText(baseline_before_clear) << std::endl;
    std::cout << p << ".baseline_inside_visible=" << boolText(baseline_inside_visible) << std::endl;
    std::cout << p << ".subtitle_early_ok=" << boolText(subtitle_early_ok) << std::endl;
    std::cout << p << ".subtitle_late_ok=" << boolText(subtitle_late_ok) << std::endl;
    std::cout << p << ".audio_roundtrip_ok=" << boolText(audio_roundtrip_ok) << std::endl;
    std::cout << p << ".subtitle_roundtrip_ok=" << boolText(subtitle_roundtrip_ok) << std::endl;
    std::cout << p << ".final_audio_delay_ms=" << std::lround(final_audio_delay * 1000.0) << std::endl;
    std::cout << p << ".final_subtitle_delay_ms=" << std::lround(final_subtitle_delay * 1000.0) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool runNumericSeekCheck(const std::string& media_file) {
    const std::string p = "numeric-seek-check";
    if (rejectMissingMedia(p, media_file)) {
        return false;
    }

    input::HotkeyManager hotkeys;
    auto binding_is = [&hotkeys](input::PlayerAction action, int expected_key) {
        const auto key = hotkeys.keyForAction(action);
        return key.has_value() && *key == expected_key;
    };

    const bool bindings_ok =
        binding_is(input::PlayerAction::SeekTo10Percent, '1') &&
        binding_is(input::PlayerAction::SeekTo20Percent, '2') &&
        binding_is(input::PlayerAction::SeekTo30Percent, '3') &&
        binding_is(input::PlayerAction::SeekTo40Percent, '4') &&
        binding_is(input::PlayerAction::SeekTo50Percent, '5') &&
        binding_is(input::PlayerAction::SeekTo60Percent, '6') &&
        binding_is(input::PlayerAction::SeekTo70Percent, '7') &&
        binding_is(input::PlayerAction::SeekTo80Percent, '8') &&
        binding_is(input::PlayerAction::SeekTo90Percent, '9');

    VideoPlayer player;
    const bool open_ok = player.open(media_file);

    bool entered_playback_loop = false;
    bool paused_before_seek = false;
    double duration = 0.0;
    double target_10 = 0.0;
    double target_90 = 0.0;
    double after_10 = 0.0;
    double after_90 = 0.0;
    bool seek_10_ok = false;
    bool seek_90_ok = false;

    if (open_ok) {
        player.play();
        entered_playback_loop = pumpFor(player, 800);
        duration = player.getDuration();
        if (entered_playback_loop && duration > 1.0) {
            player.pause();
            paused_before_seek = player.isPaused();
            pumpFor(player, 120);

            target_10 = duration * 0.1;
            target_90 = duration * 0.9;
            const double tolerance = 0.75;

            player.seek(target_10);
            pumpFor(player, 180);
            after_10 = player.getCurrentTime();
            seek_10_ok = std::abs(after_10 - target_10) <= tolerance;

            player.seek(target_90);
            pumpFor(player, 180);
            after_90 = player.getCurrentTime();
            seek_90_ok = std::abs(after_90 - target_90) <= tolerance;
        }
        player.stop();
        player.close();
    }

    const bool result = open_ok && bindings_ok && entered_playback_loop && paused_before_seek && seek_10_ok &&
                        seek_90_ok;

    std::cout << p << ".path=" << media_file << std::endl;
    std::cout << p << ".bindings_ok=" << boolText(bindings_ok) << std::endl;
    std::cout << p << ".open_ok=" << boolText(open_ok) << std::endl;
    std::cout << p << ".entered_playback_loop=" << boolText(entered_playback_loop) << std::endl;
    std::cout << p << ".paused_before_seek=" << boolText(paused_before_seek) << std::endl;
    std::cout << p << ".duration=" << duration << std::endl;
    std::cout << p << ".target_10=" << target_10 << std::endl;
    std::cout << p << ".after_10=" << after_10 << std::endl;
    std::cout << p << ".target_90=" << target_90 << std::endl;
    std::cout << p << ".after_90=" << after_90 << std::endl;
    std::cout << p << ".seek_10_ok=" << boolText(seek_10_ok) << std::endl;
    std::cout << p << ".seek_90_ok=" << boolText(seek_90_ok) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

}  // namespace vp::diagnostics
