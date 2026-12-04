#pragma once

namespace vp::render {

enum class NativeDeviceKind { None, D3D11 };

struct NativeDeviceView {
    NativeDeviceKind kind{NativeDeviceKind::None};
    void* handle{nullptr};   // 借用：仅在渲染器 init 成功到 close 之间有效，禁止保存
};

}  // namespace vp::render
