#pragma once

#include <string>

namespace vp::diagnostics {

// Saves known preferences to an INI (empty path = temp file), reloads them and compares every field.
bool runSettingsPersistenceCheck(const std::string& settings_path_override);

}  // namespace vp::diagnostics
