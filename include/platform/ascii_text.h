#pragma once

#include <algorithm>
#include <cctype>
#include <string>

namespace vp::platform {

// Byte-wise ASCII lowercase; non-ASCII bytes are left unchanged in the "C" locale.
inline std::string toLowerAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

}  // namespace vp::platform
