#pragma once

#include <string>

#include "subtitle/embedded_subtitle_loader.h"

namespace vp::diagnostics {

// Embedded track, font and ownership checks (subtitle_checks.cpp).
bool runLibassShapingCheck(const std::string& subtitle_file);
bool runEmbeddedSubtitleListCheck(const std::string& media_file);
bool runEmbeddedSubtitleCheck(const std::string& media_file);
bool runEmbeddedSubtitleSelectCheck(const std::string& media_file, int stream_index);
bool runEmbeddedSubtitlePolicyCheck(const std::string& media_file,
                                    const subtitle::EmbeddedSubtitleSelectionPolicy& policy);
bool runEmbeddedSubtitleLivePacketCheck(const std::string& media_file, int stream_index = -1, int max_packets = 120);
bool runSubtitleOwnershipCheck(const std::string& media_file);
bool runAttachmentFontCheck(const std::string& media_file);
bool runDirectWriteFontCollectionCheck(const std::string& media_file);

// Timeline, style and bitmap validation (subtitle_timeline_checks.cpp).
bool runSubtitleSyncCheck(const std::string& subtitle_path);
bool runSubtitleStyleCheck(const std::string& subtitle_path);
bool runBitmapSubtitleCheck(const std::string& media_file, int requested_stream_index = -1);
bool runBitmapSubtitleStressCheck();

}  // namespace vp::diagnostics