#pragma once

// Direct2D/DirectWrite subtitle geometry shared by the OpenGL and D3D11 renderers (Windows only).
#include "renderer_common.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <dwrite_1.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <array>
#include <cstring>
#include <unordered_map>

namespace vp::render::detail {

using Microsoft::WRL::ComPtr;

constexpr size_t kSubtitleBitmapCacheLimit = 32;

struct ColorMatrixConstants {
    float coeff_r[4];
    float coeff_g[4];
    float coeff_b[4];
    float color_config0[4];
};

inline uint64_t hashSubtitleBitmap(const subtitle::SubtitleBitmap& bitmap) {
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
    const std::array<int, 2> header = {bitmap.width, bitmap.height};
    hash = hash_bytes(hash,
                      reinterpret_cast<const uint8_t*>(header.data()),
                      header.size() * sizeof(header[0]));
    return hash_bytes(hash, bitmap.rgba.data(), bitmap.rgba.size());
}

inline std::vector<uint8_t> premultiplySubtitleBitmapBgra(const subtitle::SubtitleBitmap& bitmap) {
    const size_t pixel_count = static_cast<size_t>(bitmap.width) * static_cast<size_t>(bitmap.height);
    std::vector<uint8_t> premul_bgra(pixel_count * 4u, 0u);
    for (size_t i = 0; i < pixel_count; ++i) {
        const uint8_t r = bitmap.rgba[i * 4u + 0u];
        const uint8_t g = bitmap.rgba[i * 4u + 1u];
        const uint8_t b = bitmap.rgba[i * 4u + 2u];
        const uint8_t a = bitmap.rgba[i * 4u + 3u];
        const uint16_t alpha = static_cast<uint16_t>(a);
        premul_bgra[i * 4u + 0u] = static_cast<uint8_t>((static_cast<uint16_t>(b) * alpha + 127u) / 255u);
        premul_bgra[i * 4u + 1u] = static_cast<uint8_t>((static_cast<uint16_t>(g) * alpha + 127u) / 255u);
        premul_bgra[i * 4u + 2u] = static_cast<uint8_t>((static_cast<uint16_t>(r) * alpha + 127u) / 255u);
        premul_bgra[i * 4u + 3u] = a;
    }
    return premul_bgra;
}

inline DWRITE_TEXT_ALIGNMENT toTextAlignment(int alignment) {
    switch (subtitleHorizontalGroup(alignment)) {
    case 0:
        return DWRITE_TEXT_ALIGNMENT_LEADING;
    case 2:
        return DWRITE_TEXT_ALIGNMENT_TRAILING;
    default:
        return DWRITE_TEXT_ALIGNMENT_CENTER;
    }
}

inline D2D1_COLOR_F toD2DColor(const subtitle::SubtitleColor& color) {
    return D2D1::ColorF(static_cast<float>(color.r) / 255.0f,
                        static_cast<float>(color.g) / 255.0f,
                        static_cast<float>(color.b) / 255.0f,
                        static_cast<float>(color.a) / 255.0f);
}

inline subtitle::SubtitleColor applySubtitleOpacity(const subtitle::SubtitleColor& color, float opacity) {
    subtitle::SubtitleColor adjusted = color;
    const int scaled_alpha = static_cast<int>(std::lround(static_cast<double>(color.a) *
                                                          std::clamp(opacity, 0.0f, 1.0f)));
    adjusted.a = static_cast<uint8_t>(std::clamp(scaled_alpha, 0, 255));
    return adjusted;
}

inline bool subtitleAnimationHasMotion(const subtitle::SubtitleStyleAnimation& animation) {
    if (!animation.has_move) {
        return false;
    }
    if (std::abs(animation.move_x2 - animation.move_x1) <= 0.001 &&
        std::abs(animation.move_y2 - animation.move_y1) <= 0.001) {
        return false;
    }
    return !animation.move_has_timing || animation.move_t2_seconds > animation.move_t1_seconds;
}

inline bool subtitleAnimationHasFade(const subtitle::SubtitleStyleAnimation& animation) {
    switch (animation.fade_mode) {
    case subtitle::SubtitleFadeMode::Simple:
        return animation.fade_in_seconds > 0.0005 || animation.fade_out_seconds > 0.0005;
    case subtitle::SubtitleFadeMode::Complex:
        return animation.fade_alpha1 != animation.fade_alpha2 ||
               animation.fade_alpha2 != animation.fade_alpha3 ||
               animation.fade_t2_seconds > animation.fade_t1_seconds ||
               animation.fade_t4_seconds > animation.fade_t3_seconds;
    case subtitle::SubtitleFadeMode::None:
    default:
        return false;
    }
}

inline bool subtitleAnimationHasStyleTransitions(const subtitle::SubtitleStyleAnimation& animation) {
    return std::any_of(animation.style_transitions.begin(),
                       animation.style_transitions.end(),
                       [](const subtitle::SubtitleStyleTransition& transition) {
                           return transition.property_mask != 0;
                       });
}

struct SubtitleAnimationState {
    bool has_position{false};
    double position_x{0.0};
    double position_y{0.0};
    float opacity{1.0f};
};

inline float evaluateComplexFadeOpacity(const subtitle::SubtitleStyleAnimation& animation, double item_elapsed_seconds) {
    const double a1 = static_cast<double>(animation.fade_alpha1);
    const double a2 = static_cast<double>(animation.fade_alpha2);
    const double a3 = static_cast<double>(animation.fade_alpha3);
    double value = a3;
    if (item_elapsed_seconds <= animation.fade_t1_seconds) {
        value = a1;
    } else if (item_elapsed_seconds < animation.fade_t2_seconds && animation.fade_t2_seconds > animation.fade_t1_seconds) {
        const double progress = (item_elapsed_seconds - animation.fade_t1_seconds) /
                                (animation.fade_t2_seconds - animation.fade_t1_seconds);
        value = a1 + (a2 - a1) * std::clamp(progress, 0.0, 1.0);
    } else if (item_elapsed_seconds <= animation.fade_t3_seconds) {
        value = a2;
    } else if (item_elapsed_seconds < animation.fade_t4_seconds && animation.fade_t4_seconds > animation.fade_t3_seconds) {
        const double progress = (item_elapsed_seconds - animation.fade_t3_seconds) /
                                (animation.fade_t4_seconds - animation.fade_t3_seconds);
        value = a2 + (a3 - a2) * std::clamp(progress, 0.0, 1.0);
    }
    return static_cast<float>(std::clamp(value / 255.0, 0.0, 1.0));
}

inline float evaluateStyleTransitionProgress(const subtitle::SubtitleStyleTransition& transition,
                                      double item_elapsed_seconds,
                                      double item_duration_seconds) {
    const double start_seconds = transition.has_timing ? transition.start_seconds : 0.0;
    const double end_seconds = transition.has_timing ? transition.end_seconds : item_duration_seconds;
    if (item_elapsed_seconds <= start_seconds) {
        return 0.0f;
    }
    if (end_seconds <= start_seconds + 0.0005) {
        return item_elapsed_seconds >= end_seconds ? 1.0f : 0.0f;
    }
    const double linear = std::clamp((item_elapsed_seconds - start_seconds) / (end_seconds - start_seconds), 0.0, 1.0);
    return static_cast<float>(std::pow(linear, std::max(0.01, transition.accel)));
}

inline uint8_t lerpByte(uint8_t from, uint8_t to, float progress) {
    const float blended = static_cast<float>(from) + (static_cast<float>(to) - static_cast<float>(from)) * progress;
    long value = std::lround(blended);
    value = std::max<long>(0, std::min<long>(255, value));
    return static_cast<uint8_t>(value);
}

inline subtitle::SubtitleColor lerpSubtitleColor(const subtitle::SubtitleColor& from,
                                          const subtitle::SubtitleColor& to,
                                          float progress) {
    return subtitle::SubtitleColor(
        lerpByte(from.r, to.r, progress),
        lerpByte(from.g, to.g, progress),
        lerpByte(from.b, to.b, progress),
        lerpByte(from.a, to.a, progress));
}

inline double lerpDouble(double from, double to, float progress) {
    return from + (to - from) * static_cast<double>(progress);
}

inline void applyStyleTransition(subtitle::SubtitleStyle& style,
                          const subtitle::SubtitleStyleTransition& transition,
                          float progress) {
    if (progress <= 0.0001f || transition.property_mask == 0) {
        return;
    }

    const subtitle::SubtitleStyle& target = transition.target_style;
    if ((transition.property_mask & subtitle::kSubtitleTransitionFontSize) != 0) {
        style.font_size = lerpDouble(style.font_size, target.font_size, progress);
    }
    if ((transition.property_mask & subtitle::kSubtitleTransitionPrimaryColor) != 0) {
        style.primary_color = lerpSubtitleColor(style.primary_color, target.primary_color, progress);
    }
    if ((transition.property_mask & subtitle::kSubtitleTransitionSecondaryColor) != 0) {
        style.secondary_color = lerpSubtitleColor(style.secondary_color, target.secondary_color, progress);
    }
    if ((transition.property_mask & subtitle::kSubtitleTransitionOutlineColor) != 0) {
        style.outline_color = lerpSubtitleColor(style.outline_color, target.outline_color, progress);
    }
    if ((transition.property_mask & subtitle::kSubtitleTransitionBackgroundColor) != 0) {
        style.background_color = lerpSubtitleColor(style.background_color, target.background_color, progress);
    }
    if ((transition.property_mask & subtitle::kSubtitleTransitionOutlineX) != 0) {
        style.outline_x = lerpDouble(style.outline_x, target.outline_x, progress);
        style.outline = (style.outline_x + style.outline_y) * 0.5;
    }
    if ((transition.property_mask & subtitle::kSubtitleTransitionOutlineY) != 0) {
        style.outline_y = lerpDouble(style.outline_y, target.outline_y, progress);
        style.outline = (style.outline_x + style.outline_y) * 0.5;
    }
    if ((transition.property_mask & subtitle::kSubtitleTransitionShadowX) != 0) {
        style.shadow_x = lerpDouble(style.shadow_x, target.shadow_x, progress);
        style.shadow = (std::abs(style.shadow_x) + std::abs(style.shadow_y)) * 0.5;
    }
    if ((transition.property_mask & subtitle::kSubtitleTransitionShadowY) != 0) {
        style.shadow_y = lerpDouble(style.shadow_y, target.shadow_y, progress);
        style.shadow = (std::abs(style.shadow_x) + std::abs(style.shadow_y)) * 0.5;
    }
    if ((transition.property_mask & subtitle::kSubtitleTransitionSpacing) != 0) {
        style.spacing = lerpDouble(style.spacing, target.spacing, progress);
    }
    if ((transition.property_mask & subtitle::kSubtitleTransitionScaleX) != 0) {
        style.scale_x_percent = lerpDouble(style.scale_x_percent, target.scale_x_percent, progress);
    }
    if ((transition.property_mask & subtitle::kSubtitleTransitionScaleY) != 0) {
        style.scale_y_percent = lerpDouble(style.scale_y_percent, target.scale_y_percent, progress);
    }
    if ((transition.property_mask & subtitle::kSubtitleTransitionRotationZ) != 0) {
        style.rotation_degrees = lerpDouble(style.rotation_degrees, target.rotation_degrees, progress);
    }
    if ((transition.property_mask & subtitle::kSubtitleTransitionRotationX) != 0) {
        style.rotation_x_degrees = lerpDouble(style.rotation_x_degrees, target.rotation_x_degrees, progress);
    }
    if ((transition.property_mask & subtitle::kSubtitleTransitionRotationY) != 0) {
        style.rotation_y_degrees = lerpDouble(style.rotation_y_degrees, target.rotation_y_degrees, progress);
    }
    if ((transition.property_mask & subtitle::kSubtitleTransitionShearX) != 0) {
        style.shear_x = lerpDouble(style.shear_x, target.shear_x, progress);
    }
    if ((transition.property_mask & subtitle::kSubtitleTransitionShearY) != 0) {
        style.shear_y = lerpDouble(style.shear_y, target.shear_y, progress);
    }
    if ((transition.property_mask & subtitle::kSubtitleTransitionRotationOrigin) != 0) {
        style.rotation_origin_x = lerpDouble(style.rotation_origin_x, target.rotation_origin_x, progress);
        style.rotation_origin_y = lerpDouble(style.rotation_origin_y, target.rotation_origin_y, progress);
        style.has_rotation_origin = style.has_rotation_origin || target.has_rotation_origin;
        if (progress >= 0.999f) {
            style.has_rotation_origin = target.has_rotation_origin;
        }
    }
}

inline subtitle::SubtitleStyle resolveAnimatedSubtitleStyle(const subtitle::SubtitleStyle& base_style,
                                                     const subtitle::SubtitleStyleAnimation& animation,
                                                     double item_elapsed_seconds,
                                                     double item_duration_seconds) {
    subtitle::SubtitleStyle style = base_style;
    for (const subtitle::SubtitleStyleTransition& transition : animation.style_transitions) {
        applyStyleTransition(style,
                             transition,
                             evaluateStyleTransitionProgress(transition, item_elapsed_seconds, item_duration_seconds));
    }
    return style;
}

inline SubtitleAnimationState resolveSubtitleAnimationState(const subtitle::SubtitleItem& item, double subtitle_clock_seconds) {
    SubtitleAnimationState state;
    const subtitle::SubtitleStyleAnimation& animation = item.animation;
    const double item_elapsed_seconds = subtitle_clock_seconds - item.start_seconds;
    const double item_duration_seconds = std::max(0.0, item.end_seconds - item.start_seconds);

    if (animation.has_move) {
        state.has_position = true;
        const double start_seconds = animation.move_has_timing ? animation.move_t1_seconds : 0.0;
        const double end_seconds = animation.move_has_timing ? animation.move_t2_seconds : item_duration_seconds;
        double progress = 1.0;
        if (item_elapsed_seconds <= start_seconds) {
            progress = 0.0;
        } else if (end_seconds > start_seconds + 0.0005) {
            progress = std::clamp((item_elapsed_seconds - start_seconds) / (end_seconds - start_seconds), 0.0, 1.0);
        }
        state.position_x = animation.move_x1 + (animation.move_x2 - animation.move_x1) * progress;
        state.position_y = animation.move_y1 + (animation.move_y2 - animation.move_y1) * progress;
    } else if (item.style.has_position) {
        state.has_position = true;
        state.position_x = item.style.position_x;
        state.position_y = item.style.position_y;
    }

    switch (animation.fade_mode) {
    case subtitle::SubtitleFadeMode::Simple: {
        const double fade_in = std::max(0.0, animation.fade_in_seconds);
        const double fade_out = std::max(0.0, animation.fade_out_seconds);
        float opacity = 1.0f;
        if (fade_in > 0.0005) {
            opacity = std::min(opacity,
                               static_cast<float>(std::clamp(item_elapsed_seconds / fade_in, 0.0, 1.0)));
        }
        if (fade_out > 0.0005) {
            opacity = std::min(opacity,
                               static_cast<float>(std::clamp((item_duration_seconds - item_elapsed_seconds) / fade_out,
                                                             0.0,
                                                             1.0)));
        }
        state.opacity = std::clamp(opacity, 0.0f, 1.0f);
        break;
    }
    case subtitle::SubtitleFadeMode::Complex:
        state.opacity = evaluateComplexFadeOpacity(animation, item_elapsed_seconds);
        break;
    case subtitle::SubtitleFadeMode::None:
    default:
        state.opacity = 1.0f;
        break;
    }

    return state;
}

inline float scaleSubtitleMetric(double value, int script_extent, float target_extent, float fallback) {
    if (script_extent > 0 && value > 0.0) {
        return static_cast<float>(value * static_cast<double>(target_extent) / static_cast<double>(script_extent));
    }
    if (value > 0.0) {
        return static_cast<float>(value);
    }
    return fallback;
}

inline float clampSubtitleCoordinate(float value, float lower, float upper) {
    if (lower > upper) {
        return (lower + upper) * 0.5f;
    }
    return std::clamp(value, lower, upper);
}

inline float subtitlePercentScale(double percent) {
    if (percent <= 0.0) {
        return 1.0f;
    }
    return std::max(0.01f, static_cast<float>(percent / 100.0));
}

inline DWRITE_WORD_WRAPPING toWordWrapping(int wrap_style) {
    return wrap_style == 2 ? DWRITE_WORD_WRAPPING_NO_WRAP : DWRITE_WORD_WRAPPING_WRAP;
}

inline float subtitleAnchorLocalX(float layout_width, int alignment) {
    switch (subtitleHorizontalGroup(alignment)) {
    case 0:
        return 0.0f;
    case 2:
        return layout_width;
    default:
        return layout_width * 0.5f;
    }
}

inline float subtitleAnchorLocalY(float layout_height, int alignment) {
    switch (subtitleVerticalGroup(alignment)) {
    case 2:
        return 0.0f;
    case 1:
        return layout_height * 0.5f;
    default:
        return layout_height;
    }
}

struct SubtitleLocalBounds {
    float left{0.0f};
    float top{0.0f};
    float right{0.0f};
    float bottom{0.0f};
    float width() const { return right - left; }
    float height() const { return bottom - top; }
    float centerY() const { return (top + bottom) * 0.5f; }
};

inline SubtitleLocalBounds computeTransformedSubtitleBounds(float rect_left,
                                                    float rect_top,
                                                    float rect_right,
                                                    float rect_bottom,
                                                    float anchor_local_x,
                                                    float anchor_local_y,
                                                    float scale_x,
                                                    float scale_y,
                                                    float rotation_degrees) {
    const float radians = static_cast<float>(rotation_degrees * 3.14159265358979323846 / 180.0);
    const float cosine = std::cos(radians);
    const float sine = std::sin(radians);

    const std::array<D2D1_POINT_2F, 4> corners = {{
        D2D1::Point2F(rect_left, rect_top),
        D2D1::Point2F(rect_right, rect_top),
        D2D1::Point2F(rect_left, rect_bottom),
        D2D1::Point2F(rect_right, rect_bottom),
    }};

    SubtitleLocalBounds bounds;
    bool initialized = false;
    for (const D2D1_POINT_2F& corner : corners) {
        const float local_x = (corner.x - anchor_local_x) * scale_x;
        const float local_y = (corner.y - anchor_local_y) * scale_y;
        const float rotated_x = local_x * cosine - local_y * sine;
        const float rotated_y = local_x * sine + local_y * cosine;
        const float transformed_x = anchor_local_x + rotated_x;
        const float transformed_y = anchor_local_y + rotated_y;
        if (!initialized) {
            bounds.left = bounds.right = transformed_x;
            bounds.top = bounds.bottom = transformed_y;
            initialized = true;
            continue;
        }
        bounds.left = std::min(bounds.left, transformed_x);
        bounds.right = std::max(bounds.right, transformed_x);
        bounds.top = std::min(bounds.top, transformed_y);
        bounds.bottom = std::max(bounds.bottom, transformed_y);
    }
    return bounds;
}

struct SubtitleAffineTransform {
    float m11{1.0f};
    float m12{0.0f};
    float m21{0.0f};
    float m22{1.0f};
    D2D1_POINT_2F origin{D2D1::Point2F(0.0f, 0.0f)};
};

inline float subtitleProjectedScale(float base_scale, double rotation_degrees) {
    float projection = static_cast<float>(std::cos(rotation_degrees * 3.14159265358979323846 / 180.0));
    if (std::abs(projection) < 0.01f) {
        projection = projection < 0.0f ? -0.01f : 0.01f;
    }
    return base_scale * projection;
}

inline SubtitleAffineTransform buildSubtitleAffineTransform(const subtitle::SubtitleStyle& style,
                                                     float base_scale_x,
                                                     float base_scale_y,
                                                     float script_scale_x,
                                                     float script_scale_y,
                                                     const SDL_Rect& video_rect,
                                                     const D2D1_POINT_2F& default_origin) {
    SubtitleAffineTransform transform;
    transform.origin = default_origin;
    if (style.has_rotation_origin) {
        transform.origin = D2D1::Point2F(
            static_cast<float>(video_rect.x) + static_cast<float>(style.rotation_origin_x) * script_scale_x,
            static_cast<float>(video_rect.y) + static_cast<float>(style.rotation_origin_y) * script_scale_y);
    }

    const float scale_x = subtitleProjectedScale(base_scale_x, style.rotation_y_degrees);
    const float scale_y = subtitleProjectedScale(base_scale_y, style.rotation_x_degrees);
    const float shear_x = static_cast<float>(style.shear_x);
    const float shear_y = static_cast<float>(style.shear_y);
    const float radians = static_cast<float>(style.rotation_degrees * 3.14159265358979323846 / 180.0);
    const float cosine = std::cos(radians);
    const float sine = std::sin(radians);

    transform.m11 = scale_x * (cosine - sine * shear_y);
    transform.m12 = scale_x * (sine + cosine * shear_y);
    transform.m21 = scale_y * (cosine * shear_x - sine);
    transform.m22 = scale_y * (sine * shear_x + cosine);
    return transform;
}

inline D2D1_POINT_2F transformSubtitleWorldPoint(float x,
                                          float y,
                                          const SubtitleAffineTransform& transform) {
    const float dx = x - transform.origin.x;
    const float dy = y - transform.origin.y;
    return D2D1::Point2F(transform.origin.x + transform.m11 * dx + transform.m21 * dy,
                         transform.origin.y + transform.m12 * dx + transform.m22 * dy);
}

inline SubtitleLocalBounds computeTransformedSubtitleBounds(float rect_left,
                                                    float rect_top,
                                                    float rect_right,
                                                    float rect_bottom,
                                                    const SubtitleAffineTransform& transform) {
    const std::array<D2D1_POINT_2F, 4> corners = {{
        D2D1::Point2F(rect_left, rect_top),
        D2D1::Point2F(rect_right, rect_top),
        D2D1::Point2F(rect_left, rect_bottom),
        D2D1::Point2F(rect_right, rect_bottom),
    }};

    SubtitleLocalBounds bounds;
    bool initialized = false;
    for (const D2D1_POINT_2F& corner : corners) {
        const D2D1_POINT_2F transformed = transformSubtitleWorldPoint(corner.x, corner.y, transform);
        if (!initialized) {
            bounds.left = bounds.right = transformed.x;
            bounds.top = bounds.bottom = transformed.y;
            initialized = true;
            continue;
        }
        bounds.left = std::min(bounds.left, transformed.x);
        bounds.right = std::max(bounds.right, transformed.x);
        bounds.top = std::min(bounds.top, transformed.y);
        bounds.bottom = std::max(bounds.bottom, transformed.y);
    }
    return bounds;
}

inline D2D1_MATRIX_3X2_F subtitleTransformMatrix(const SubtitleAffineTransform& transform) {
    return D2D1::Matrix3x2F(
        transform.m11,
        transform.m12,
        transform.m21,
        transform.m22,
        transform.origin.x - (transform.m11 * transform.origin.x + transform.m21 * transform.origin.y),
        transform.origin.y - (transform.m12 * transform.origin.x + transform.m22 * transform.origin.y));
}

inline float subtitleDrawingUnitScale(int drawing_scale) {
    if (drawing_scale <= 1) {
        return 1.0f;
    }
    const int shift = std::min(20, drawing_scale - 1);
    return 1.0f / static_cast<float>(1u << shift);
}

enum class AssVectorOpType {
    Move,
    Line,
    Bezier,
    Close,
};

struct AssVectorOp {
    AssVectorOpType type{AssVectorOpType::Move};
    std::array<D2D1_POINT_2F, 3> points{};
    size_t point_count{0};
};

struct ParsedAssVectorShape {
    std::vector<AssVectorOp> ops;
    SubtitleLocalBounds bounds{};
    bool valid{false};
};

inline bool isAssVectorCommandToken(const std::string& token) {
    return token.size() == 1 && std::isalpha(static_cast<unsigned char>(token[0])) != 0;
}

inline bool parseAssVectorFloat(const std::string& token, float& value) {
    try {
        value = std::stof(token);
        return true;
    } catch (...) {
        return false;
    }
}

inline std::vector<std::string> tokenizeAssVectorCommands(const std::string& commands) {
    std::vector<std::string> tokens;
    std::string current;
    const auto flush_current = [&]() {
        if (!current.empty()) {
            tokens.push_back(current);
            current.clear();
        }
    };

    for (char ch : commands) {
        const unsigned char uch = static_cast<unsigned char>(ch);
        if (std::isalpha(uch) != 0) {
            flush_current();
            std::string token(1, static_cast<char>(std::tolower(uch)));
            tokens.push_back(token);
            continue;
        }
        if (std::isdigit(uch) != 0 || ch == '-' || ch == '+' || ch == '.') {
            current.push_back(ch);
            continue;
        }
        flush_current();
    }
    flush_current();
    return tokens;
}

inline bool parseAssVectorShape(const std::string& commands,
                         float unit_scale_x,
                         float unit_scale_y,
                         bool normalize_origin,
                         ParsedAssVectorShape& shape_out) {
    shape_out = {};
    const std::vector<std::string> tokens = tokenizeAssVectorCommands(commands);
    if (tokens.empty()) {
        return false;
    }

    std::vector<AssVectorOp> ops;
    SubtitleLocalBounds bounds;
    bool bounds_initialized = false;
    const auto update_bounds = [&](float x, float y) {
        if (!bounds_initialized) {
            bounds.left = bounds.right = x;
            bounds.top = bounds.bottom = y;
            bounds_initialized = true;
            return;
        }
        bounds.left = std::min(bounds.left, x);
        bounds.right = std::max(bounds.right, x);
        bounds.top = std::min(bounds.top, y);
        bounds.bottom = std::max(bounds.bottom, y);
    };

    char command = '\0';
    size_t index = 0;
    while (index < tokens.size()) {
        if (isAssVectorCommandToken(tokens[index])) {
            command = static_cast<char>(std::tolower(static_cast<unsigned char>(tokens[index][0])));
            ++index;
            if (command == 'c') {
                ops.push_back(AssVectorOp{AssVectorOpType::Close, {}, 0});
            }
            continue;
        }

        if (command == '\0') {
            ++index;
            continue;
        }

        auto parse_point = [&](D2D1_POINT_2F& point) -> bool {
            if (index + 1 >= tokens.size() || isAssVectorCommandToken(tokens[index]) || isAssVectorCommandToken(tokens[index + 1])) {
                return false;
            }
            float x = 0.0f;
            float y = 0.0f;
            if (!parseAssVectorFloat(tokens[index], x) || !parseAssVectorFloat(tokens[index + 1], y)) {
                return false;
            }
            index += 2;
            point = D2D1::Point2F(x * unit_scale_x, y * unit_scale_y);
            update_bounds(point.x, point.y);
            return true;
        };

        if (command == 'm' || command == 'n') {
            bool first_pair = true;
            while (index < tokens.size() && !isAssVectorCommandToken(tokens[index])) {
                D2D1_POINT_2F point{};
                if (!parse_point(point)) {
                    break;
                }
                AssVectorOp op{};
                op.type = first_pair ? AssVectorOpType::Move : AssVectorOpType::Line;
                op.points[0] = point;
                op.point_count = 1;
                ops.push_back(op);
                first_pair = false;
            }
            continue;
        }

        if (command == 'l' || command == 's' || command == 'p') {
            while (index < tokens.size() && !isAssVectorCommandToken(tokens[index])) {
                D2D1_POINT_2F point{};
                if (!parse_point(point)) {
                    break;
                }
                AssVectorOp op{};
                op.type = AssVectorOpType::Line;
                op.points[0] = point;
                op.point_count = 1;
                ops.push_back(op);
            }
            continue;
        }

        if (command == 'b') {
            while (index < tokens.size() && !isAssVectorCommandToken(tokens[index])) {
                D2D1_POINT_2F p1{};
                D2D1_POINT_2F p2{};
                D2D1_POINT_2F p3{};
                if (!parse_point(p1) || !parse_point(p2) || !parse_point(p3)) {
                    break;
                }
                AssVectorOp op{};
                op.type = AssVectorOpType::Bezier;
                op.points[0] = p1;
                op.points[1] = p2;
                op.points[2] = p3;
                op.point_count = 3;
                ops.push_back(op);
            }
            continue;
        }

        ++index;
    }

    if (!bounds_initialized || ops.empty()) {
        return false;
    }

    if (normalize_origin) {
        for (AssVectorOp& op : ops) {
            for (size_t i = 0; i < op.point_count; ++i) {
                op.points[i].x -= bounds.left;
                op.points[i].y -= bounds.top;
            }
        }
        bounds.right -= bounds.left;
        bounds.bottom -= bounds.top;
        bounds.left = 0.0f;
        bounds.top = 0.0f;
    }

    shape_out.ops = std::move(ops);
    shape_out.bounds = bounds;
    shape_out.valid = true;
    return true;
}

inline bool buildAssVectorGeometry(ID2D1Factory* factory,
                            const ParsedAssVectorShape& shape,
                            float offset_x,
                            float offset_y,
                            ID2D1PathGeometry** geometry_out) {
    if (!factory || !geometry_out || !shape.valid) {
        return false;
    }

    *geometry_out = nullptr;
    ComPtr<ID2D1PathGeometry> geometry;
    if (FAILED(factory->CreatePathGeometry(geometry.GetAddressOf())) || !geometry) {
        return false;
    }

    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(geometry->Open(sink.GetAddressOf())) || !sink) {
        return false;
    }

    bool figure_open = false;
    for (const AssVectorOp& op : shape.ops) {
        switch (op.type) {
        case AssVectorOpType::Move: {
            if (figure_open) {
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            }
            const D2D1_POINT_2F point = D2D1::Point2F(offset_x + op.points[0].x, offset_y + op.points[0].y);
            sink->BeginFigure(point, D2D1_FIGURE_BEGIN_FILLED);
            figure_open = true;
            break;
        }
        case AssVectorOpType::Line: {
            const D2D1_POINT_2F point = D2D1::Point2F(offset_x + op.points[0].x, offset_y + op.points[0].y);
            if (!figure_open) {
                sink->BeginFigure(point, D2D1_FIGURE_BEGIN_FILLED);
                figure_open = true;
            } else {
                sink->AddLine(point);
            }
            break;
        }
        case AssVectorOpType::Bezier: {
            if (!figure_open) {
                sink->BeginFigure(D2D1::Point2F(offset_x + op.points[2].x, offset_y + op.points[2].y),
                                  D2D1_FIGURE_BEGIN_FILLED);
                figure_open = true;
            }
            sink->AddBezier(D2D1::BezierSegment(
                D2D1::Point2F(offset_x + op.points[0].x, offset_y + op.points[0].y),
                D2D1::Point2F(offset_x + op.points[1].x, offset_y + op.points[1].y),
                D2D1::Point2F(offset_x + op.points[2].x, offset_y + op.points[2].y)));
            break;
        }
        case AssVectorOpType::Close:
            if (figure_open) {
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                figure_open = false;
            }
            break;
        }
    }
    if (figure_open) {
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    }
    sink->Close();

    *geometry_out = geometry.Detach();
    return true;
}

inline bool buildAssClipGeometry(ID2D1Factory* factory,
                          const std::string& commands,
                          int clip_scale,
                          const SDL_Rect& video_rect,
                          float script_scale_x,
                          float script_scale_y,
                          ID2D1PathGeometry** geometry_out) {
    ParsedAssVectorShape shape;
    const float unit_scale = subtitleDrawingUnitScale(clip_scale);
    if (!parseAssVectorShape(commands, script_scale_x * unit_scale, script_scale_y * unit_scale, false, shape)) {
        return false;
    }
    return buildAssVectorGeometry(factory,
                                  shape,
                                  static_cast<float>(video_rect.x),
                                  static_cast<float>(video_rect.y),
                                  geometry_out);
}

inline bool buildInverseClipGeometry(ID2D1Factory* factory,
                              ID2D1Geometry* clip_geometry,
                              const SDL_Rect& video_rect,
                              ID2D1PathGeometry** geometry_out) {
    if (!factory || !clip_geometry || !geometry_out) {
        return false;
    }

    *geometry_out = nullptr;
    ComPtr<ID2D1RectangleGeometry> full_rect_geometry;
    if (FAILED(factory->CreateRectangleGeometry(
            D2D1::RectF(static_cast<float>(video_rect.x),
                        static_cast<float>(video_rect.y),
                        static_cast<float>(video_rect.x + video_rect.w),
                        static_cast<float>(video_rect.y + video_rect.h)),
            full_rect_geometry.GetAddressOf())) || !full_rect_geometry) {
        return false;
    }

    ComPtr<ID2D1PathGeometry> combined_geometry;
    if (FAILED(factory->CreatePathGeometry(combined_geometry.GetAddressOf())) || !combined_geometry) {
        return false;
    }

    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(combined_geometry->Open(sink.GetAddressOf())) || !sink) {
        return false;
    }

    const HRESULT hr = full_rect_geometry->CombineWithGeometry(
        clip_geometry,
        D2D1_COMBINE_MODE_EXCLUDE,
        nullptr,
        D2D1_DEFAULT_FLATTENING_TOLERANCE,
        sink.Get());
    if (FAILED(hr) || FAILED(sink->Close())) {
        return false;
    }

    *geometry_out = combined_geometry.Detach();
    return true;
}

inline bool subtitleItemHasAnimatedRuns(const subtitle::SubtitleItem& item) {
    if (subtitleAnimationHasMotion(item.animation) ||
        subtitleAnimationHasFade(item.animation) ||
        subtitleAnimationHasStyleTransitions(item.animation)) {
        return true;
    }
    return std::any_of(item.runs.begin(), item.runs.end(), [](const subtitle::SubtitleTextRun& run) {
        return run.karaoke_mode != subtitle::SubtitleKaraokeMode::None &&
               run.karaoke_end_centiseconds > run.karaoke_start_centiseconds;
    });
}

inline bool subtitleItemsHaveAnimatedRuns(const std::vector<subtitle::SubtitleItem>& items) {
    return std::any_of(items.begin(), items.end(), [](const subtitle::SubtitleItem& item) {
        return subtitleItemHasAnimatedRuns(item);
    });
}

struct KaraokeRunVisualState {
    subtitle::SubtitleColor base_fill_color{};
    bool has_highlight_overlay{false};
    subtitle::SubtitleColor overlay_fill_color{};
    float overlay_progress{0.0f};
};

inline KaraokeRunVisualState resolveKaraokeRunVisualState(const subtitle::SubtitleStyle& style,
                                                   const subtitle::SubtitleTextRun& run,
                                                   double item_elapsed_seconds) {
    KaraokeRunVisualState state;
    state.base_fill_color = style.primary_color;
    if (run.karaoke_mode == subtitle::SubtitleKaraokeMode::None ||
        run.karaoke_end_centiseconds <= run.karaoke_start_centiseconds) {
        return state;
    }

    const double karaoke_start_seconds = static_cast<double>(run.karaoke_start_centiseconds) / 100.0;
    const double karaoke_end_seconds = static_cast<double>(run.karaoke_end_centiseconds) / 100.0;
    if (item_elapsed_seconds < karaoke_start_seconds) {
        state.base_fill_color = style.secondary_color;
        return state;
    }
    if (item_elapsed_seconds >= karaoke_end_seconds) {
        state.base_fill_color = style.primary_color;
        return state;
    }

    if (run.karaoke_mode == subtitle::SubtitleKaraokeMode::Sweep) {
        state.base_fill_color = style.secondary_color;
        state.has_highlight_overlay = true;
        state.overlay_fill_color = style.primary_color;
        const double duration = std::max(0.001, karaoke_end_seconds - karaoke_start_seconds);
        state.overlay_progress = static_cast<float>(
            std::clamp((item_elapsed_seconds - karaoke_start_seconds) / duration, 0.0, 1.0));
        return state;
    }

    state.base_fill_color = style.primary_color;
    return state;
}

struct KaraokeHighlightClip {
    D2D1_RECT_F world_rect{};
};

inline std::vector<KaraokeHighlightClip> buildKaraokeHighlightClips(const std::vector<DWRITE_HIT_TEST_METRICS>& metrics,
                                                             float progress,
                                                             float draw_x,
                                                             float draw_y,
                                                             const SubtitleAffineTransform& transform);

inline bool collectTextRangeMetrics(IDWriteTextLayout* text_layout,
                             UINT32 start_index,
                             UINT32 length,
                             std::vector<DWRITE_HIT_TEST_METRICS>& metrics) {
    metrics.clear();
    if (!text_layout || length == 0) {
        return false;
    }

    UINT32 actual_count = 0;
    HRESULT hr = text_layout->HitTestTextRange(start_index, length, 0.0f, 0.0f, nullptr, 0, &actual_count);
    if (FAILED(hr) || actual_count == 0) {
        return false;
    }

    metrics.resize(actual_count);
    hr = text_layout->HitTestTextRange(start_index,
                                       length,
                                       0.0f,
                                       0.0f,
                                       metrics.data(),
                                       actual_count,
                                       &actual_count);
    if (FAILED(hr) || actual_count == 0) {
        metrics.clear();
        return false;
    }
    metrics.resize(actual_count);
    return true;
}

inline std::vector<KaraokeHighlightClip> buildKaraokeHighlightClips(const std::vector<DWRITE_HIT_TEST_METRICS>& metrics,
                                                             float progress,
                                                             float draw_x,
                                                             float draw_y,
                                                             float anchor_local_x,
                                                             float anchor_local_y,
                                                             float glyph_scale_x,
                                                             float glyph_scale_y,
                                                             float rotation_degrees) {
    const float radians = static_cast<float>(rotation_degrees * 3.14159265358979323846 / 180.0);
    const float cosine = std::cos(radians);
    const float sine = std::sin(radians);
    SubtitleAffineTransform transform;
    transform.origin = D2D1::Point2F(draw_x + anchor_local_x, draw_y + anchor_local_y);
    transform.m11 = glyph_scale_x * cosine;
    transform.m12 = glyph_scale_x * sine;
    transform.m21 = -glyph_scale_y * sine;
    transform.m22 = glyph_scale_y * cosine;
    return buildKaraokeHighlightClips(metrics, progress, draw_x, draw_y, transform);
}

inline std::vector<KaraokeHighlightClip> buildKaraokeHighlightClips(const std::vector<DWRITE_HIT_TEST_METRICS>& metrics,
                                                             float progress,
                                                             float draw_x,
                                                             float draw_y,
                                                             const SubtitleAffineTransform& transform) {
    std::vector<KaraokeHighlightClip> clips;
    if (metrics.empty() || progress <= 0.0f) {
        return clips;
    }

    float total_width = 0.0f;
    for (const DWRITE_HIT_TEST_METRICS& metric : metrics) {
        total_width += metric.width;
    }
    if (total_width <= 0.001f) {
        return clips;
    }

    float remaining_width = total_width * std::clamp(progress, 0.0f, 1.0f);
    for (const DWRITE_HIT_TEST_METRICS& metric : metrics) {
        if (remaining_width <= 0.001f) {
            break;
        }
        const float highlight_width = std::min(metric.width, remaining_width);
        remaining_width -= highlight_width;

        const SubtitleLocalBounds world_bounds = computeTransformedSubtitleBounds(
            draw_x + metric.left,
            draw_y + metric.top,
            draw_x + metric.left + highlight_width,
            draw_y + metric.top + metric.height,
            transform);

        KaraokeHighlightClip clip{};
        clip.world_rect = D2D1::RectF(world_bounds.left, world_bounds.top, world_bounds.right, world_bounds.bottom);
        clips.push_back(clip);
    }
    return clips;
}

inline std::vector<D2D1_RECT_F> buildSubtitleClipRegions(const SDL_Rect& video_rect,
                                                  const D2D1_RECT_F& clip_rect,
                                                  bool inverse_clip) {
    std::vector<D2D1_RECT_F> regions;
    const float video_left = static_cast<float>(video_rect.x);
    const float video_top = static_cast<float>(video_rect.y);
    const float video_right = static_cast<float>(video_rect.x + video_rect.w);
    const float video_bottom = static_cast<float>(video_rect.y + video_rect.h);

    const D2D1_RECT_F bounded_clip = D2D1::RectF(
        std::clamp(clip_rect.left, video_left, video_right),
        std::clamp(clip_rect.top, video_top, video_bottom),
        std::clamp(clip_rect.right, video_left, video_right),
        std::clamp(clip_rect.bottom, video_top, video_bottom));

    const auto append_region = [&](float left, float top, float right, float bottom) {
        if ((right - left) > 0.001f && (bottom - top) > 0.001f) {
            regions.push_back(D2D1::RectF(left, top, right, bottom));
        }
    };

    if (!inverse_clip) {
        append_region(bounded_clip.left, bounded_clip.top, bounded_clip.right, bounded_clip.bottom);
        return regions;
    }

    if (bounded_clip.right <= bounded_clip.left || bounded_clip.bottom <= bounded_clip.top) {
        append_region(video_left, video_top, video_right, video_bottom);
        return regions;
    }

    append_region(video_left, video_top, video_right, bounded_clip.top);
    append_region(video_left, bounded_clip.top, bounded_clip.left, bounded_clip.bottom);
    append_region(bounded_clip.right, bounded_clip.top, video_right, bounded_clip.bottom);
    append_region(video_left, bounded_clip.bottom, video_right, video_bottom);
    return regions;
}

}  // namespace vp::render::detail

#endif  // defined(_WIN32)
