#pragma once

// DXGI colour-space and window-handle helpers shared by the OpenGL and D3D11 renderers (Windows only).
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

namespace vp::render::detail {

inline std::string utf8FromWide(const wchar_t* text) {
    if (!text || text[0] == L'\0') {
        return {};
    }
    const int needed = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) {
        return {};
    }
    std::string result(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), needed, nullptr, nullptr);
    return result;
}

inline bool tryGetWindowHandle(SDL_Window* window, HWND& hwnd) {
    hwnd = nullptr;
    if (!window) {
        return false;
    }
    SDL_SysWMinfo wm_info{};
    SDL_VERSION(&wm_info.version);
    if (!SDL_GetWindowWMInfo(window, &wm_info)) {
        return false;
    }
    hwnd = wm_info.info.win.window;
    return hwnd != nullptr;
}

inline const char* dxgiColorSpaceName(DXGI_COLOR_SPACE_TYPE color_space) {
    switch (color_space) {
    case DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709:
        return "rgb_full_g22_p709";
    case DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709:
        return "rgb_full_g10_p709";
    case DXGI_COLOR_SPACE_RGB_STUDIO_G22_NONE_P709:
        return "rgb_studio_g22_p709";
    case DXGI_COLOR_SPACE_RGB_STUDIO_G22_NONE_P2020:
        return "rgb_studio_g22_p2020";
    case DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020:
        return "rgb_full_pq_p2020";
    case DXGI_COLOR_SPACE_RGB_STUDIO_G2084_NONE_P2020:
        return "rgb_studio_pq_p2020";
    case DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P2020:
        return "rgb_full_g22_p2020";
    case DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_LEFT_P2020:
        return "ycbcr_studio_pq_p2020";
    case DXGI_COLOR_SPACE_YCBCR_STUDIO_GHLG_TOPLEFT_P2020:
        return "ycbcr_studio_hlg_p2020";
    case DXGI_COLOR_SPACE_YCBCR_FULL_GHLG_TOPLEFT_P2020:
        return "ycbcr_full_hlg_p2020";
    default:
        return "unknown";
    }
}

inline bool dxgiColorSpaceHdrActive(DXGI_COLOR_SPACE_TYPE color_space) {
    return color_space == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ||
           color_space == DXGI_COLOR_SPACE_RGB_STUDIO_G2084_NONE_P2020 ||
           color_space == DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_LEFT_P2020 ||
           color_space == DXGI_COLOR_SPACE_YCBCR_STUDIO_GHLG_TOPLEFT_P2020 ||
           color_space == DXGI_COLOR_SPACE_YCBCR_FULL_GHLG_TOPLEFT_P2020;
}

inline bool dxgiColorSpaceAdvancedColorActive(DXGI_COLOR_SPACE_TYPE color_space) {
    return color_space == DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709 ||
           color_space == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ||
           color_space == DXGI_COLOR_SPACE_RGB_STUDIO_G2084_NONE_P2020 ||
           color_space == DXGI_COLOR_SPACE_RGB_STUDIO_G22_NONE_P2020 ||
           color_space == DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P2020 ||
           color_space == DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_LEFT_P2020 ||
           color_space == DXGI_COLOR_SPACE_YCBCR_STUDIO_GHLG_TOPLEFT_P2020 ||
           color_space == DXGI_COLOR_SPACE_YCBCR_FULL_GHLG_TOPLEFT_P2020;
}

inline bool matchesD3D11DiagnosticsAdapter(const DXGI_ADAPTER_DESC1& desc, const D3D11DiagnosticsSnapshot& d3d11) {
    if (desc.VendorId != d3d11.vendor_id || desc.DeviceId != d3d11.device_id) {
        return false;
    }
    if (d3d11.subsystem_id != 0 && desc.SubSysId != d3d11.subsystem_id) {
        return false;
    }
    if (d3d11.revision != 0 && desc.Revision != d3d11.revision) {
        return false;
    }
    return true;
}

}  // namespace vp::render::detail

#endif  // defined(_WIN32)
