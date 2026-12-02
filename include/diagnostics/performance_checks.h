#pragma once

#include <string>

namespace vp::diagnostics {

bool runPerformanceLogCheck(const std::string& media_file, int sample_ms = 1500);
bool run1080p60Check(const std::string& media_file, int sample_ms = 5000);
bool run4kPlaybackCheck(const std::string& program_path, const std::string& media_file, int sample_ms = 2000);
bool runHighBitrateCheck(const std::string& media_file, int sample_ms = 3000);
bool runLongPlaybackCheck(const std::string& media_file, int sample_ms = 10000);

}  // namespace vp::diagnostics
