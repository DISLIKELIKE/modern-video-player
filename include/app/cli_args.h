#pragma once

#include <string>
#include <vector>

#include "subtitle/embedded_subtitle_loader.h"

namespace vp::app {

// Playback-mode CLI arguments: media inputs plus subtitle and output-color overrides.
struct PlaybackCliArgs {
    std::vector<std::string> media_inputs;
    std::string subtitle_file;
    int preferred_embedded_subtitle_stream_index{-1};
    bool has_preferred_embedded_subtitle_stream_index{false};
    std::vector<std::string> preferred_subtitle_languages;
    bool has_preferred_subtitle_languages{false};
    subtitle::EmbeddedSubtitleForcedPolicy subtitle_forced_policy{subtitle::EmbeddedSubtitleForcedPolicy::Auto};
    bool has_subtitle_forced_policy{false};
    subtitle::EmbeddedSubtitleSdhPolicy subtitle_sdh_policy{subtitle::EmbeddedSubtitleSdhPolicy::Auto};
    bool has_subtitle_sdh_policy{false};
    std::string opengl_hdr_output_mode;
    bool has_opengl_hdr_output_mode{false};
    std::string d3d11_hdr_output_mode;
    bool has_d3d11_hdr_output_mode{false};
    std::string opengl_3dlut_file;
    std::string opengl_icc_profile_file;
    bool enable_opengl_auto_icc{false};
};

// Returns false with a one-line English error on duplicate, missing, invalid or unknown options.
bool parsePlaybackCliArgs(int argc, char* argv[], PlaybackCliArgs& out, std::string& error);

}  // namespace vp::app
