#pragma once

#include <string>

namespace vp::diagnostics {

// Timeline-serial, stale-drop and fail-session regression checks around seek, reopen and forced failure.
bool runSeekBurstSerialCheck(const std::string& media_file, int seek_count = 6);
bool runPausedSeekSerialCheck(const std::string& media_file, int seek_count = 4);
bool runCloseReopenSerialCheck(const std::string& media_file, int sample_ms = 900);
bool runSerialFailSessionRegressionCheck(const std::string& media_file,
                                         int seek_burst_count = 6,
                                         int paused_seek_count = 4,
                                         int close_reopen_sample_ms = 900);
bool runForcedFailSessionCheck(const std::string& media_file, int sample_ms = 1500);

}  // namespace vp::diagnostics
