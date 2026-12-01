#include "app/subtitle_policy_text.h"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <utility>

namespace vp::app {

namespace {

std::string toLowerAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

// Shared by forced/SDH policies: both accept auto|prefer|avoid|only in the same order.
template <typename Policy>
bool parseFourWayPolicy(const std::string& raw_text, Policy& out_policy,
                        Policy auto_value, Policy prefer_value, Policy avoid_value, Policy only_value) {
    const std::string normalized = toLowerAscii(raw_text);
    if (normalized == "auto") {
        out_policy = auto_value;
        return true;
    }
    if (normalized == "prefer") {
        out_policy = prefer_value;
        return true;
    }
    if (normalized == "avoid") {
        out_policy = avoid_value;
        return true;
    }
    if (normalized == "only") {
        out_policy = only_value;
        return true;
    }
    return false;
}

}  // namespace

std::string normalizeSubtitleLanguageTag(std::string value) {
    std::string normalized = toLowerAscii(std::move(value));
    std::replace(normalized.begin(), normalized.end(), '_', '-');
    normalized.erase(std::remove_if(normalized.begin(),
                                    normalized.end(),
                                    [](unsigned char ch) {
                                        return !(std::isalnum(ch) != 0 || ch == '-');
                                    }),
                     normalized.end());
    return normalized;
}

bool parsePreferredSubtitleLanguages(const std::string& raw_text, std::vector<std::string>& out_languages) {
    out_languages.clear();
    std::string normalized_text = toLowerAscii(raw_text);
    normalized_text.erase(std::remove_if(normalized_text.begin(),
                                         normalized_text.end(),
                                         [](unsigned char ch) { return std::isspace(ch) != 0; }),
                          normalized_text.end());
    if (normalized_text.empty() || normalized_text == "none" || normalized_text == "-" || normalized_text == "off") {
        return true;
    }

    std::string token;
    std::istringstream token_stream(normalized_text);
    while (std::getline(token_stream, token, ',')) {
        const std::string normalized_token = normalizeSubtitleLanguageTag(token);
        if (normalized_token.empty()) {
            return false;
        }
        if (std::find(out_languages.begin(), out_languages.end(), normalized_token) == out_languages.end()) {
            out_languages.push_back(normalized_token);
        }
    }
    return !out_languages.empty();
}

std::string preferredSubtitleLanguagesToConfigValue(const std::vector<std::string>& languages) {
    if (languages.empty()) {
        return "none";
    }
    std::ostringstream oss;
    for (size_t i = 0; i < languages.size(); ++i) {
        if (i > 0) {
            oss << ",";
        }
        oss << languages[i];
    }
    return oss.str();
}

const char* embeddedSubtitleForcedPolicyName(subtitle::EmbeddedSubtitleForcedPolicy policy) {
    switch (policy) {
    case subtitle::EmbeddedSubtitleForcedPolicy::Auto:
        return "auto";
    case subtitle::EmbeddedSubtitleForcedPolicy::PreferForced:
        return "prefer";
    case subtitle::EmbeddedSubtitleForcedPolicy::AvoidForced:
        return "avoid";
    case subtitle::EmbeddedSubtitleForcedPolicy::OnlyForced:
        return "only";
    default:
        return "auto";
    }
}

const char* embeddedSubtitleSdhPolicyName(subtitle::EmbeddedSubtitleSdhPolicy policy) {
    switch (policy) {
    case subtitle::EmbeddedSubtitleSdhPolicy::Auto:
        return "auto";
    case subtitle::EmbeddedSubtitleSdhPolicy::PreferSdh:
        return "prefer";
    case subtitle::EmbeddedSubtitleSdhPolicy::AvoidSdh:
        return "avoid";
    case subtitle::EmbeddedSubtitleSdhPolicy::OnlySdh:
        return "only";
    default:
        return "auto";
    }
}

bool parseEmbeddedSubtitleForcedPolicy(const std::string& raw_text,
                                       subtitle::EmbeddedSubtitleForcedPolicy& out_policy) {
    using Policy = subtitle::EmbeddedSubtitleForcedPolicy;
    return parseFourWayPolicy(raw_text, out_policy,
                              Policy::Auto, Policy::PreferForced, Policy::AvoidForced, Policy::OnlyForced);
}

bool parseEmbeddedSubtitleSdhPolicy(const std::string& raw_text,
                                    subtitle::EmbeddedSubtitleSdhPolicy& out_policy) {
    using Policy = subtitle::EmbeddedSubtitleSdhPolicy;
    return parseFourWayPolicy(raw_text, out_policy,
                              Policy::Auto, Policy::PreferSdh, Policy::AvoidSdh, Policy::OnlySdh);
}

}  // namespace vp::app
