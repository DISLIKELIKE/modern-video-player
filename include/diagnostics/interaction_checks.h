#pragma once

#include <string>

namespace vp::diagnostics {

// Checks that drive the player through injected SDL input or explicit playback commands.
bool runInteractionFreezeCheck(const std::string& media_file, int sample_ms = 1800);
bool runCorePlaybackBehaviorCheck(const std::string& media_file, int sample_ms = 1800);
bool runUiInteractionCheck(const std::string& media_file, int sample_ms = 1800);

}  // namespace vp::diagnostics
