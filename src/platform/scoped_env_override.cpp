#include "platform/scoped_env_override.h"

#include <cstdlib>

#include "platform/env.h"

namespace vp::platform {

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
    return readEnvVar(key).value_or(std::string{});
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

}  // namespace vp::platform
