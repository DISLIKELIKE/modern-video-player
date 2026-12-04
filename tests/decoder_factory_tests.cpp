#include "decoder/decoder_factory.h"
#include "platform/hw_device_factory.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using vp::decoder::DecoderBackend;
using vp::decoder::DecoderFactory;
using vp::decoder::DecoderSelectionContext;

void expect(bool condition, const std::string& what) {
    if (!condition) {
        throw std::runtime_error(what);
    }
}

vp::platform::PlatformCapabilities windowsCapabilities() {
    vp::platform::PlatformCapabilities capabilities{};
    capabilities.platform = vp::platform::PlatformKind::Windows;
    capabilities.decoder_support = {
        {DecoderBackend::D3D11VA, true, true, true, 100},
        {DecoderBackend::Software, true, true, false, 10},
    };
    return capabilities;
}

std::vector<DecoderBackend> order(const std::string& codec, bool prefer_hardware) {
    DecoderSelectionContext context{};
    context.codec_name = codec;
    context.prefer_hardware = prefer_hardware;
    context.platform_capabilities = windowsCapabilities();
    return DecoderFactory::selectBackendOrder(context);
}

std::vector<std::string> codecsOf(DecoderBackend backend) {
    vp::platform::PlatformCapabilities capabilities{};
    capabilities.decoder_support = {{backend, true, true, backend != DecoderBackend::Software, 50}};
    const auto probed = DecoderFactory::probeCapabilities(capabilities);
    return probed.empty() ? std::vector<std::string>{} : probed.front().supported_codecs;
}

}  // namespace

int main() {
    int cases = 0;
    try {
        std::cout << "[解码器选择测试][开始] 后端顺序与描述表" << std::endl;
        const std::vector<DecoderBackend> hw_first = {DecoderBackend::D3D11VA, DecoderBackend::Software};
        const std::vector<DecoderBackend> software_only = {DecoderBackend::Software};

        expect(order("h264", true) == hw_first, "h264 偏好硬解时应为 D3D11VA, Software");
        ++cases;
        expect(order("h264", false) == software_only, "h264 不偏好硬解时应只有 Software");
        ++cases;
        expect(order("mpeg2video", true) == software_only, "表外编码应由软件解码兜底");
        ++cases;
        expect(order("H264", true) == order("h264", true), "编码名应大小写无关");
        ++cases;

        expect(std::string(DecoderFactory::backendName(DecoderBackend::Software)) == "Software", "Software 名称");
        expect(std::string(DecoderFactory::backendName(DecoderBackend::CUDA)) == "CUDA", "CUDA 名称");
        expect(std::string(DecoderFactory::backendName(DecoderBackend::D3D11VA)) == "D3D11VA", "D3D11VA 名称");
        expect(std::string(DecoderFactory::backendName(DecoderBackend::DXVA2)) == "DXVA2", "DXVA2 名称");
        expect(std::string(DecoderFactory::backendName(DecoderBackend::VAAPI)) == "VAAPI", "VAAPI 名称");
        expect(std::string(DecoderFactory::backendName(DecoderBackend::VideoToolbox)) == "VideoToolbox", "VideoToolbox 名称");
        expect(std::string(DecoderFactory::backendName(static_cast<DecoderBackend>(99))) == "Unknown", "未知后端名称");
        ++cases;

        using Codecs = std::vector<std::string>;
        expect(codecsOf(DecoderBackend::D3D11VA) == Codecs{"h264", "hevc", "vp9", "av1"}, "D3D11VA 编码表");
        expect(codecsOf(DecoderBackend::DXVA2) == Codecs{"h264", "hevc", "vp9"}, "DXVA2 编码表");
        expect(codecsOf(DecoderBackend::VAAPI) == Codecs{"h264", "hevc", "vp9", "av1"}, "VAAPI 编码表");
        expect(codecsOf(DecoderBackend::VideoToolbox) == Codecs{"h264", "hevc", "vp9"}, "VideoToolbox 编码表");
        expect(codecsOf(DecoderBackend::Software) == Codecs{"h264", "hevc", "vp9", "av1", "aac", "mp3", "opus"}, "Software 编码表");
        expect(codecsOf(DecoderBackend::CUDA).empty(), "CUDA 编码表应为空");
        ++cases;

        {
            vp::platform::HardwareDeviceCreateResult result{};
            const vp::render::NativeDeviceView null_handle{vp::render::NativeDeviceKind::D3D11, nullptr};
            const bool ok = vp::platform::HwDeviceFactory::createHardwareDeviceContext(
                {DecoderBackend::D3D11VA, null_handle, nullptr}, &result);
            expect(!ok && !result.device_context, "D3D11 视图句柄为空时应失败");
            expect(result.detail == "native-device-kind-mismatch", "失败原因应为 native-device-kind-mismatch，实际=" + result.detail);

            vp::platform::HardwareDeviceCreateResult unknown_result{};
            int dummy = 0;
            const vp::render::NativeDeviceView unknown_kind{static_cast<vp::render::NativeDeviceKind>(99), &dummy};
            const bool unknown_ok = vp::platform::HwDeviceFactory::createHardwareDeviceContext(
                {DecoderBackend::D3D11VA, unknown_kind, nullptr}, &unknown_result);
            expect(!unknown_ok && unknown_result.detail == "native-device-kind-mismatch", "未知设备类型不得被当作 D3D11 使用");
        }
        ++cases;
    } catch (const std::exception& ex) {
        std::cerr << "[解码器选择测试][失败] 已通过用例=" << cases << "；原因=" << ex.what() << std::endl;
        return 1;
    }
    std::cout << "[解码器选择测试][完成] 结果=通过；用例数=" << cases << std::endl;
    return 0;
}