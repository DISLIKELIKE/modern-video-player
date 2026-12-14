#include "diagnostics/subtitle_checks.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <set>
#include <sstream>
#include <vector>

#include "subtitle/embedded_subtitle_loader.h"
#include "subtitle/subtitle_parser.h"
#include "subtitle/subtitle_timeline.h"

namespace vp::diagnostics {

namespace {

std::vector<subtitle::SubtitleItem> sortSubtitleItems(std::vector<subtitle::SubtitleItem> items) {
    std::sort(items.begin(), items.end(), [](const subtitle::SubtitleItem& lhs, const subtitle::SubtitleItem& rhs) {
        if (lhs.start_seconds == rhs.start_seconds) {
            return lhs.end_seconds < rhs.end_seconds;
        }
        return lhs.start_seconds < rhs.start_seconds;
    });
    return items;
}

bool isActiveByScan(const subtitle::SubtitleItem& item, double position_seconds) {
    return position_seconds >= item.start_seconds &&
           (position_seconds < item.end_seconds || position_seconds == item.start_seconds);
}

int resolveSubtitleIndexByScan(const std::vector<subtitle::SubtitleItem>& items, double position_seconds) {
    int resolved_index = -1;
    for (size_t i = 0; i < items.size(); ++i) {
        const subtitle::SubtitleItem& item = items[i];
        if (isActiveByScan(item, position_seconds)) {
            resolved_index = static_cast<int>(i);
        }
    }
    return resolved_index;
}

std::vector<int> resolveActiveSubtitleIndicesByScan(const std::vector<subtitle::SubtitleItem>& items,
                                                    double position_seconds) {
    std::vector<int> active_indices;
    for (size_t i = 0; i < items.size(); ++i) {
        const subtitle::SubtitleItem& item = items[i];
        if (isActiveByScan(item, position_seconds)) {
            active_indices.push_back(static_cast<int>(i));
        }
    }
    return active_indices;
}

std::vector<double> buildSubtitleValidationTimeline(const std::vector<subtitle::SubtitleItem>& items) {
    std::vector<double> timeline;
    timeline.reserve(items.size() * 7 + 64);
    timeline.push_back(0.0);

    constexpr double kEdgeEpsilon = 0.001;
    for (const auto& item : items) {
        timeline.push_back(std::max(0.0, item.start_seconds - kEdgeEpsilon));
        timeline.push_back(item.start_seconds);
        timeline.push_back(item.start_seconds + kEdgeEpsilon);
        timeline.push_back((item.start_seconds + item.end_seconds) * 0.5);
        if (item.end_seconds > kEdgeEpsilon) {
            timeline.push_back(item.end_seconds - kEdgeEpsilon);
        }
        timeline.push_back(item.end_seconds);
        timeline.push_back(item.end_seconds + kEdgeEpsilon);
    }

    const double max_end_seconds = items.empty() ? 0.0 : std::max(0.0, items.back().end_seconds);
    constexpr double kStepSeconds = 0.25;
    for (double t = 0.0; t <= max_end_seconds + 1.0; t += kStepSeconds) {
        timeline.push_back(t);
    }

    std::sort(timeline.begin(), timeline.end());
    timeline.erase(std::unique(timeline.begin(), timeline.end(), [](double lhs, double rhs) {
        return std::abs(lhs - rhs) < 1e-7;
    }), timeline.end());
    return timeline;
}

std::vector<double> buildSeekValidationTimeline(const std::vector<double>& ordered_timeline) {
    std::vector<double> seek_timeline;
    if (ordered_timeline.empty()) {
        return seek_timeline;
    }

    const size_t total = ordered_timeline.size();
    const size_t max_checks = std::min<size_t>(total, 120);
    seek_timeline.reserve(max_checks + 4);

    size_t index = total / 2;
    const size_t base_step = (total > 1) ? (total / 3 + 1) : 1;
    for (size_t i = 0; i < max_checks; ++i) {
        index = (index + base_step + (i % 7)) % total;
        seek_timeline.push_back(ordered_timeline[index]);
    }

    seek_timeline.push_back(ordered_timeline.front());
    seek_timeline.push_back(ordered_timeline.back());
    seek_timeline.push_back(ordered_timeline[total / 3]);
    seek_timeline.push_back(ordered_timeline[(total * 2) / 3]);
    return seek_timeline;
}

uint64_t hashBitmapSubtitleForValidation(const subtitle::SubtitleBitmap& bitmap) {
    constexpr uint64_t kFnvOffset = 1469598103934665603ull;
    constexpr uint64_t kFnvPrime = 1099511628211ull;

    auto hash_bytes = [kFnvPrime](uint64_t seed, const uint8_t* data, size_t size) {
        uint64_t hash = seed;
        for (size_t i = 0; i < size; ++i) {
            hash ^= static_cast<uint64_t>(data[i]);
            hash *= kFnvPrime;
        }
        return hash;
    };

    uint64_t hash = kFnvOffset;
    const int width = bitmap.width;
    const int height = bitmap.height;
    hash = hash_bytes(hash, reinterpret_cast<const uint8_t*>(&width), sizeof(width));
    hash = hash_bytes(hash, reinterpret_cast<const uint8_t*>(&height), sizeof(height));
    return hash_bytes(hash, bitmap.rgba.data(), bitmap.rgba.size());
}

struct BitmapSubtitleValidationSummary {
    size_t item_count{0};
    size_t rect_count{0};
    size_t multi_rect_item_count{0};
    size_t max_rects_per_item{0};
    size_t unique_bitmap_signature_count{0};
    size_t cache_reuse_candidate_count{0};
};

BitmapSubtitleValidationSummary summarizeBitmapSubtitleItems(const std::vector<subtitle::SubtitleItem>& items) {
    BitmapSubtitleValidationSummary summary;
    summary.item_count = items.size();
    std::set<uint64_t> unique_signatures;

    for (const subtitle::SubtitleItem& item : items) {
        if (!item.is_bitmap) {
            continue;
        }
        const size_t rect_count = item.bitmap_rects.size();
        summary.rect_count += rect_count;
        if (rect_count > 1) {
            ++summary.multi_rect_item_count;
        }
        summary.max_rects_per_item = std::max(summary.max_rects_per_item, rect_count);
        for (const subtitle::SubtitleBitmap& bitmap : item.bitmap_rects) {
            unique_signatures.insert(hashBitmapSubtitleForValidation(bitmap));
        }
    }

    summary.unique_bitmap_signature_count = unique_signatures.size();
    if (summary.rect_count >= summary.unique_bitmap_signature_count) {
        summary.cache_reuse_candidate_count = summary.rect_count - summary.unique_bitmap_signature_count;
    }
    return summary;
}

size_t countActiveBitmapRects(const std::vector<subtitle::SubtitleItem>& items,
                              const std::vector<int>& active_indices) {
    size_t rect_count = 0;
    for (int index : active_indices) {
        if (index < 0 || index >= static_cast<int>(items.size())) {
            continue;
        }
        rect_count += items[static_cast<size_t>(index)].bitmap_rects.size();
    }
    return rect_count;
}

int selectBestBitmapSubtitleStream(const std::vector<subtitle::EmbeddedSubtitleTrackInfo>& tracks) {
    int best_stream_index = -1;
    int best_score = std::numeric_limits<int>::min();
    for (const subtitle::EmbeddedSubtitleTrackInfo& track : tracks) {
        if (!track.supported_bitmap_codec) {
            continue;
        }
        if (track.preference_score > best_score) {
            best_score = track.preference_score;
            best_stream_index = track.stream_index;
        }
    }
    return best_stream_index;
}

// Replays the ordered and seek timelines, comparing the timeline module with a brute-force scan.
struct BitmapTimelineValidation {
    size_t ordered_checks{0};
    size_t seek_checks{0};
    size_t mismatch_count{0};
    size_t max_active_item_count{0};
    size_t max_active_rect_count{0};
};

BitmapTimelineValidation validateBitmapTimeline(const std::vector<subtitle::SubtitleItem>& items) {
    BitmapTimelineValidation validation;
    const auto ordered_timeline = buildSubtitleValidationTimeline(items);
    const auto seek_timeline = buildSeekValidationTimeline(ordered_timeline);

    auto validate_at = [&](double position_seconds) {
        const std::vector<int> expected = resolveActiveSubtitleIndicesByScan(items, position_seconds);
        const std::vector<int> actual = subtitle::collectActiveSubtitleIndices(items, position_seconds);
        if (expected != actual) {
            ++validation.mismatch_count;
        }
        validation.max_active_item_count = std::max(validation.max_active_item_count, actual.size());
        validation.max_active_rect_count =
            std::max(validation.max_active_rect_count, countActiveBitmapRects(items, actual));
    };

    for (double position_seconds : ordered_timeline) {
        ++validation.ordered_checks;
        validate_at(position_seconds);
    }
    for (double position_seconds : seek_timeline) {
        ++validation.seek_checks;
        validate_at(position_seconds);
    }
    return validation;
}

const char* subtitleFormatName(subtitle::SubtitleFormat format) {
    switch (format) {
    case subtitle::SubtitleFormat::Srt:
        return "srt";
    case subtitle::SubtitleFormat::Ass:
        return "ass";
    case subtitle::SubtitleFormat::Ssa:
        return "ssa";
    default:
        return "unknown";
    }
}

std::string formatSubtitleColor(const subtitle::SubtitleColor& color) {
    std::ostringstream oss;
    oss << std::hex << std::uppercase << std::setfill('0')
        << std::setw(2) << static_cast<unsigned int>(color.r)
        << std::setw(2) << static_cast<unsigned int>(color.g)
        << std::setw(2) << static_cast<unsigned int>(color.b)
        << std::setw(2) << static_cast<unsigned int>(color.a);
    return oss.str();
}

std::string formatSubtitleTransitionMask(uint64_t mask) {
    struct NamedBit {
        uint64_t value;
        const char* name;
    };
    static const NamedBit kNamedBits[] = {
        {subtitle::kSubtitleTransitionFontSize, "font_size"},
        {subtitle::kSubtitleTransitionPrimaryColor, "primary_color"},
        {subtitle::kSubtitleTransitionSecondaryColor, "secondary_color"},
        {subtitle::kSubtitleTransitionOutlineColor, "outline_color"},
        {subtitle::kSubtitleTransitionBackgroundColor, "background_color"},
        {subtitle::kSubtitleTransitionOutlineX, "outline_x"},
        {subtitle::kSubtitleTransitionOutlineY, "outline_y"},
        {subtitle::kSubtitleTransitionShadowX, "shadow_x"},
        {subtitle::kSubtitleTransitionShadowY, "shadow_y"},
        {subtitle::kSubtitleTransitionSpacing, "spacing"},
        {subtitle::kSubtitleTransitionScaleX, "scale_x"},
        {subtitle::kSubtitleTransitionScaleY, "scale_y"},
        {subtitle::kSubtitleTransitionRotationZ, "rotation_z"},
        {subtitle::kSubtitleTransitionRotationX, "rotation_x"},
        {subtitle::kSubtitleTransitionRotationY, "rotation_y"},
        {subtitle::kSubtitleTransitionShearX, "shear_x"},
        {subtitle::kSubtitleTransitionShearY, "shear_y"},
        {subtitle::kSubtitleTransitionRotationOrigin, "rotation_origin"},
    };

    std::ostringstream oss;
    bool first = true;
    for (const NamedBit& named_bit : kNamedBits) {
        if ((mask & named_bit.value) == 0) {
            continue;
        }
        if (!first) {
            oss << ",";
        }
        first = false;
        oss << named_bit.name;
    }
    return oss.str();
}

const char* subtitleKaraokeModeName(subtitle::SubtitleKaraokeMode mode) {
    switch (mode) {
    case subtitle::SubtitleKaraokeMode::None:
        return "none";
    case subtitle::SubtitleKaraokeMode::Instant:
        return "instant";
    case subtitle::SubtitleKaraokeMode::Sweep:
        return "sweep";
    default:
        return "unknown";
    }
}

const char* subtitleFadeModeName(subtitle::SubtitleFadeMode mode) {
    switch (mode) {
    case subtitle::SubtitleFadeMode::None:
        return "none";
    case subtitle::SubtitleFadeMode::Simple:
        return "simple";
    case subtitle::SubtitleFadeMode::Complex:
        return "complex";
    default:
        return "unknown";
    }
}

const char* boolText(bool value) {
    return value ? "true" : "false";
}

void printSubtitleStyleFields(const std::string& prefix, const subtitle::SubtitleStyle& style) {
    std::cout << prefix << ".style_name=" << std::quoted(style.style_name) << std::endl;
    std::cout << prefix << ".font_family=" << std::quoted(style.font_family) << std::endl;
    std::cout << prefix << ".font_size=" << style.font_size << std::endl;
    std::cout << prefix << ".bold=" << boolText(style.bold) << std::endl;
    std::cout << prefix << ".italic=" << boolText(style.italic) << std::endl;
    std::cout << prefix << ".underline=" << boolText(style.underline) << std::endl;
    std::cout << prefix << ".strikeout=" << boolText(style.strikeout) << std::endl;
    std::cout << prefix << ".primary_rgba=" << formatSubtitleColor(style.primary_color) << std::endl;
    std::cout << prefix << ".secondary_rgba=" << formatSubtitleColor(style.secondary_color) << std::endl;
    std::cout << prefix << ".outline_rgba=" << formatSubtitleColor(style.outline_color) << std::endl;
    std::cout << prefix << ".background_rgba=" << formatSubtitleColor(style.background_color) << std::endl;
    std::cout << prefix << ".alignment=" << style.alignment << std::endl;
    std::cout << prefix << ".margin_l=" << style.margin_l << std::endl;
    std::cout << prefix << ".margin_r=" << style.margin_r << std::endl;
    std::cout << prefix << ".margin_v=" << style.margin_v << std::endl;
    std::cout << prefix << ".border_style=" << style.border_style << std::endl;
    std::cout << prefix << ".outline=" << style.outline << std::endl;
    std::cout << prefix << ".shadow=" << style.shadow << std::endl;
    std::cout << prefix << ".outline_x=" << style.outline_x << std::endl;
    std::cout << prefix << ".outline_y=" << style.outline_y << std::endl;
    std::cout << prefix << ".shadow_x=" << style.shadow_x << std::endl;
    std::cout << prefix << ".shadow_y=" << style.shadow_y << std::endl;
    std::cout << prefix << ".wrap_style=" << style.wrap_style << std::endl;
    std::cout << prefix << ".spacing=" << style.spacing << std::endl;
    std::cout << prefix << ".scale_x_percent=" << style.scale_x_percent << std::endl;
    std::cout << prefix << ".scale_y_percent=" << style.scale_y_percent << std::endl;
    std::cout << prefix << ".rotation_degrees=" << style.rotation_degrees << std::endl;
    std::cout << prefix << ".rotation_x_degrees=" << style.rotation_x_degrees << std::endl;
    std::cout << prefix << ".rotation_y_degrees=" << style.rotation_y_degrees << std::endl;
    std::cout << prefix << ".shear_x=" << style.shear_x << std::endl;
    std::cout << prefix << ".shear_y=" << style.shear_y << std::endl;
    std::cout << prefix << ".has_rotation_origin=" << boolText(style.has_rotation_origin) << std::endl;
    std::cout << prefix << ".rotation_origin_x=" << style.rotation_origin_x << std::endl;
    std::cout << prefix << ".rotation_origin_y=" << style.rotation_origin_y << std::endl;
    std::cout << prefix << ".has_clip=" << boolText(style.has_clip) << std::endl;
    std::cout << prefix << ".inverse_clip=" << boolText(style.inverse_clip) << std::endl;
    std::cout << prefix << ".clip_x1=" << style.clip_x1 << std::endl;
    std::cout << prefix << ".clip_y1=" << style.clip_y1 << std::endl;
    std::cout << prefix << ".clip_x2=" << style.clip_x2 << std::endl;
    std::cout << prefix << ".clip_y2=" << style.clip_y2 << std::endl;
    std::cout << prefix << ".has_vector_clip=" << boolText(style.has_vector_clip) << std::endl;
    std::cout << prefix << ".vector_clip_scale=" << style.vector_clip_scale << std::endl;
    std::cout << prefix << ".vector_clip_commands=" << std::quoted(style.vector_clip_commands) << std::endl;
    std::cout << prefix << ".has_position=" << boolText(style.has_position) << std::endl;
    std::cout << prefix << ".position_x=" << style.position_x << std::endl;
    std::cout << prefix << ".position_y=" << style.position_y << std::endl;
}

void printSubtitleAnimationFields(const std::string& prefix, const subtitle::SubtitleStyleAnimation& animation) {
    std::cout << prefix << ".has_move=" << boolText(animation.has_move) << std::endl;
    std::cout << prefix << ".move_has_timing=" << boolText(animation.move_has_timing) << std::endl;
    std::cout << prefix << ".move_x1=" << animation.move_x1 << std::endl;
    std::cout << prefix << ".move_y1=" << animation.move_y1 << std::endl;
    std::cout << prefix << ".move_x2=" << animation.move_x2 << std::endl;
    std::cout << prefix << ".move_y2=" << animation.move_y2 << std::endl;
    std::cout << prefix << ".move_t1_seconds=" << animation.move_t1_seconds << std::endl;
    std::cout << prefix << ".move_t2_seconds=" << animation.move_t2_seconds << std::endl;
    std::cout << prefix << ".fade_mode=" << subtitleFadeModeName(animation.fade_mode) << std::endl;
    std::cout << prefix << ".fade_in_seconds=" << animation.fade_in_seconds << std::endl;
    std::cout << prefix << ".fade_out_seconds=" << animation.fade_out_seconds << std::endl;
    std::cout << prefix << ".fade_alpha1=" << static_cast<unsigned int>(animation.fade_alpha1) << std::endl;
    std::cout << prefix << ".fade_alpha2=" << static_cast<unsigned int>(animation.fade_alpha2) << std::endl;
    std::cout << prefix << ".fade_alpha3=" << static_cast<unsigned int>(animation.fade_alpha3) << std::endl;
    std::cout << prefix << ".fade_t1_seconds=" << animation.fade_t1_seconds << std::endl;
    std::cout << prefix << ".fade_t2_seconds=" << animation.fade_t2_seconds << std::endl;
    std::cout << prefix << ".fade_t3_seconds=" << animation.fade_t3_seconds << std::endl;
    std::cout << prefix << ".fade_t4_seconds=" << animation.fade_t4_seconds << std::endl;
    std::cout << prefix << ".transition_count=" << animation.style_transitions.size() << std::endl;
    for (size_t transition_index = 0; transition_index < animation.style_transitions.size(); ++transition_index) {
        const subtitle::SubtitleStyleTransition& transition = animation.style_transitions[transition_index];
        const std::string transition_prefix = prefix + ".transition" + std::to_string(transition_index);
        std::cout << transition_prefix << ".has_timing=" << boolText(transition.has_timing) << std::endl;
        std::cout << transition_prefix << ".start_seconds=" << transition.start_seconds << std::endl;
        std::cout << transition_prefix << ".end_seconds=" << transition.end_seconds << std::endl;
        std::cout << transition_prefix << ".accel=" << transition.accel << std::endl;
        std::cout << transition_prefix << ".property_mask=" << transition.property_mask << std::endl;
        std::cout << transition_prefix << ".property_names="
                  << std::quoted(formatSubtitleTransitionMask(transition.property_mask)) << std::endl;
        printSubtitleStyleFields(transition_prefix + ".target", transition.target_style);
    }
}

subtitle::SubtitleBitmap makeSolidBitmap(int x, int y, int width, int height,
                                         uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    subtitle::SubtitleBitmap bitmap{};
    bitmap.x = x;
    bitmap.y = y;
    bitmap.width = width;
    bitmap.height = height;
    bitmap.rgba.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u, 0u);
    for (size_t i = 0; i < static_cast<size_t>(width) * static_cast<size_t>(height); ++i) {
        bitmap.rgba[i * 4u + 0u] = r;
        bitmap.rgba[i * 4u + 1u] = g;
        bitmap.rgba[i * 4u + 2u] = b;
        bitmap.rgba[i * 4u + 3u] = a;
    }
    return bitmap;
}

subtitle::SubtitleItem makeSyntheticBitmapItem(int index, double start_seconds, double end_seconds,
                                               std::vector<subtitle::SubtitleBitmap> rects) {
    subtitle::SubtitleItem item{};
    item.index = index;
    item.start_seconds = start_seconds;
    item.end_seconds = end_seconds;
    item.is_bitmap = true;
    item.text = "[bitmap subtitle]";
    item.raw_text = item.text;
    item.source_path = "synthetic:bitmap-stress";
    item.play_res_x = 640;
    item.play_res_y = 360;
    item.bitmap_rects = std::move(rects);
    return item;
}

}  // namespace

bool runSubtitleSyncCheck(const std::string& subtitle_path) {
    auto parser = subtitle::createParserForPath(subtitle_path);
    if (!parser || !parser->parseFile(subtitle_path)) {
        std::cerr << "subtitle-sync-check: failed to parse subtitle file: " << subtitle_path << std::endl;
        return false;
    }

    std::vector<subtitle::SubtitleItem> items = sortSubtitleItems(parser->items());
    if (items.empty()) {
        std::cerr << "subtitle-sync-check: no subtitle entries found: " << subtitle_path << std::endl;
        return false;
    }

    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].end_seconds < items[i].start_seconds) {
            std::cerr << "subtitle-sync-check: invalid subtitle range at index " << i
                      << " start=" << items[i].start_seconds
                      << " end=" << items[i].end_seconds << std::endl;
            return false;
        }
    }

    const auto ordered_timeline = buildSubtitleValidationTimeline(items);
    const auto seek_timeline = buildSeekValidationTimeline(ordered_timeline);

    size_t ordered_checks = 0;
    size_t seek_checks = 0;
    size_t mismatch_count = 0;
    int active_index_hint = -1;

    auto validate_at = [&](const char* phase, double position_seconds) {
        const int expected = resolveSubtitleIndexByScan(items, position_seconds);
        const int actual = subtitle::resolveActiveSubtitleIndex(items, position_seconds, active_index_hint);
        if (actual != expected) {
            ++mismatch_count;
            if (mismatch_count <= 8) {
                std::cout << std::fixed << std::setprecision(3)
                          << "subtitle-sync-check mismatch [" << phase << "]"
                          << " t=" << position_seconds
                          << " expected=" << expected
                          << " actual=" << actual
                          << " previous_hint=" << active_index_hint
                          << std::endl;
            }
        }
        active_index_hint = actual;
    };

    for (double position_seconds : ordered_timeline) {
        ++ordered_checks;
        validate_at("ordered", position_seconds);
    }
    for (double position_seconds : seek_timeline) {
        ++seek_checks;
        validate_at("seek", position_seconds);
    }

    std::cout << "subtitle-sync-check.path=" << subtitle_path << std::endl;
    std::cout << "subtitle-sync-check.entries=" << items.size() << std::endl;
    std::cout << "subtitle-sync-check.ordered_checks=" << ordered_checks << std::endl;
    std::cout << "subtitle-sync-check.seek_checks=" << seek_checks << std::endl;
    std::cout << "subtitle-sync-check.mismatches=" << mismatch_count << std::endl;
    std::cout << "subtitle-sync-check.result=" << (mismatch_count == 0 ? "PASS" : "FAIL") << std::endl;
    return mismatch_count == 0;
}

bool runSubtitleStyleCheck(const std::string& subtitle_path) {
    auto parser = subtitle::createParserForPath(subtitle_path);
    if (!parser || !parser->parseFile(subtitle_path)) {
        std::cerr << "subtitle-style-check: failed to parse subtitle file: " << subtitle_path << std::endl;
        return false;
    }
    const auto& parsed_items = parser->items();
    std::cout << "subtitle-style-check.path=" << subtitle_path << std::endl;
    std::cout << "subtitle-style-check.format=" << subtitleFormatName(parser->format()) << std::endl;
    std::cout << "subtitle-style-check.entries=" << parsed_items.size() << std::endl;

    for (size_t item_index = 0; item_index < parsed_items.size(); ++item_index) {
        const subtitle::SubtitleItem& item = parsed_items[item_index];
        const std::string item_prefix = "subtitle-style-check.item" + std::to_string(item_index);
        std::cout << item_prefix << ".index=" << item.index << std::endl;
        std::cout << item_prefix << ".layer=" << item.layer << std::endl;
        std::cout << item_prefix << ".start=" << item.start_seconds << std::endl;
        std::cout << item_prefix << ".end=" << item.end_seconds << std::endl;
        std::cout << item_prefix << ".play_res_x=" << item.play_res_x << std::endl;
        std::cout << item_prefix << ".play_res_y=" << item.play_res_y << std::endl;
        std::cout << item_prefix << ".source_path=" << std::quoted(item.source_path) << std::endl;
        std::cout << item_prefix << ".is_vector_drawing=" << boolText(item.is_vector_drawing) << std::endl;
        std::cout << item_prefix << ".drawing_scale=" << item.drawing_scale << std::endl;
        std::cout << item_prefix << ".drawing_commands=" << std::quoted(item.drawing_commands) << std::endl;
        std::cout << item_prefix << ".text=" << std::quoted(item.text) << std::endl;
        std::cout << item_prefix << ".raw_text=" << std::quoted(item.raw_text) << std::endl;
        std::cout << item_prefix << ".run_count=" << item.runs.size() << std::endl;
        printSubtitleStyleFields(item_prefix + ".style", item.style);
        printSubtitleAnimationFields(item_prefix + ".animation", item.animation);

        for (size_t run_index = 0; run_index < item.runs.size(); ++run_index) {
            const subtitle::SubtitleTextRun& run = item.runs[run_index];
            const std::string run_prefix = item_prefix + ".run" + std::to_string(run_index);
            std::cout << run_prefix << ".start=" << run.start << std::endl;
            std::cout << run_prefix << ".length=" << run.length << std::endl;
            printSubtitleStyleFields(run_prefix + ".style", run.style);
            std::cout << run_prefix << ".karaoke_mode=" << subtitleKaraokeModeName(run.karaoke_mode) << std::endl;
            std::cout << run_prefix << ".karaoke_start_cs=" << run.karaoke_start_centiseconds << std::endl;
            std::cout << run_prefix << ".karaoke_end_cs=" << run.karaoke_end_centiseconds << std::endl;
        }
    }

    std::cout << "subtitle-style-check.result=PASS" << std::endl;
    return true;
}

bool runBitmapSubtitleCheck(const std::string& media_file, int requested_stream_index) {
    const std::vector<subtitle::EmbeddedSubtitleTrackInfo> tracks = subtitle::listEmbeddedSubtitleTracks(media_file);
    const size_t bitmap_track_count = static_cast<size_t>(std::count_if(
        tracks.begin(), tracks.end(), [](const subtitle::EmbeddedSubtitleTrackInfo& track) {
            return track.supported_bitmap_codec;
        }));

    const int selected_stream_index = requested_stream_index >= 0
        ? requested_stream_index
        : selectBestBitmapSubtitleStream(tracks);
    const auto selected_track_it = std::find_if(
        tracks.begin(),
        tracks.end(),
        [selected_stream_index](const subtitle::EmbeddedSubtitleTrackInfo& track) {
            return track.stream_index == selected_stream_index;
        });
    const bool stream_listed = selected_track_it != tracks.end();
    const bool stream_bitmap_supported = stream_listed && selected_track_it->supported_bitmap_codec;
    const subtitle::EmbeddedSubtitleLoadResult result =
        stream_bitmap_supported ? subtitle::loadEmbeddedSubtitleTrack(media_file, selected_stream_index)
                                : subtitle::EmbeddedSubtitleLoadResult{};

    std::vector<subtitle::SubtitleItem> items = sortSubtitleItems(result.items);
    const BitmapSubtitleValidationSummary summary = summarizeBitmapSubtitleItems(items);
    const BitmapTimelineValidation validation = validateBitmapTimeline(items);

    const bool stats_match = summary.item_count == result.bitmap_item_count &&
                             summary.rect_count == result.bitmap_rect_count &&
                             summary.multi_rect_item_count == result.bitmap_multi_rect_item_count &&
                             summary.max_rects_per_item == result.bitmap_max_rects_per_item;
    const bool pass = stream_bitmap_supported &&
                      result.loaded &&
                      result.bitmap_codec &&
                      summary.item_count > 0 &&
                      summary.rect_count >= summary.item_count &&
                      validation.mismatch_count == 0 &&
                      stats_match;

    std::cout << "bitmap-subtitle-check.path=" << media_file << std::endl;
    std::cout << "bitmap-subtitle-check.requested_stream_index=" << requested_stream_index << std::endl;
    std::cout << "bitmap-subtitle-check.selected_stream_index=" << selected_stream_index << std::endl;
    std::cout << "bitmap-subtitle-check.track_count=" << tracks.size() << std::endl;
    std::cout << "bitmap-subtitle-check.bitmap_track_count=" << bitmap_track_count << std::endl;
    std::cout << "bitmap-subtitle-check.stream_listed=" << boolText(stream_listed) << std::endl;
    std::cout << "bitmap-subtitle-check.stream_bitmap_supported=" << boolText(stream_bitmap_supported) << std::endl;
    std::cout << "bitmap-subtitle-check.loaded=" << boolText(result.loaded) << std::endl;
    std::cout << "bitmap-subtitle-check.codec_name="
              << (result.codec_name.empty() ? "unknown" : result.codec_name) << std::endl;
    std::cout << "bitmap-subtitle-check.bitmap_item_count=" << result.bitmap_item_count << std::endl;
    std::cout << "bitmap-subtitle-check.bitmap_rect_count=" << result.bitmap_rect_count << std::endl;
    std::cout << "bitmap-subtitle-check.bitmap_multi_rect_item_count="
              << result.bitmap_multi_rect_item_count << std::endl;
    std::cout << "bitmap-subtitle-check.bitmap_max_rects_per_item=" << result.bitmap_max_rects_per_item << std::endl;
    std::cout << "bitmap-subtitle-check.unique_bitmap_signature_count="
              << summary.unique_bitmap_signature_count << std::endl;
    std::cout << "bitmap-subtitle-check.cache_reuse_candidate_count=" << summary.cache_reuse_candidate_count << std::endl;
    std::cout << "bitmap-subtitle-check.ordered_checks=" << validation.ordered_checks << std::endl;
    std::cout << "bitmap-subtitle-check.seek_checks=" << validation.seek_checks << std::endl;
    std::cout << "bitmap-subtitle-check.max_active_item_count=" << validation.max_active_item_count << std::endl;
    std::cout << "bitmap-subtitle-check.max_active_rect_count=" << validation.max_active_rect_count << std::endl;
    std::cout << "bitmap-subtitle-check.mismatches=" << validation.mismatch_count << std::endl;
    std::cout << "bitmap-subtitle-check.stats_match=" << boolText(stats_match) << std::endl;
    std::cout << "bitmap-subtitle-check.result=" << (pass ? "PASS" : "FAIL") << std::endl;
    return pass;
}

bool runBitmapSubtitleStressCheck() {
    std::vector<subtitle::SubtitleItem> items;
    items.push_back(makeSyntheticBitmapItem(0, 0.4, 2.4, {
        makeSolidBitmap(24, 220, 32, 16, 255, 240, 32, 220),
        makeSolidBitmap(80, 220, 28, 16, 16, 180, 255, 200)}));
    items.push_back(makeSyntheticBitmapItem(1, 1.2, 3.0, {
        makeSolidBitmap(240, 220, 32, 16, 255, 240, 32, 220)}));
    items.push_back(makeSyntheticBitmapItem(2, 2.0, 4.5, {
        makeSolidBitmap(320, 220, 28, 16, 16, 180, 255, 200),
        makeSolidBitmap(372, 220, 24, 16, 255, 96, 96, 210)}));

    items = sortSubtitleItems(std::move(items));
    const BitmapSubtitleValidationSummary summary = summarizeBitmapSubtitleItems(items);
    const BitmapTimelineValidation validation = validateBitmapTimeline(items);

    const bool pass = validation.mismatch_count == 0 &&
                      summary.item_count == 3 &&
                      summary.rect_count == 5 &&
                      summary.multi_rect_item_count == 2 &&
                      summary.max_rects_per_item == 2 &&
                      summary.cache_reuse_candidate_count == 2 &&
                      validation.max_active_item_count == 3 &&
                      validation.max_active_rect_count == 5;

    std::cout << "bitmap-subtitle-stress-check.item_count=" << summary.item_count << std::endl;
    std::cout << "bitmap-subtitle-stress-check.rect_count=" << summary.rect_count << std::endl;
    std::cout << "bitmap-subtitle-stress-check.multi_rect_item_count=" << summary.multi_rect_item_count << std::endl;
    std::cout << "bitmap-subtitle-stress-check.max_rects_per_item=" << summary.max_rects_per_item << std::endl;
    std::cout << "bitmap-subtitle-stress-check.unique_bitmap_signature_count="
              << summary.unique_bitmap_signature_count << std::endl;
    std::cout << "bitmap-subtitle-stress-check.cache_reuse_candidate_count="
              << summary.cache_reuse_candidate_count << std::endl;
    std::cout << "bitmap-subtitle-stress-check.ordered_checks=" << validation.ordered_checks << std::endl;
    std::cout << "bitmap-subtitle-stress-check.seek_checks=" << validation.seek_checks << std::endl;
    std::cout << "bitmap-subtitle-stress-check.max_active_item_count=" << validation.max_active_item_count << std::endl;
    std::cout << "bitmap-subtitle-stress-check.max_active_rect_count=" << validation.max_active_rect_count << std::endl;
    std::cout << "bitmap-subtitle-stress-check.mismatches=" << validation.mismatch_count << std::endl;
    std::cout << "bitmap-subtitle-stress-check.result=" << (pass ? "PASS" : "FAIL") << std::endl;
    return pass;
}

}  // namespace vp::diagnostics
