#pragma once

#include <optional>
#include <string>

namespace vp::platform {

// Returns nullopt when the key is empty or the variable is not set.
std::optional<std::string> readEnvVar(const char* key);

// True for 1/true/yes/on (case-insensitive, whitespace ignored).
bool envFlagEnabled(const char* key);

}  // namespace vp::platform
