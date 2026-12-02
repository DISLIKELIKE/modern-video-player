#pragma once

#include <string>

namespace vp::diagnostics {

// Linux-only playback checks; on other platforms each reports platform_ok=false and returns false.
bool runLinuxSoftwareAudioCheck(const std::string& media_file, int sample_ms = 1800);
bool runLinuxOpenGLPlaybackCheck(const std::string& media_file, int sample_ms = 1800);
bool runLinuxOpenGLFallbackCheck(const std::string& media_file, int sample_ms = 1800);
bool runLinuxVaapiFallbackCheck(const std::string& media_file, int sample_ms = 1800);
bool runLinuxAudioBackendSmoke(const std::string& media_file, int sample_ms = 1800);

}  // namespace vp::diagnostics
