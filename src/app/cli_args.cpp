#include "app/cli_args.h"

#include <utility>

#include "app/subtitle_policy_text.h"
#include "ascii_text.h"

namespace vp::app {

namespace {

bool isHdrOutputMode(const std::string& mode) {
    return mode == "auto" || mode == "off" || mode == "force";
}

}  // namespace

bool parsePlaybackCliArgs(int argc, char* argv[], PlaybackCliArgs& out, std::string& error) {
    out = PlaybackCliArgs{};
    error.clear();

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];

        // Every option rejects repeats before checking its value, in that order.
        const auto reject_duplicate = [&](bool already_set) {
            if (already_set) {
                error = "duplicate " + arg + " option";
            }
            return already_set;
        };
        const auto take_value = [&](const char* missing_what) -> const char* {
            if (i + 1 >= argc) {
                error = std::string("missing ") + missing_what + " after " + arg;
                return nullptr;
            }
            return argv[++i];
        };

        if (arg == "--subtitle") {
            if (reject_duplicate(!out.subtitle_file.empty())) {
                return false;
            }
            const char* value = take_value("subtitle file path");
            if (!value) {
                return false;
            }
            out.subtitle_file = value;
            continue;
        }

        if (arg == "--subtitle-track") {
            if (reject_duplicate(out.has_preferred_embedded_subtitle_stream_index)) {
                return false;
            }
            const char* value = take_value("stream index");
            if (!value) {
                return false;
            }
            int stream_index = -1;
            if (!detail::parseIntStrict(value, stream_index)) {
                error = "invalid stream index for --subtitle-track";
                return false;
            }
            out.preferred_embedded_subtitle_stream_index = stream_index;
            out.has_preferred_embedded_subtitle_stream_index = true;
            continue;
        }

        if (arg == "--subtitle-language") {
            if (reject_duplicate(out.has_preferred_subtitle_languages)) {
                return false;
            }
            const char* value = take_value("language list");
            if (!value) {
                return false;
            }
            std::vector<std::string> languages;
            if (!parsePreferredSubtitleLanguages(value, languages)) {
                error = "invalid language list for --subtitle-language (example: zh,zh-cn,en)";
                return false;
            }
            out.preferred_subtitle_languages = std::move(languages);
            out.has_preferred_subtitle_languages = true;
            continue;
        }

        if (arg == "--subtitle-forced") {
            if (reject_duplicate(out.has_subtitle_forced_policy)) {
                return false;
            }
            const char* value = take_value("policy");
            if (!value) {
                return false;
            }
            subtitle::EmbeddedSubtitleForcedPolicy policy = subtitle::EmbeddedSubtitleForcedPolicy::Auto;
            if (!parseEmbeddedSubtitleForcedPolicy(value, policy)) {
                error = "invalid policy for --subtitle-forced (expected auto|prefer|avoid|only)";
                return false;
            }
            out.subtitle_forced_policy = policy;
            out.has_subtitle_forced_policy = true;
            continue;
        }

        if (arg == "--subtitle-sdh") {
            if (reject_duplicate(out.has_subtitle_sdh_policy)) {
                return false;
            }
            const char* value = take_value("policy");
            if (!value) {
                return false;
            }
            subtitle::EmbeddedSubtitleSdhPolicy policy = subtitle::EmbeddedSubtitleSdhPolicy::Auto;
            if (!parseEmbeddedSubtitleSdhPolicy(value, policy)) {
                error = "invalid policy for --subtitle-sdh (expected auto|prefer|avoid|only)";
                return false;
            }
            out.subtitle_sdh_policy = policy;
            out.has_subtitle_sdh_policy = true;
            continue;
        }

        if (arg == "--opengl-hdr-output-mode" || arg == "--d3d11-hdr-output-mode") {
            const bool is_opengl = arg == "--opengl-hdr-output-mode";
            bool& has_mode = is_opengl ? out.has_opengl_hdr_output_mode : out.has_d3d11_hdr_output_mode;
            std::string& mode_out = is_opengl ? out.opengl_hdr_output_mode : out.d3d11_hdr_output_mode;
            if (reject_duplicate(has_mode)) {
                return false;
            }
            const char* value = take_value("mode");
            if (!value) {
                return false;
            }
            const std::string mode = detail::toLowerAscii(value);
            if (!isHdrOutputMode(mode)) {
                error = "invalid mode for " + arg + " (expected auto|off|force)";
                return false;
            }
            mode_out = mode;
            has_mode = true;
            continue;
        }

        if (arg == "--opengl-3dlut" || arg == "--opengl-icc-profile") {
            std::string& path_out = arg == "--opengl-3dlut" ? out.opengl_3dlut_file : out.opengl_icc_profile_file;
            if (reject_duplicate(!path_out.empty())) {
                return false;
            }
            const char* value = take_value("file path");
            if (!value) {
                return false;
            }
            path_out = value;
            continue;
        }

        if (arg == "--opengl-auto-icc") {
            if (reject_duplicate(out.enable_opengl_auto_icc)) {
                return false;
            }
            out.enable_opengl_auto_icc = true;
            continue;
        }

        if (!arg.empty() && arg[0] == '-') {
            error = "unknown option in playback mode: " + arg;
            return false;
        }

        out.media_inputs.push_back(arg);
    }
    return true;
}

}  // namespace vp::app
