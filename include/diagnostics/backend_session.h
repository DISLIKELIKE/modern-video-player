#pragma once

#include <string>

namespace vp::diagnostics {

// Result of one Windows backend session ("hard" or "soft" decode mode) run in a child process.
struct BackendSessionResult {
    bool open_ok{false};
    bool entered_playback_loop{false};
    std::string renderer_backend{"None"};
    std::string decoder_backend{"Unknown"};
    bool mode_ok{false};
    int exit_code{3};
    bool parsed{false};
};

// Re-launches program_path with --windows-backend-session-check and parses its report.
BackendSessionResult runBackendSessionSubprocess(const std::string& program_path,
                                                 const std::string& media_file,
                                                 const std::string& mode);

// Child-process side of the session check; terminates the process with the result code.
[[noreturn]] void runWindowsBackendSessionCheckAndExit(const std::string& media_file, const std::string& mode);

bool runWindowsBackendPlaybackCheck(const std::string& program_path, const std::string& media_file);

}  // namespace vp::diagnostics
