#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "core/frame.h"
#include "render/native_device_view.h"
#include "render/renderer_types.h"

namespace vp::render {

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
