#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "core/frame.h"
#include "render/native_device_view.h"

namespace vp::render {

enum class VideoRendererType {
    Auto,
    SoftwareSDL,
    D3D11,
    OpenGL,
    Vulkan
};

struct VideoRendererConfig {
    int width{0};
    int height{0};
    std::string title{"Video Player"};
};

struct DisplayCopyStats {
    uint64_t frames{0};
    uint64_t bytes{0};
    uint64_t time_us_total{0};
    uint64_t time_us_max{0};
};

struct OpenGLRendererDiagnostics {
    bool native_interop_active{false};
    bool native_interop_startup_disabled{false};
    std::string native_interop_disable_rule{"none"};
    uint64_t native_interop_frames{0};
    uint64_t native_interop_disable_events{0};
    uint64_t present_wait_timeouts{0};
    std::string present_mode_requested{"auto"};
    std::string present_mode_active{"unknown"};
    bool hdr_bridge_requested{false};
    bool hdr_bridge_active{false};
    std::string hdr_bridge_mode{"auto"};
    std::string hdr_bridge_decision{"not-evaluated"};
    bool output_lut_configured{false};
    bool output_lut_active{false};
    int output_lut_size{0};
    std::string output_lut_path;
    std::string output_lut_error;
    std::string output_lut_source{"none"};
    uint64_t output_lut_reload_count{0};
    int output_display_index{-1};
    std::string output_display_name{"unknown"};
    std::string output_display_device_name{"unknown"};
    bool output_icc_profile_available{false};
    std::string output_icc_profile_source{"none"};
    std::string output_icc_profile_path;
    std::string output_icc_profile_description{"unknown"};
    std::string output_binding_error;
};

struct D3D11RendererDiagnostics {
    bool hdr_present_requested{false};
    bool hdr_present_active{false};
    bool hdr_content_detected{false};
    std::string hdr_present_mode{"auto"};
    std::string hdr_present_decision{"not-evaluated"};
    std::string hdr_swapchain_format{"unknown"};
    std::string hdr_output_color_space{"unknown"};
    int hdr_output_display_index{-1};
    std::string hdr_output_display_name{"unknown"};
    std::string hdr_output_device_name{"unknown"};
    bool hdr_output_advanced_color_active{false};
    bool hdr_output_hdr_active{false};
    bool hdr_metadata_available{false};
    bool hdr_metadata_applied{false};
    std::string hdr_metadata_source{"none"};
    uint64_t hdr_state_reload_count{0};
    uint64_t present_count{0};
    uint64_t present_failures{0};
    uint64_t present_time_us_total{0};
    uint64_t present_time_us_max{0};
    std::string hdr_error;
};

struct RendererDiagnostics {
    DisplayCopyStats display_copy;
    OpenGLRendererDiagnostics opengl;
    D3D11RendererDiagnostics d3d11;
};

class IVideoRenderer {
public:
    virtual ~IVideoRenderer() = default;

    virtual bool init(const VideoRendererConfig& config) = 0;
    virtual void close() = 0;

    virtual void renderFrame(const core::VideoFrame& frame) = 0;
    virtual void present() = 0;
    virtual void clear() = 0;

    virtual bool supportsNativeFrameFormat(AVPixelFormat format) const {
        (void)format;
        return false;
    }

    virtual bool supportsDirectFrameFormat(AVPixelFormat format) const {
        (void)format;
        return false;
    }

    virtual NativeDeviceView nativeDeviceView() const {
        return {};
    }

    // 返回 true 表示底层图形设备已失效，只能重建；detail 可为空。
    virtual bool deviceLost(std::string* detail) const {
        (void)detail;
        return false;
    }

    virtual RendererDiagnostics getDiagnostics() const {
        return {};
    }

    virtual void resetDiagnostics() {}

    virtual const char* rendererBackendName() const = 0;
};

using VideoRendererPtr = std::unique_ptr<IVideoRenderer>;

}  // namespace vp::render
