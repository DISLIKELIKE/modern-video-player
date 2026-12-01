#include "diagnostics/diagnostic_support.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <limits>
#include <sstream>
#include <thread>
#include <utility>

extern "C" {
#include <libavutil/error.h>
#include <libavutil/log.h>
}

namespace vp::diagnostics {

std::string toLower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

std::string extensionFromPath(const std::string& path) {
    std::filesystem::path fs_path(path);
    std::string ext = fs_path.extension().string();
    if (!ext.empty() && ext.front() == '.') {
        ext.erase(ext.begin());
    }
    return toLower(ext);
}

std::string joinTopN(const std::vector<std::string>& values, size_t limit) {
    std::ostringstream oss;
    const size_t count = std::min(limit, values.size());
    for (size_t i = 0; i < count; ++i) {
        if (i > 0) {
            oss << ", ";
        }
        oss << values[i];
    }
    if (values.size() > limit) {
        oss << ", ...";
    }
    return oss.str();
}

std::string avErrorToString(int error_code) {
    if (error_code == std::numeric_limits<int>::min()) {
        return "not-set";
    }
    char buffer[AV_ERROR_MAX_STRING_SIZE] = {};
    if (av_strerror(error_code, buffer, sizeof(buffer)) == 0) {
        return std::string(buffer);
    }
    return "unknown";
}

bool startsWithInsensitive(const std::string& value, const std::string& prefix) {
    if (value.size() < prefix.size()) {
        return false;
    }
    return toLower(value.substr(0, prefix.size())) == toLower(prefix);
}

bool containsString(const std::vector<std::string>& values, const std::string& expected) {
    return std::find(values.begin(), values.end(), expected) != values.end();
}

bool equalsIgnoreCase(std::string lhs, std::string rhs) {
    return toLower(std::move(lhs)) == toLower(std::move(rhs));
}

bool tryParseInt(const char* text, int& value) {
    if (!text) {
        return false;
    }
    char* end = nullptr;
    const long parsed = std::strtol(text, &end, 10);
    if (end == text || *end != '\0') {
        return false;
    }
    value = static_cast<int>(parsed);
    return true;
}

bool tryParseDouble(const char* text, double& value) {
    if (!text) {
        return false;
    }
    char* end = nullptr;
    const double parsed = std::strtod(text, &end);
    if (end == text || *end != '\0') {
        return false;
    }
    value = parsed;
    return true;
}

std::string jsonEscape(const std::string& input) {
    std::ostringstream escaped;
    for (char ch : input) {
        switch (ch) {
            case '"': escaped << "\\\""; break;
            case '\\': escaped << "\\\\"; break;
            case '\b': escaped << "\\b"; break;
            case '\f': escaped << "\\f"; break;
            case '\n': escaped << "\\n"; break;
            case '\r': escaped << "\\r"; break;
            case '\t': escaped << "\\t"; break;
            default:
                if (static_cast<unsigned char>(ch) < 0x20) {
                    escaped << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                            << static_cast<int>(static_cast<unsigned char>(ch)) << std::dec;
                } else {
                    escaped << ch;
                }
                break;
        }
    }
    return escaped.str();
}

const char* clockSourceName(core::ClockSource source) {
    switch (source) {
    case core::ClockSource::Audio:
        return "Audio";
    case core::ClockSource::Video:
        return "Video";
    case core::ClockSource::System:
        return "System";
    default:
        return "Unknown";
    }
}

const char* endedReasonName(core::EndedReason reason) {
    switch (reason) {
    case core::EndedReason::None:
        return "None";
    case core::EndedReason::Eof:
        return "Eof";
    default:
        return "Unknown";
    }
}

const char* schedulerClockPolicyName(core::SchedulerClockPolicy policy) {
    switch (policy) {
    case core::SchedulerClockPolicy::UseClockSource:
        return "UseClockSource";
    case core::SchedulerClockPolicy::AudioMaster:
        return "AudioMaster";
    case core::SchedulerClockPolicy::VideoMaster:
        return "VideoMaster";
    case core::SchedulerClockPolicy::SystemMonotonic:
        return "SystemMonotonic";
    default:
        return "Unknown";
    }
}

const char* schedulerAudioMasterPolicyName(core::SchedulerAudioMasterPolicy policy) {
    switch (policy) {
    case core::SchedulerAudioMasterPolicy::Disabled:
        return "Disabled";
    case core::SchedulerAudioMasterPolicy::SoftWhenAudioReady:
        return "SoftWhenAudioReady";
    case core::SchedulerAudioMasterPolicy::RequireBufferedAudio:
        return "RequireBufferedAudio";
    default:
        return "Unknown";
    }
}

const char* schedulerEndedPolicyName(core::SchedulerEndedPolicy policy) {
    switch (policy) {
    case core::SchedulerEndedPolicy::StopOutput:
        return "StopOutput";
    case core::SchedulerEndedPolicy::HoldLastFrame:
        return "HoldLastFrame";
    case core::SchedulerEndedPolicy::HoldLastFrameNoClockSync:
        return "HoldLastFrameNoClockSync";
    default:
        return "Unknown";
    }
}

uint64_t counterDelta(uint64_t after, uint64_t before) {
    return after >= before ? (after - before) : 0;
}

uint64_t staleDropTotal(const core::DiagnosticsSnapshot& diag) {
    return diag.stale_video_packets_dropped +
           diag.stale_audio_packets_dropped +
           diag.stale_video_frames_dropped +
           diag.stale_audio_frames_dropped +
           diag.stale_audio_submit_frames_dropped +
           diag.stale_render_frames_dropped +
           diag.stale_paused_render_frames_dropped;
}

uint64_t illegalTransitionTotal(const core::DiagnosticsSnapshot& diag) {
    return diag.illegal_session_transitions +
           diag.illegal_run_transitions +
           diag.illegal_pipeline_transitions;
}

bool pumpPlayerForDuration(VideoPlayer& player,
                           std::chrono::milliseconds duration,
                           uint64_t* pump_iterations) {
    bool entered_playback_loop = false;
    uint64_t iterations = 0;
    const auto deadline = std::chrono::steady_clock::now() + duration;
    while (std::chrono::steady_clock::now() < deadline &&
           (player.isPlaying() || player.isPaused())) {
        entered_playback_loop = true;
        player.pumpEvents();
        ++iterations;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (pump_iterations) {
        *pump_iterations = iterations;
    }
    return entered_playback_loop;
}

ScopedAvLogLevel::ScopedAvLogLevel(int level) : previous_level_(av_log_get_level()) {
    av_log_set_level(level);
}

ScopedAvLogLevel::~ScopedAvLogLevel() {
    av_log_set_level(previous_level_);
}

ScopedEnvOverride::ScopedEnvOverride(const char* key, const std::string& value) : key_(key ? key : "") {
    if (key_.empty()) {
        return;
    }
    const std::string previous = get(key_.c_str());
    if (!previous.empty()) {
        had_previous_ = true;
        previous_value_ = previous;
    }
    set(value);
}

ScopedEnvOverride::~ScopedEnvOverride() {
    if (key_.empty()) {
        return;
    }
    if (had_previous_) {
        set(previous_value_);
    } else {
        clear();
    }
}

std::string ScopedEnvOverride::get(const char* key) const {
    if (!key || key[0] == '\0') {
        return {};
    }
#if defined(_WIN32)
    char* value = nullptr;
    size_t len = 0;
    if (_dupenv_s(&value, &len, key) != 0 || !value) {
        return {};
    }
    std::string result(value);
    std::free(value);
    return result;
#else
    const char* value = std::getenv(key);
    return value ? std::string(value) : std::string{};
#endif
}

void ScopedEnvOverride::set(const std::string& value) {
#if defined(_WIN32)
    _putenv_s(key_.c_str(), value.c_str());
#else
    setenv(key_.c_str(), value.c_str(), 1);
#endif
}

void ScopedEnvOverride::clear() {
#if defined(_WIN32)
    _putenv_s(key_.c_str(), "");
#else
    unsetenv(key_.c_str());
#endif
}

}  // namespace vp::diagnostics
