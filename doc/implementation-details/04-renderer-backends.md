# Renderer 后端具体实现

## 1. 所属代码

- 抽象：[include/render/video_renderer.h](../../include/render/video_renderer.h)
- 工厂：[include/render/renderer_factory.h](../../include/render/renderer_factory.h)、[src/render/renderer_factory.cpp](../../src/render/renderer_factory.cpp)
- SDL：[include/render/sdl_video_renderer.h](../../include/render/sdl_video_renderer.h)、[src/render/sdl_video_renderer.cpp](../../src/render/sdl_video_renderer.cpp)、[src/display.cpp](../../src/display.cpp)
- D3D11：[include/render/d3d11_video_renderer.h](../../include/render/d3d11_video_renderer.h)、[src/render/d3d11_video_renderer.cpp](../../src/render/d3d11_video_renderer.cpp)
- OpenGL：[include/render/opengl_video_renderer.h](../../include/render/opengl_video_renderer.h)、[src/render/opengl_video_renderer.cpp](../../src/render/opengl_video_renderer.cpp)
- Vulkan：[include/render/vulkan_video_renderer.h](../../include/render/vulkan_video_renderer.h)、[src/render/vulkan_video_renderer.cpp](../../src/render/vulkan_video_renderer.cpp)
- Overlay：[include/render/render_overlay_sink.h](../../include/render/render_overlay_sink.h)

## 2. 候选选择和初始化

PlaybackStrategy 生成 renderer 候选，PlayerCore 在 open 中逐项执行支持检查、Factory 创建和 init。失败只影响当前候选，全部失败才使 open 失败。

这属于打开阶段回退。运行时设备丢失、present 失败或 direct path 失效目前不会自动切换另一个 renderer，因此后端错误处理必须明确是丢当前帧、停止播放还是失败会话。

## 2.1 操作的数据类型与设计作用

| 类型 | 所有权/内容 | 设计作用 |
| --- | --- | --- |
| `VideoRendererType` | SoftwareSDL、D3D11、OpenGL、Vulkan 枚举 | 用稳定枚举连接配置、策略、工厂和 diagnostics，避免上层依赖具体 renderer 类 |
| `VideoRendererConfig` | 像素 width/height 和窗口 title 的值对象 | 为所有后端提供最小公共初始化契约，后端私有设备参数留在实现内部 |
| `VideoRendererPtr` | `unique_ptr<IVideoRenderer>` | PlayerCore 独占当前 renderer，candidate 失败或 close 时释放顺序明确 |
| `VideoFrame const&` | renderer 调用期借用；内部 `AVFrame::format` 可为软件或硬件格式 | 接口不强制复制，具体后端可按资源模型选择 `av_frame_ref`、深拷贝或调用期上传 |
| `AVPixelFormat` | FFmpeg 软件/硬件像素格式枚举 | `supportsNativeFrameFormat` 和 `supportsDirectFrameFormat` 用统一格式类型协商零拷贝或转换路径 |
| `RendererDiagnostics` | 复制字节/耗时、present、HDR、interop、ICC/LUT 等值快照 | 以跨后端统一快照暴露运行行为，不让诊断代码读取 renderer 内部可变资源 |
| `SubtitleItem` vector | overlay 接口借用，后端复制为自身快照 | PlayerCore 负责时序与选择，renderer 只保留可安全跨线程渲染的显示数据 |
| `nativeDeviceHandle()` | 无所有权平台句柄 | 允许硬解复用 renderer 设备，但不转移设备所有权，避免 decoder 错误释放窗口设备 |

借用 `VideoFrame const&` 而不统一接管所有权，是为了兼容四种差异很大的后端：D3D11 可增加 FFmpeg frame 引用，OpenGL 软件路径需要复制，SDL/Vulkan 可在调用期读取。所有权决策留给最了解设备同步方式的后端。

## 3. Software SDL 路径

SdlVideoRenderer 包装 Display。Display 接收 YUV420P/NV12：正常正 stride 帧可保留 AVFrame 引用，负 stride 或不适合直接引用时深拷贝。

Display 有独立 render thread，负责更新 SDL texture、计算等比显示区域、绘制字幕/控件并 `SDL_RenderPresent()`。因此实际链路中同时存在 Scheduler render thread 和 Display render thread，前者提交，后者拥有 SDL 呈现循环。

重点：关闭时先停止 Scheduler 提交，再停止/等待 Display render thread。否则 renderer thread 可能读取已释放帧或窗口资源。

## 4. D3D11 路径

D3D11 renderer 主要在调用线程同步处理。`renderFrame()` 缓存 AVFrame 引用，`present()` 在 render mutex 下完成 shader、overlay、D2D 字幕和 swapchain present。

两类输入路径：

- Native hardware path：NV12/P010/P016 D3D11 decoder surface，通过 plane SRV 直接采样。
- Software path：软件 YUV420P 三平面上传并渲染。

它可以向 decoder 暴露原生 `ID3D11Device`，形成 D3D11VA 共享设备。HDR 路径会选择 FP16 swapchain、DXGI color space，并设置 HDR10 metadata。

需要注意：direct rendering 运行中创建 SRV 失败后可能永久关闭当前会话的 direct path，但当前失败帧不会自动重新走 copy-back，可能产生空帧。修改时应考虑对同一帧的可靠降级。

## 5. OpenGL 路径

OpenGL renderer 有独立 render thread，并由该线程拥有 GL context。提交线程对软件帧平面深拷贝到 pending frame；Windows D3D11 interop 路径可以保留 AVFrame 引用。

render thread 执行 texture 创建/上传、shader 色彩转换、字幕 overlay 和 swap。`present()` 可等待 submission id 被真正呈现，并有超时保护。

色彩管线根据 frame range、matrix、transfer 和 primaries 构建，支持 PQ/HLG tone mapping、BT.2020 到 BT.709、3D LUT、手动 ICC 或显示器 ICC。

重点：高分辨率和高位深软件帧的逐平面深拷贝会产生显著内存带宽压力；GL context 只能在拥有线程使用；停止顺序必须让提交者先退出。

## 6. Vulkan 路径

当前 Vulkan renderer 不是原生 YUV 或 GPU decode surface 路径。`renderFrame()` 使用 swscale 把视频缩放并转换成窗口大小 RGBA；`present()` 再复制 vector、映射 staging memory、memcpy、录制命令并提交 present。

这条路径每帧包含 CPU 色彩转换、大块内存复制和 fence 同步，性能成本高于理想 Vulkan 视频路径。当前 overlay 和多数播放控制能力也不如 D3D11/OpenGL 完整。

改进方向应是保留 YUV plane、GPU shader 转换、持久化 staging/ring buffer、减少每帧 allocation/copy，并补齐结构化字幕和输入请求。

## 7. 输入和事件线程

各 renderer 实现 `IPlaybackInputSource`，把窗口事件转换为一次性消费请求。`PlayerCore::pumpEvents()` 必须在 renderer 初始化线程运行；多个后端有 thread-id guard，跨线程调用会忽略事件。

新增 UI 线程或外部控制器时，不应直接从任意线程调用窗口事件 API。可把控制命令排入核心控制线程，或实现独立线程安全输入适配器。

## 8. Overlay 和字幕能力

D3D11/OpenGL 对结构化 SubtitleItem、动画和 bitmap subtitle 支持较完整。SDL/Vulkan 虽实现 overlay 接口，但高级 ASS、位图和动画能力可能降级或缺失。

Renderer 只负责绘制已经选定的活动字幕和轨道状态；轨道选择、字幕延迟和活动时间线属于 PlayerCore/subtitle 模块。

## 9. 截图实现边界

截图由 PlayerCore 对缓存源 AVFrame 做硬件下载和 `sws_scale(...RGB24)` 后落盘，不读取 renderer backbuffer。因此截图通常不包含字幕、OSD、ICC/LUT、HDR presentation 或 renderer tone mapping。

如果目标是“所见即所得截图”，应在 renderer 定义 backbuffer capture 接口，并分别处理 GPU readback、色彩空间和 overlay 后图像。

## 10. 修改时重点检查

- renderer init 失败是否可安全尝试下一候选。
- Scheduler 和 renderer 自有线程的停止顺序。
- AVFrame 引用、GPU resource 和设备 context 的释放顺序。
- direct path 运行中失败是否能对当前帧回退。
- resize、全屏、设备丢失和窗口关闭是否在正确线程处理。
- 高位深、HDR、range/matrix/transfer 和截图色彩是否一致。
- 各后端字幕、热键、拖放和 diagnostics 能力是否明确标记差异。
