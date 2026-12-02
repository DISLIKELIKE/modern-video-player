#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace vp::diagnostics {

bool runPlaylistFlowCheck(const std::vector<std::string>& media_inputs, size_t required_items = 5);

bool runChapterNavigationCheck(const std::string& media_file);
bool runABRepeatCheck(const std::string& media_file);
bool runFrameStepCheck(const std::string& media_file);
bool runDelayAdjustCheck(const std::string& media_file, const std::string& subtitle_file);
bool runNumericSeekCheck(const std::string& media_file);

}  // namespace vp::diagnostics
