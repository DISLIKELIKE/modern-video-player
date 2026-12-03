#include "core/playback_strategy.h"

#include <cstdlib>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using vp::core::PlaybackOpenPlan;
using vp::core::PlaybackOpenRequest;
using vp::core::PlaybackStrategy;
using vp::render::VideoRendererType;

std::optional<std::string> readEnv(const char* key) {
#if defined(_WIN32)
    char* value = nullptr;
    size_t length = 0;
    if (_dupenv_s(&value, &length, key) != 0 || !value) {
        return std::nullopt;
    }
    std::string copy(value);
    std::free(value);
    return copy;
#else
    const char* value = std::getenv(key);
    return value ? std::optional<std::string>(value) : std::nullopt;
#endif
}

void writeEnv(const char* key, const std::optional<std::string>& value) {
#if defined(_WIN32)
    _putenv_s(key, value ? value->c_str() : "");
#else
    if (value) {
        setenv(key, value->c_str(), 1);
    } else {
        unsetenv(key);
    }
#endif
}

class EnvClearGuard {
public:
    explicit EnvClearGuard(const char* key) : key_(key), saved_(readEnv(key)) {
        writeEnv(key_, std::nullopt);
    }
    ~EnvClearGuard() {
        writeEnv(key_, saved_);
    }
    EnvClearGuard(const EnvClearGuard&) = delete;
    EnvClearGuard& operator=(const EnvClearGuard&) = delete;

private:
    const char* key_;
    std::optional<std::string> saved_;
};

PlaybackOpenRequest windowsRequest() {
    PlaybackOpenRequest request{};
    request.media_info.video_stream_idx = 0;
    request.video_codec_name = "h264";
    request.platform_capabilities.platform = vp::platform::PlatformKind::Windows;
    request.platform_capabilities.renderer_support = {
        {VideoRendererType::D3D11, true, true, 100},
        {VideoRendererType::SoftwareSDL, true, true, 80},
        {VideoRendererType::OpenGL, true, true, 20},
    };
    return request;
}

void expect(bool condition, const std::string& what) {
    if (!condition) {
        throw std::runtime_error(what);
    }
}

void expectReason(const PlaybackOpenPlan& plan, const std::string& expected) {
    expect(plan.renderer_plan_reason == expected,
           "renderer_plan_reason 不符；期望=" + expected + "；实际=" + plan.renderer_plan_reason);
}

}  // namespace

int main() {
    int cases = 0;
    try {
        EnvClearGuard renderer_env("MVP_RENDERER_BACKEND");
        EnvClearGuard hint_env("MVP_D3D11_DRIVER_HINT");
        std::cout << "[播放策略测试][开始] 渲染器候选顺序" << std::endl;

        {
            PlaybackOpenRequest request = windowsRequest();
            request.preferences.renderer_override = VideoRendererType::OpenGL;
            const PlaybackOpenPlan plan = PlaybackStrategy::buildOpenPlan(request);
            expect(!plan.renderer_candidates.empty() && plan.renderer_candidates.front() == VideoRendererType::OpenGL,
                   "显式覆盖 OpenGL 时首项应为 OpenGL");
            expectReason(plan, "renderer-override-env");
            ++cases;
        }
        {
            const PlaybackOpenPlan plan = PlaybackStrategy::buildOpenPlan(windowsRequest());
            const std::vector<VideoRendererType> expected = {
                VideoRendererType::D3D11, VideoRendererType::SoftwareSDL, VideoRendererType::OpenGL};
            expect(plan.renderer_candidates == expected, "无覆盖时应按平台默认顺序 D3D11, SoftwareSDL, OpenGL");
            expectReason(plan, "platform-default-order");
            ++cases;
        }
        {
            PlaybackOpenRequest request = windowsRequest();
            request.preferences.d3d11_driver_hint = std::string("software");
            const PlaybackOpenPlan plan = PlaybackStrategy::buildOpenPlan(request);
            expect(!plan.renderer_candidates.empty() &&
                       plan.renderer_candidates.front() == VideoRendererType::SoftwareSDL,
                   "d3d11 驱动提示 software 时首项应为 SoftwareSDL");
            expectReason(plan, "d3d11-driver-hint-software");
            ++cases;
        }
    } catch (const std::exception& ex) {
        std::cerr << "[播放策略测试][失败] 已通过用例=" << cases << "；原因=" << ex.what() << std::endl;
        return 1;
    }
    std::cout << "[播放策略测试][完成] 结果=通过；用例数=" << cases << std::endl;
    return 0;
}
