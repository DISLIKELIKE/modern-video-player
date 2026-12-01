#pragma once

#include <cstdint>
#include <string>

namespace vp::diagnostics {

// Static single-file probe: container, primary streams and playback recommendation.
struct ProbeReport {
    std::string path;
    std::string open = "FAIL";
    std::string overall = "FAIL";
    std::string container_ext;
    std::string container_status = "FAIL";
    int video_stream = -1;
    std::string video_codec = "none";
    std::string video_status = "FAIL";
    int audio_stream = -1;
    std::string audio_codec = "none";
    std::string audio_status = "FAIL";
    int width = 0;
    int height = 0;
    double fps = 0.0;
    int audio_channels = 0;
    double duration = 0.0;
    bool realtime = false;
    bool recommend_hw = false;
    bool recommend_d3d11 = false;
    std::string reason = "probe not executed";
    int exit_code = 3;
};

ProbeReport collectFileProbeReport(const std::string& path);
int64_t collectFormatBitrateBitsPerSecond(const std::string& path);
void printFileProbeTextReport(const ProbeReport& report);
void printFileProbeJsonReport(const ProbeReport& report);

}  // namespace vp::diagnostics
