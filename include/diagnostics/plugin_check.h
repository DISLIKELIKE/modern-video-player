#pragma once

#include <string>

namespace vp::diagnostics {

// plugin_input may be a plugin file or directory; empty means "<exe dir>/plugins".
bool runPluginCheck(const char* program_name, const std::string& plugin_input = std::string{});

}  // namespace vp::diagnostics
