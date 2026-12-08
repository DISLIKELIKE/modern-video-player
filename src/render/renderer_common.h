#pragma once

// Helpers shared by the OpenGL and D3D11 renderers; internal to src/render.
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#if __has_include(<SDL2/SDL.h>)
#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>
#elif __has_include(<SDL.h>)
#include <SDL.h>
#include <SDL_syswm.h>
#endif

extern "C" {
#include <libavutil/frame.h>
#include <libavutil/pixfmt.h>
}

#include "subtitle/subtitle_parser.h"

namespace vp::render::detail {

constexpr int kMinWindowWidth = 320;

constexpr int kMinWindowHeight = 180;

constexpr float kVolumeStep = 0.05f;

constexpr double kSeekStepSeconds = 5.0;

constexpr double kSeekStepSecondsCtrl = 30.0;

constexpr double kSpeedStep = 0.1;

constexpr int kBarHeight = 8;

constexpr int kVolumeBarWidth = 96;

constexpr float kMinSubtitleFontSize = 20.0f;

constexpr float kMaxSubtitleFontSize = 72.0f;

constexpr float kSubtitleFontScale = 0.055f;

constexpr float kSubtitleHorizontalPadding = 18.0f;

constexpr float kSubtitleVerticalPadding = 10.0f;

struct WindowSize {
    int width;
    int height;
};

inline WindowSize computeInitialWindowSize(int video_width, int video_height) {
    const int safe_video_width = std::max(1, video_width);
    const int safe_video_height = std::max(1, video_height);

    WindowSize result{safe_video_width, safe_video_height};
    SDL_Rect usable_bounds{};
    if (SDL_GetDisplayUsableBounds(0, &usable_bounds) != 0 || usable_bounds.w <= 0 || usable_bounds.h <= 0) {
        return result;
    }

    constexpr double kMaxDisplayRatio = 0.9;
    const double max_width = static_cast<double>(usable_bounds.w) * kMaxDisplayRatio;
    const double max_height = static_cast<double>(usable_bounds.h) * kMaxDisplayRatio;
    const double width_scale = max_width / static_cast<double>(safe_video_width);
    const double height_scale = max_height / static_cast<double>(safe_video_height);
    const double scale = std::min(1.0, std::min(width_scale, height_scale));

    result.width = std::max(1, static_cast<int>(std::lround(static_cast<double>(safe_video_width) * scale)));
    result.height = std::max(1, static_cast<int>(std::lround(static_cast<double>(safe_video_height) * scale)));
    return result;
}

inline void updateWindowSizeFromSdl(SDL_Window* window, std::atomic<int>& width, std::atomic<int>& height) {
    if (!window) {
        return;
    }

    int window_width = width.load();
    int window_height = height.load();
    SDL_GetWindowSize(window, &window_width, &window_height);
    width.store(std::max(1, window_width));
    height.store(std::max(1, window_height));
}

inline SDL_Rect computeRenderRect(int window_width, int window_height, int frame_width, int frame_height) {
    SDL_Rect dst_rect{0, 0, std::max(1, window_width), std::max(1, window_height)};
    if (window_width <= 0 || window_height <= 0 || frame_width <= 0 || frame_height <= 0) {
        return dst_rect;
    }

    const double src_aspect = static_cast<double>(frame_width) / static_cast<double>(frame_height);
    const double dst_aspect = static_cast<double>(window_width) / static_cast<double>(window_height);
    if (dst_aspect > src_aspect) {
        dst_rect.h = window_height;
        dst_rect.w = std::max(1, static_cast<int>(std::lround(static_cast<double>(window_height) * src_aspect)));
        dst_rect.x = (window_width - dst_rect.w) / 2;
        dst_rect.y = 0;
    } else {
        dst_rect.w = window_width;
        dst_rect.h = std::max(1, static_cast<int>(std::lround(static_cast<double>(window_width) / src_aspect)));
        dst_rect.x = 0;
        dst_rect.y = (window_height - dst_rect.h) / 2;
    }
    return dst_rect;
}

inline double clampRatio(double value) {
    return std::max(0.0, std::min(1.0, value));
}

inline float clampVolume(float value) {
    return std::max(0.0f, std::min(1.0f, value));
}

inline bool pointInRect(int x, int y, const SDL_Rect& rect) {
    return x >= rect.x && y >= rect.y && x < rect.x + rect.w && y < rect.y + rect.h;
}

inline bool isLimitedRange(AVColorRange range) {
    return range != AVCOL_RANGE_JPEG;
}

enum class ColorMatrixKind {
    Bt601,
    Bt709,
    Bt2020,
};

enum class ColorTransferMode {
    Sdr = 0,
    Pq = 1,
    Hlg = 2,
};

enum class ColorGamutMode {
    Disabled = 0,
    Bt2020ToBt709 = 1,
};

inline ColorMatrixKind colorMatrixKind(AVColorSpace space) {
    switch (space) {
    case AVCOL_SPC_BT470BG:
    case AVCOL_SPC_SMPTE170M:
    case AVCOL_SPC_FCC:
        return ColorMatrixKind::Bt601;
    case AVCOL_SPC_BT2020_CL:
    case AVCOL_SPC_BT2020_NCL:
        return ColorMatrixKind::Bt2020;
    default:
        return ColorMatrixKind::Bt709;
    }
}

inline bool isPqTransfer(AVColorTransferCharacteristic transfer) {
    return transfer == AVCOL_TRC_SMPTE2084;
}

inline bool isHlgTransfer(AVColorTransferCharacteristic transfer) {
    return transfer == AVCOL_TRC_ARIB_STD_B67;
}

inline bool isHdrTransfer(AVColorTransferCharacteristic transfer) {
    return isPqTransfer(transfer) || isHlgTransfer(transfer);
}

inline bool useBt2020GamutMapping(AVColorSpace space, AVColorPrimaries primaries) {
    return space == AVCOL_SPC_BT2020_CL ||
           space == AVCOL_SPC_BT2020_NCL ||
           primaries == AVCOL_PRI_BT2020;
}

inline std::string toLowerAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

inline bool stringStartsWith(const std::string& text, const char* prefix) {
    if (!prefix || prefix[0] == '\0') {
        return true;
    }
    return text.rfind(prefix, 0) == 0;
}

inline const char* boolName(bool value) { return value ? "true" : "false"; }

inline int clampSubtitleAlignment(int alignment) {
    return alignment >= 1 && alignment <= 9 ? alignment : 2;
}

inline int subtitleHorizontalGroup(int alignment) {
    return (clampSubtitleAlignment(alignment) - 1) % 3;
}

inline int subtitleVerticalGroup(int alignment) {
    return (clampSubtitleAlignment(alignment) - 1) / 3;
}

inline bool stringContainsCaseInsensitive(const std::string& text, const char* needle) {
    if (!needle || needle[0] == '\0') {
        return true;
    }
    return toLowerAscii(text).find(toLowerAscii(needle)) != std::string::npos;
}

}  // namespace vp::render::detail
