#pragma once

#include <string>

namespace vp::diagnostics {

// Both checks flush stdio and terminate the process with 0 (PASS) or 2 (FAIL).
[[noreturn]] void runSoftwareVideoDecodeCheckAndExit(const std::string& media_file, int sample_ms = 2000);
[[noreturn]] void runSoftwareVideoSendProbeAndExit(const std::string& media_file, int send_timeout_ms = 1500);

}  // namespace vp::diagnostics
