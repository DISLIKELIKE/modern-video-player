#include "platform/scoped_env_override.h"

#include <cstdlib>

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

}  // namespace vp::platform
