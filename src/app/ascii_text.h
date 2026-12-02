#pragma once

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>

// Private helpers for the app layer; kept separate so mvp_app does not depend on diagnostics.
namespace vp::app::detail {

inline std::string toLowerAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

// Whole-string base-10 parse; same semantics as diagnostics::tryParseInt (no range clamp).
inline bool parseIntStrict(const char* text, int& value) {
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

}  // namespace vp::app::detail
