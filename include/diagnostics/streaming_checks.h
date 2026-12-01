#pragma once

#include <string>

namespace vp::diagnostics {

bool runStreamingBufferCheck(const std::string& playlist_url, int segment_limit = 3, int target_buffer_bytes = 256);
bool runAdaptiveBitrateCheck(const std::string& manifest_url,
                             const std::string& bandwidth_samples_csv,
                             int segment_limit = 2,
                             int target_buffer_bytes = 256);

}  // namespace vp::diagnostics
