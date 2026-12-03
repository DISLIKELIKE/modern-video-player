#include "platform/env.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace vp::platform {

std::optional<std::string> readEnvVar(const char* key) {
    if (!key || key[0] == '\0') {
        return std::nullopt;
    }
#if defined(_WIN32)
    char* value = nullptr;
    size_t length = 0;
    if (_dupenv_s(&value, &length, key) != 0 || !value) {
        return std::nullopt;
    }
    std::string copy(value);
    std::free(value);
    return copy;
#else
    const char* value = std::getenv(key);
    if (!value) {
        return std::nullopt;
    }
    return std::string(value);
#endif
}

bool envFlagEnabled(const char* key) {
    const std::optional<std::string> value = readEnvVar(key);
    if (!value) {
        return false;
    }
    std::string normalized = *value;
    std::transform(normalized.begin(), normalized.end(), normalized.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    normalized.erase(
        std::remove_if(normalized.begin(), normalized.end(), [](unsigned char ch) { return std::isspace(ch) != 0; }),
        normalized.end());
    return normalized == "1" || normalized == "true" || normalized == "yes" || normalized == "on";
}

}  // namespace vp::platform
