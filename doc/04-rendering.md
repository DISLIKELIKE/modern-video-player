# 视频渲染

## 1. IVideoRenderer 抽象

文件：`include/render/video_renderer.h`。

`IVideoRenderer` 统一定义后端生命周期和帧提交能力。关键概念包括：

- `VideoRendererConfig`：窗口、视频尺寸和后端初始化所需配置。
- `VideoRendererType`：Software SDL、D3D11、OpenGL、Vulkan 等后端枚举。
- 初始化/关闭、提交帧、present、事件处理和全屏控制。
- `supportsNativeFrameFormat` / `supportsDirectFrameFormat`：声明像素格式和硬件帧直通能力。
- `RendererDiagnostics`：后端名称、能力、帧统计和失败诊断。

`RendererFactory` 根据类型创建后端实例；`PlayerCore` 按 `PlaybackOpenPlan` 的候选顺序逐个初始化，失败后尝试下一项。

## 2. 后端实现

| 后端 | 文件 | 主要用途 |
| --- | --- | --- |
| Software SDL | `sdl_video_renderer.*` | 通用软件回退，依赖 SDL texture/render API |
| D3D11 | `d3d11_video_renderer.*` | Windows 首选路径，可与 D3D11VA 共享设备 |
| OpenGL | `opengl_video_renderer.*` | Windows/Linux 通用 GPU 路径，包含独立诊断与色彩处理 |
| Vulkan | `vulkan_video_renderer.*` | Windows/Linux 可选路径，受 SDK/runtime 和构建开关约束 |

所有后端还实现 `input::IPlaybackInputSource` 与 `IRenderOverlaySink`，因此 renderer 不只是像素输出器，也承担窗口事件转换和字幕/OSD overlay 状态接收。

## 3. 输入接口

文件：`include/input/playback_input_source.h`。

renderer 把 SDL/平台窗口事件转换为消费式请求，例如播放暂停、seek、音量、全屏、截图或播放列表切换。`PlayerCore::pumpEvents()` 在拥有窗口的线程读取这些请求，再调用核心控制方法。

这种设计避免 core 依赖具体窗口 API，但也意味着 renderer 生命周期和事件线程具有约束。新增 headless renderer 或独立 UI 时，可以实现空输入源，或把输入源拆成外部适配器，但需要保持控制线程安全。

## 4. Overlay 接口

文件：`include/render/render_overlay_sink.h`。

`IRenderOverlaySink` 接收当前字幕项、字幕时钟、轨道目录和轨道状态。D3D11、OpenGL、Vulkan 和 SDL renderer 可以按各自能力绘制文本、ASS 样式、位图字幕及播放器提示。

字幕解析/选择属于 subtitle 和 PlayerCore，overlay sink 只负责消费已经选定的显示状态。不要在 renderer 中重新实现字幕轨道选择策略。

## 5. 色彩输出

文件：`include/render/output_color_profile.h`、`src/render/output_color_profile.cpp`。

色彩组件描述 ICC profile 摘要和 3D LUT 数据，为 OpenGL/D3D11 等后端提供输出色彩转换基础。HDR、10-bit、显示器 profile 和 LUT 的最终支持取决于具体后端及运行时设备能力。

修改色彩路径时需同时考虑：源 frame 色彩元数据、FFmpeg 像素格式、shader/texture 格式、显示输出能力、字幕 overlay 所处色彩空间和截图结果。

## 6. PlaybackStrategy 与回退

渲染优先级综合以下来源：

1. `MVP_RENDERER_BACKEND` 环境变量。
2. `player_settings.ini` 中的首选 renderer。
3. 平台默认顺序。
4. 编译时 feature switch 和运行时能力。
5. renderer 实际 `init()` 结果。

Windows 通常优先 D3D11，Linux 通常优先 Vulkan 或 OpenGL，Software SDL 是通用回退。实际选中后端必须以诊断快照或日志为准，不能仅由平台推断。

## 7. Display 的定位

文件：`include/display.h`、`src/display.cpp`。

Display 包含 SDL 窗口、帧复制、控件布局和基础文本绘制等较完整逻辑，并仍在 CMake 源文件列表中。但当前检查到的 `PlayerCore` 生产播放链使用 `render::IVideoRenderer`，没有把 Display 作为实际后端。

维护建议：

- 修复当前播放画面问题时优先定位具体 renderer。
- 若计划删除 Display，应先检查诊断入口、历史兼容和未索引调用。
- 若计划重新接入，不应绕过 RendererFactory 和 PlaybackStrategy。

## 8. 扩展新后端

新增 renderer 至少需要：实现 `IVideoRenderer`，按需实现输入和 overlay 接口；扩展 `VideoRendererType` 与 RendererFactory；增加 CMake 开关和源码条件；更新平台 capability 与 PlaybackStrategy；增加 diagnostics 和实际媒体回归；验证软件帧、目标硬件帧、字幕、截图、全屏、seek 和设备丢失。
