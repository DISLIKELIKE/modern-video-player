#pragma once

// OpenGL renderer internals (GL loader, colour pipeline, GLSL shaders); private to the opengl_*.cpp files.
#include "render/opengl_video_renderer.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32) && !defined(WIN32_LEAN_AND_MEAN)
#define WIN32_LEAN_AND_MEAN
#endif
#if defined(_WIN32) && !defined(NOMINMAX)
#define NOMINMAX
#endif

#if __has_include(<SDL2/SDL.h>)
#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>
#include <SDL2/SDL_opengl.h>
#elif __has_include(<SDL.h>)
#include <SDL.h>
#include <SDL_syswm.h>
#include <SDL_opengl.h>
#else
#error "SDL2 headers not found"
#endif

#if !defined(_WIN32)
#ifdef None
#undef None
#endif
#ifdef Complex
#undef Complex
#endif
#endif

#if defined(_WIN32)
#include <windows.h>
#include <d3d11.h>
#include <d3d11_1.h>
#include <d3d11_3.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <d2d1.h>
#include <d2d1helper.h>
#include <d3dcompiler.h>
#include <dwrite.h>
#include <dwrite_1.h>
#include <wrl/client.h>
#endif

extern "C" {
#include <libavutil/frame.h>
#include <libavutil/pixdesc.h>
}

#include "logger.h"
#include "platform/env.h"
#include "platform/sdl_subsystem.h"
#include "render/output_color_profile.h"
#include "render/d3d11_video_renderer.h"
#include "subtitle/subtitle_font_registry.h"
#include "renderer_common.h"
#include "d2d_subtitle_geometry.h"
#include "dxgi_helpers.h"
#include "d2d_subtitle_painter.h"

namespace vp::render {

using namespace detail;

namespace gl_detail {

constexpr int kControlPanelInset = 12;
constexpr int kControlPanelHeight = 72;
constexpr int kControlPadding = 12;
constexpr int kControlGap = 12;
constexpr int kMinProgressBarWidth = 96;
constexpr uint64_t kOsdHoldMs = 2200;
constexpr uint64_t kOsdFadeOutMs = 220;
constexpr auto kOpenGLPresentWaitTimeout = std::chrono::milliseconds(250);
inline void updateMaxAtomic(std::atomic<uint64_t>& target, uint64_t value) {
    uint64_t current = target.load();
    while (value > current && !target.compare_exchange_weak(current, value)) {
    }
}

inline std::string twoDigitString(int value) {
    if (value < 10) {
        return std::string("0") + std::to_string(value);
    }
    return std::to_string(value);
}

inline std::string formatClockText(double seconds, bool force_hours, bool unknown = false) {
    if (unknown || !std::isfinite(seconds)) {
        return force_hours ? "--:--:--" : "--:--";
    }
    const int total_seconds = std::max(0, static_cast<int>(std::floor(seconds)));
    const int hours = total_seconds / 3600;
    const int minutes = (total_seconds / 60) % 60;
    const int secs = total_seconds % 60;
    if (force_hours || hours > 0) {
        return std::to_string(hours) + ":" + twoDigitString(minutes) + ":" + twoDigitString(secs);
    }
    return twoDigitString(total_seconds / 60) + ":" + twoDigitString(secs);
}

inline std::string formatOverlayTimeText(double position_seconds, double duration_seconds) {
    const bool duration_known = duration_seconds > 0.001 && std::isfinite(duration_seconds);
    const bool force_hours = position_seconds >= 3600.0 || (duration_known && duration_seconds >= 3600.0);
    return formatClockText(position_seconds, force_hours) + " / " +
           formatClockText(duration_seconds, force_hours, !duration_known);
}

constexpr uint8_t kSegmentTop = 1u << 0;
constexpr uint8_t kSegmentUpperLeft = 1u << 1;
constexpr uint8_t kSegmentUpperRight = 1u << 2;
constexpr uint8_t kSegmentMiddle = 1u << 3;
constexpr uint8_t kSegmentLowerLeft = 1u << 4;
constexpr uint8_t kSegmentLowerRight = 1u << 5;
constexpr uint8_t kSegmentBottom = 1u << 6;

inline uint8_t sevenSegmentMask(char ch) {
    switch (ch) {
    case '0':
        return kSegmentTop | kSegmentUpperLeft | kSegmentUpperRight | kSegmentLowerLeft | kSegmentLowerRight |
               kSegmentBottom;
    case '1':
        return kSegmentUpperRight | kSegmentLowerRight;
    case '2':
        return kSegmentTop | kSegmentUpperRight | kSegmentMiddle | kSegmentLowerLeft | kSegmentBottom;
    case '3':
        return kSegmentTop | kSegmentUpperRight | kSegmentMiddle | kSegmentLowerRight | kSegmentBottom;
    case '4':
        return kSegmentUpperLeft | kSegmentUpperRight | kSegmentMiddle | kSegmentLowerRight;
    case '5':
        return kSegmentTop | kSegmentUpperLeft | kSegmentMiddle | kSegmentLowerRight | kSegmentBottom;
    case '6':
        return kSegmentTop | kSegmentUpperLeft | kSegmentMiddle | kSegmentLowerLeft | kSegmentLowerRight |
               kSegmentBottom;
    case '7':
        return kSegmentTop | kSegmentUpperRight | kSegmentLowerRight;
    case '8':
        return kSegmentTop | kSegmentUpperLeft | kSegmentUpperRight | kSegmentMiddle | kSegmentLowerLeft |
               kSegmentLowerRight | kSegmentBottom;
    case '9':
        return kSegmentTop | kSegmentUpperLeft | kSegmentUpperRight | kSegmentMiddle | kSegmentLowerRight |
               kSegmentBottom;
    case '-':
        return kSegmentMiddle;
    default:
        return 0;
    }
}

inline int overlayGlyphWidth(char ch, int glyph_height, int stroke) {
    if (ch == ' ') {
        return std::max(4, glyph_height / 3);
    }
    if (ch == ':') {
        return std::max(stroke * 2, glyph_height / 4);
    }
    if (ch == '/') {
        return std::max(stroke * 2, glyph_height / 2);
    }
    return std::max(8, glyph_height * 11 / 18);
}

inline int overlayGlyphAdvance(char ch, int glyph_height, int stroke) {
    return overlayGlyphWidth(ch, glyph_height, stroke) + std::max(2, glyph_height / 8);
}

inline int measureOverlayTextWidth(const std::string& text, int glyph_height) {
    const int stroke = std::max(2, glyph_height / 7);
    int width = 0;
    for (char ch : text) {
        width += overlayGlyphAdvance(ch, glyph_height, stroke);
    }
    return std::max(0, width - std::max(2, glyph_height / 8));
}

inline int chromaExtent(int value) {
    return std::max(1, (value + 1) / 2);
}

enum class ColorSamplePrecision {
    Byte8,
    Word16Normalized,
};

struct ColorCoefficients {
    std::array<float, 4> r{};
    std::array<float, 4> g{};
    std::array<float, 4> b{};
};

struct ColorPipelineConfig {
    ColorCoefficients coeffs{};
    float transfer_mode{static_cast<float>(ColorTransferMode::Sdr)};
    float gamut_mode{static_cast<float>(ColorGamutMode::Disabled)};
    bool hdr_tone_mapping{false};
    bool gamut_mapping{false};
    ColorMatrixKind matrix_kind{ColorMatrixKind::Bt709};
};

inline const char* colorMatrixName(ColorMatrixKind kind) {
    switch (kind) {
    case ColorMatrixKind::Bt601:
        return "bt601";
    case ColorMatrixKind::Bt2020:
        return "bt2020";
    default:
        return "bt709";
    }
}

inline const char* colorRangeName(AVColorRange range) {
    switch (range) {
    case AVCOL_RANGE_JPEG:
        return "full";
    case AVCOL_RANGE_MPEG:
        return "limited";
    default:
        return "unspecified";
    }
}

inline const char* colorSpaceName(AVColorSpace space) {
    switch (space) {
    case AVCOL_SPC_BT470BG:
        return "bt470bg";
    case AVCOL_SPC_SMPTE170M:
        return "smpte170m";
    case AVCOL_SPC_FCC:
        return "fcc";
    case AVCOL_SPC_BT709:
        return "bt709";
    case AVCOL_SPC_BT2020_CL:
        return "bt2020_cl";
    case AVCOL_SPC_BT2020_NCL:
        return "bt2020_ncl";
    default:
        return "unspecified";
    }
}

inline const char* transferName(AVColorTransferCharacteristic transfer) {
    switch (transfer) {
    case AVCOL_TRC_BT709:
        return "bt709";
    case AVCOL_TRC_SMPTE2084:
        return "smpte2084";
    case AVCOL_TRC_ARIB_STD_B67:
        return "arib-std-b67";
    case AVCOL_TRC_BT2020_10:
        return "bt2020-10";
    case AVCOL_TRC_BT2020_12:
        return "bt2020-12";
    case AVCOL_TRC_LINEAR:
        return "linear";
    default:
        return "unspecified";
    }
}

inline const char* primariesName(AVColorPrimaries primaries) {
    switch (primaries) {
    case AVCOL_PRI_BT709:
        return "bt709";
    case AVCOL_PRI_BT2020:
        return "bt2020";
    case AVCOL_PRI_SMPTE170M:
        return "smpte170m";
    case AVCOL_PRI_BT470BG:
        return "bt470bg";
    default:
        return "unspecified";
    }
}

inline bool isHighBitDepthSemiPlanarFormat(AVPixelFormat format) {
    return format == AV_PIX_FMT_P010LE || format == AV_PIX_FMT_P016LE;
}

inline bool isSoftwareTwoPlaneFormat(AVPixelFormat format) {
    return format == AV_PIX_FMT_NV12 || isHighBitDepthSemiPlanarFormat(format);
}

inline ColorSamplePrecision colorSamplePrecisionForFormat(AVPixelFormat format) {
    return isHighBitDepthSemiPlanarFormat(format) ? ColorSamplePrecision::Word16Normalized
                                                  : ColorSamplePrecision::Byte8;
}

inline ColorCoefficients buildColorCoefficients(AVColorRange range, AVColorSpace space, ColorSamplePrecision precision) {
    const bool limited = isLimitedRange(range);
    const ColorMatrixKind matrix_kind = colorMatrixKind(space);
    float y_bias = 0.0f;
    float uv_bias = -0.5f;
    float y_scale = 1.0f;
    if (precision == ColorSamplePrecision::Word16Normalized) {
        if (limited) {
            y_bias = -(4096.0f / 65535.0f);
            y_scale = 65535.0f / 56064.0f;
            uv_bias = -(32768.0f / 65535.0f);
        } else {
            uv_bias = -(32768.0f / 65535.0f);
        }
    } else {
        y_bias = limited ? (-16.0f / 255.0f) : 0.0f;
        uv_bias = limited ? (-128.0f / 255.0f) : -0.5f;
        y_scale = limited ? (255.0f / 219.0f) : 1.0f;
    }
    float rv = 1.792741f;
    float gu = -0.213249f;
    float gv = -0.532909f;
    float bu = 2.112402f;
    switch (matrix_kind) {
    case ColorMatrixKind::Bt601:
        rv = 1.596027f;
        gu = -0.391762f;
        gv = -0.812968f;
        bu = 2.017232f;
        break;
    case ColorMatrixKind::Bt2020:
        rv = 1.474600f;
        gu = -0.164553f;
        gv = -0.571353f;
        bu = 1.881400f;
        break;
    case ColorMatrixKind::Bt709:
    default:
        break;
    }

    ColorCoefficients coeffs;
    coeffs.r = {y_scale, 0.0f, rv, y_scale * y_bias + rv * uv_bias};
    coeffs.g = {y_scale, gu, gv, y_scale * y_bias + (gu + gv) * uv_bias};
    coeffs.b = {y_scale, bu, 0.0f, y_scale * y_bias + bu * uv_bias};
    return coeffs;
}

inline ColorPipelineConfig buildColorPipelineConfig(AVColorRange range,
                                             AVColorSpace space,
                                             AVColorTransferCharacteristic transfer,
                                             AVColorPrimaries primaries,
                                             ColorSamplePrecision precision = ColorSamplePrecision::Byte8) {
    ColorPipelineConfig config;
    config.coeffs = buildColorCoefficients(range, space, precision);
    config.matrix_kind = colorMatrixKind(space);
    if (isPqTransfer(transfer)) {
        config.transfer_mode = static_cast<float>(ColorTransferMode::Pq);
        config.hdr_tone_mapping = true;
    } else if (isHlgTransfer(transfer)) {
        config.transfer_mode = static_cast<float>(ColorTransferMode::Hlg);
        config.hdr_tone_mapping = true;
    }
    if (useBt2020GamutMapping(space, primaries)) {
        config.gamut_mode = static_cast<float>(ColorGamutMode::Bt2020ToBt709);
        config.gamut_mapping = true;
    }
    return config;
}

using platform::readEnvVar;

inline uint64_t monotonicMsNow() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

struct GlFunctions {
    PFNGLCREATESHADERPROC CreateShader{};
    PFNGLSHADERSOURCEPROC ShaderSource{};
    PFNGLCOMPILESHADERPROC CompileShader{};
    PFNGLGETSHADERIVPROC GetShaderiv{};
    PFNGLGETSHADERINFOLOGPROC GetShaderInfoLog{};
    PFNGLDELETESHADERPROC DeleteShader{};
    PFNGLCREATEPROGRAMPROC CreateProgram{};
    PFNGLATTACHSHADERPROC AttachShader{};
    PFNGLLINKPROGRAMPROC LinkProgram{};
    PFNGLGETPROGRAMIVPROC GetProgramiv{};
    PFNGLGETPROGRAMINFOLOGPROC GetProgramInfoLog{};
    PFNGLDELETEPROGRAMPROC DeleteProgram{};
    PFNGLUSEPROGRAMPROC UseProgram{};
    PFNGLGETUNIFORMLOCATIONPROC GetUniformLocation{};
    PFNGLUNIFORM1IPROC Uniform1i{};
    PFNGLUNIFORM4FPROC Uniform4f{};
    PFNGLACTIVETEXTUREPROC ActiveTexture{};
    PFNGLTEXIMAGE3DPROC TexImage3D{};
};

inline GlFunctions g_gl;

template <typename T>
inline bool loadGlProc(T& target, const char* name) {
    target = reinterpret_cast<T>(SDL_GL_GetProcAddress(name));
    if (!target) {
        LOG_ERROR("OpenGL proc load failed: " << name);
        return false;
    }
    return true;
}

inline bool loadGlFunctions() {
    const bool mandatory_loaded = loadGlProc(g_gl.CreateShader, "glCreateShader") &&
           loadGlProc(g_gl.ShaderSource, "glShaderSource") &&
           loadGlProc(g_gl.CompileShader, "glCompileShader") &&
           loadGlProc(g_gl.GetShaderiv, "glGetShaderiv") &&
           loadGlProc(g_gl.GetShaderInfoLog, "glGetShaderInfoLog") &&
           loadGlProc(g_gl.DeleteShader, "glDeleteShader") &&
           loadGlProc(g_gl.CreateProgram, "glCreateProgram") &&
           loadGlProc(g_gl.AttachShader, "glAttachShader") &&
           loadGlProc(g_gl.LinkProgram, "glLinkProgram") &&
           loadGlProc(g_gl.GetProgramiv, "glGetProgramiv") &&
           loadGlProc(g_gl.GetProgramInfoLog, "glGetProgramInfoLog") &&
           loadGlProc(g_gl.DeleteProgram, "glDeleteProgram") &&
           loadGlProc(g_gl.UseProgram, "glUseProgram") &&
           loadGlProc(g_gl.GetUniformLocation, "glGetUniformLocation") &&
           loadGlProc(g_gl.Uniform1i, "glUniform1i") &&
           loadGlProc(g_gl.Uniform4f, "glUniform4f") &&
           loadGlProc(g_gl.ActiveTexture, "glActiveTexture");
    if (!mandatory_loaded) {
        return false;
    }
    g_gl.TexImage3D = reinterpret_cast<PFNGLTEXIMAGE3DPROC>(SDL_GL_GetProcAddress("glTexImage3D"));
    return true;
}

inline GLuint compileShader(GLenum type, const char* source, const char* label) {
    const GLuint shader = g_gl.CreateShader(type);
    if (shader == 0) {
        LOG_ERROR("OpenGL CreateShader failed for " << label);
        return 0;
    }

    g_gl.ShaderSource(shader, 1, &source, nullptr);
    g_gl.CompileShader(shader);

    GLint compiled = GL_FALSE;
    g_gl.GetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled == GL_TRUE) {
        return shader;
    }

    char info_log[1024]{};
    GLsizei log_length = 0;
    g_gl.GetShaderInfoLog(shader, static_cast<GLsizei>(sizeof(info_log) - 1), &log_length, info_log);
    LOG_ERROR("OpenGL shader compile failed for " << label << ": " << info_log);
    g_gl.DeleteShader(shader);
    return 0;
}

inline GLuint linkProgram(GLuint vertex_shader, GLuint fragment_shader, const char* label) {
    const GLuint program = g_gl.CreateProgram();
    if (program == 0) {
        LOG_ERROR("OpenGL CreateProgram failed for " << label);
        return 0;
    }

    g_gl.AttachShader(program, vertex_shader);
    g_gl.AttachShader(program, fragment_shader);
    g_gl.LinkProgram(program);

    GLint linked = GL_FALSE;
    g_gl.GetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked == GL_TRUE) {
        return program;
    }

    char info_log[1024]{};
    GLsizei log_length = 0;
    g_gl.GetProgramInfoLog(program, static_cast<GLsizei>(sizeof(info_log) - 1), &log_length, info_log);
    LOG_ERROR("OpenGL program link failed for " << label << ": " << info_log);
    g_gl.DeleteProgram(program);
    return 0;
}

constexpr const char* kVertexShaderSource = R"(#version 120
varying vec2 v_texcoord;
void main() {
    gl_Position = gl_Vertex;
    v_texcoord = gl_MultiTexCoord0.xy;
}
)";

constexpr const char* kYuv420FragmentShaderSource = R"(#version 120
uniform sampler2D texY;
uniform sampler2D texU;
uniform sampler2D texV;
uniform sampler3D texLut3D;
uniform vec4 coeffR;
uniform vec4 coeffG;
uniform vec4 coeffB;
uniform vec4 colorConfig0;
varying vec2 v_texcoord;

vec3 decodeGamma22(vec3 value) {
    return pow(max(value, vec3(0.0)), vec3(2.2));
}

vec3 encodeGamma22(vec3 value) {
    return pow(max(value, vec3(0.0)), vec3(1.0 / 2.2));
}

vec3 decodePq(vec3 value) {
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    vec3 vp = pow(max(value, vec3(0.0)), vec3(1.0 / m2));
    vec3 num = max(vp - vec3(c1), vec3(0.0));
    vec3 den = max(vec3(c2) - vec3(c3) * vp, vec3(1e-6));
    return pow(num / den, vec3(1.0 / m1));
}

vec3 decodeHlg(vec3 value) {
    vec3 lower = (value * value) / 3.0;
    vec3 upper = (exp((value - 0.55991073) / 0.17883277) + 0.28466892) / 12.0;
    bvec3 cutoff = lessThanEqual(value, vec3(0.5));
    return vec3(cutoff.x ? lower.x : upper.x,
                cutoff.y ? lower.y : upper.y,
                cutoff.z ? lower.z : upper.z);
}

vec3 bt2020ToBt709(vec3 value) {
    return mat3(1.6605, -0.1246, -0.0182,
                -0.5876, 1.1329, -0.1006,
                -0.0728, -0.0083, 1.1187) * value;
}

vec3 applyLut(vec3 value) {
    int lut_enabled = int(colorConfig0.w + 0.5);
    vec3 clamped_value = clamp(value, 0.0, 1.0);
    if (lut_enabled == 0) {
        return clamped_value;
    }
    return clamp(texture3D(texLut3D, clamped_value).rgb, 0.0, 1.0);
}

vec3 postProcessRgb(vec3 encoded_rgb) {
    int transfer_mode = int(colorConfig0.x + 0.5);
    int gamut_mode = int(colorConfig0.y + 0.5);
    int hdr_output_mode = int(colorConfig0.z + 0.5);
    vec3 working = max(encoded_rgb, vec3(0.0));
    bool linearized = false;
    if (transfer_mode == 1) {
        working = decodePq(working) * (10000.0 / 203.0);
        linearized = true;
    } else if (transfer_mode == 2) {
        working = decodeHlg(working) * (1000.0 / 203.0);
        linearized = true;
    }
    if (transfer_mode != 0 && hdr_output_mode == 1) {
        return applyLut(clamp(max(encoded_rgb, vec3(0.0)), 0.0, 1.0));
    }
    if (gamut_mode == 1) {
        if (!linearized) {
            working = decodeGamma22(working);
            linearized = true;
        }
        working = max(bt2020ToBt709(working), vec3(0.0));
    }
    if (transfer_mode != 0) {
        if (!linearized) {
            working = decodeGamma22(working);
            linearized = true;
        }
        working = working / (vec3(1.0) + working);
    }
    if (linearized) {
        return applyLut(clamp(encodeGamma22(working), 0.0, 1.0));
    }
    return applyLut(clamp(working, 0.0, 1.0));
}

void main() {
    float y = texture2D(texY, v_texcoord).r;
    float u = texture2D(texU, v_texcoord).r;
    float v = texture2D(texV, v_texcoord).r;
    vec4 yuv = vec4(y, u, v, 1.0);
    vec3 rgb = vec3(dot(yuv, coeffR), dot(yuv, coeffG), dot(yuv, coeffB));
    gl_FragColor = vec4(postProcessRgb(rgb), 1.0);
}
)";

constexpr const char* kNv12FragmentShaderSource = R"(#version 120
uniform sampler2D texY;
uniform sampler2D texUV;
uniform sampler3D texLut3D;
uniform vec4 coeffR;
uniform vec4 coeffG;
uniform vec4 coeffB;
uniform vec4 colorConfig0;
varying vec2 v_texcoord;

vec3 decodeGamma22(vec3 value) {
    return pow(max(value, vec3(0.0)), vec3(2.2));
}

vec3 encodeGamma22(vec3 value) {
    return pow(max(value, vec3(0.0)), vec3(1.0 / 2.2));
}

vec3 decodePq(vec3 value) {
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    vec3 vp = pow(max(value, vec3(0.0)), vec3(1.0 / m2));
    vec3 num = max(vp - vec3(c1), vec3(0.0));
    vec3 den = max(vec3(c2) - vec3(c3) * vp, vec3(1e-6));
    return pow(num / den, vec3(1.0 / m1));
}

vec3 decodeHlg(vec3 value) {
    vec3 lower = (value * value) / 3.0;
    vec3 upper = (exp((value - 0.55991073) / 0.17883277) + 0.28466892) / 12.0;
    bvec3 cutoff = lessThanEqual(value, vec3(0.5));
    return vec3(cutoff.x ? lower.x : upper.x,
                cutoff.y ? lower.y : upper.y,
                cutoff.z ? lower.z : upper.z);
}

vec3 bt2020ToBt709(vec3 value) {
    return mat3(1.6605, -0.1246, -0.0182,
                -0.5876, 1.1329, -0.1006,
                -0.0728, -0.0083, 1.1187) * value;
}

vec3 applyLut(vec3 value) {
    int lut_enabled = int(colorConfig0.w + 0.5);
    vec3 clamped_value = clamp(value, 0.0, 1.0);
    if (lut_enabled == 0) {
        return clamped_value;
    }
    return clamp(texture3D(texLut3D, clamped_value).rgb, 0.0, 1.0);
}

vec3 postProcessRgb(vec3 encoded_rgb) {
    int transfer_mode = int(colorConfig0.x + 0.5);
    int gamut_mode = int(colorConfig0.y + 0.5);
    int hdr_output_mode = int(colorConfig0.z + 0.5);
    vec3 working = max(encoded_rgb, vec3(0.0));
    bool linearized = false;
    if (transfer_mode == 1) {
        working = decodePq(working) * (10000.0 / 203.0);
        linearized = true;
    } else if (transfer_mode == 2) {
        working = decodeHlg(working) * (1000.0 / 203.0);
        linearized = true;
    }
    if (transfer_mode != 0 && hdr_output_mode == 1) {
        return applyLut(clamp(max(encoded_rgb, vec3(0.0)), 0.0, 1.0));
    }
    if (gamut_mode == 1) {
        if (!linearized) {
            working = decodeGamma22(working);
            linearized = true;
        }
        working = max(bt2020ToBt709(working), vec3(0.0));
    }
    if (transfer_mode != 0) {
        if (!linearized) {
            working = decodeGamma22(working);
            linearized = true;
        }
        working = working / (vec3(1.0) + working);
    }
    if (linearized) {
        return applyLut(clamp(encodeGamma22(working), 0.0, 1.0));
    }
    return applyLut(clamp(working, 0.0, 1.0));
}

void main() {
    float y = texture2D(texY, v_texcoord).r;
    vec4 uv_sample = texture2D(texUV, v_texcoord);
    vec4 yuv = vec4(y, uv_sample.r, uv_sample.a, 1.0);
    vec3 rgb = vec3(dot(yuv, coeffR), dot(yuv, coeffG), dot(yuv, coeffB));
    gl_FragColor = vec4(postProcessRgb(rgb), 1.0);
}
)";

constexpr const char* kRgbFragmentShaderSource = R"(#version 120
uniform sampler2D texRgb;
uniform sampler3D texLut3D;
uniform vec4 colorConfig0;
varying vec2 v_texcoord;

vec3 applyLut(vec3 value) {
    int lut_enabled = int(colorConfig0.w + 0.5);
    vec3 clamped_value = clamp(value, 0.0, 1.0);
    if (lut_enabled == 0) {
        return clamped_value;
    }
    return clamp(texture3D(texLut3D, clamped_value).rgb, 0.0, 1.0);
}

void main() {
    vec3 rgb = texture2D(texRgb, v_texcoord).rgb;
    gl_FragColor = vec4(applyLut(rgb), 1.0);
}
)";

}  // namespace gl_detail

}  // namespace vp::render
