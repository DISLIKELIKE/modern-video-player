#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "video_player.h"

namespace vp::diagnostics {

std::string toLower(std::string value);
std::string extensionFromPath(const std::string& path);
std::string joinTopN(const std::vector<std::string>& values, size_t limit = 16);
std::string avErrorToString(int error_code);
bool startsWithInsensitive(const std::string& value, const std::string& prefix);
bool containsString(const std::vector<std::string>& values, const std::string& expected);
bool equalsIgnoreCase(std::string lhs, std::string rhs);
bool tryParseInt(const char* text, int& value);
bool tryParseDouble(const char* text, double& value);
std::string jsonEscape(const std::string& input);

const char* clockSourceName(core::ClockSource source);
const char* endedReasonName(core::EndedReason reason);
const char* schedulerClockPolicyName(core::SchedulerClockPolicy policy);
const char* schedulerAudioMasterPolicyName(core::SchedulerAudioMasterPolicy policy);
const char* schedulerEndedPolicyName(core::SchedulerEndedPolicy policy);

uint64_t counterDelta(uint64_t after, uint64_t before);
uint64_t staleDropTotal(const core::DiagnosticsSnapshot& diag);
uint64_t illegalTransitionTotal(const core::DiagnosticsSnapshot& diag);

bool pumpPlayerForDuration(VideoPlayer& player,
                           std::chrono::milliseconds duration,
                           uint64_t* pump_iterations = nullptr);

// Restores the previous FFmpeg log level on scope exit.
class ScopedAvLogLevel {
public:
    explicit ScopedAvLogLevel(int level);
    ~ScopedAvLogLevel();
    ScopedAvLogLevel(const ScopedAvLogLevel&) = delete;
    ScopedAvLogLevel& operator=(const ScopedAvLogLevel&) = delete;

private:
    int previous_level_;
};

// Sets an environment variable for the current scope and restores (or clears) it on exit.
class ScopedEnvOverride {
public:
    ScopedEnvOverride(const char* key, const std::string& value);
    ~ScopedEnvOverride();
    ScopedEnvOverride(const ScopedEnvOverride&) = delete;
    ScopedEnvOverride& operator=(const ScopedEnvOverride&) = delete;

private:
    std::string get(const char* key) const;
    void set(const std::string& value);
    void clear();

    std::string key_;
    std::string previous_value_;
    bool had_previous_{false};
};

}  // namespace vp::diagnostics
