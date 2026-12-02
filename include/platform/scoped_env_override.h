#pragma once

#include <string>

namespace vp::platform {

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

}  // namespace vp::platform
