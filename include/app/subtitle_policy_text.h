#pragma once

#include <string>
#include <vector>

#include "subtitle/embedded_subtitle_loader.h"

namespace vp::app {

// Text <-> value conversion for embedded subtitle selection policy, shared by CLI, settings and diagnostics.
std::string normalizeSubtitleLanguageTag(std::string value);
bool parsePreferredSubtitleLanguages(const std::string& raw_text, std::vector<std::string>& out_languages);
std::string preferredSubtitleLanguagesToConfigValue(const std::vector<std::string>& languages);
const char* embeddedSubtitleForcedPolicyName(subtitle::EmbeddedSubtitleForcedPolicy policy);
const char* embeddedSubtitleSdhPolicyName(subtitle::EmbeddedSubtitleSdhPolicy policy);
bool parseEmbeddedSubtitleForcedPolicy(const std::string& raw_text,
                                       subtitle::EmbeddedSubtitleForcedPolicy& out_policy);
bool parseEmbeddedSubtitleSdhPolicy(const std::string& raw_text,
                                    subtitle::EmbeddedSubtitleSdhPolicy& out_policy);

}  // namespace vp::app
