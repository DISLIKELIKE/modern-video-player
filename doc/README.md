# Modern Video Player 技术文档

本文档集基于当前源码、构建脚本和配置文件整理，面向需要理解、维护或扩展播放器的开发者。项目使用 C++17，核心依赖 FFmpeg 与 SDL2，并按平台提供 D3D11、OpenGL、Vulkan 等渲染路径。

## 文档导航

| 文档 | 内容 |
| --- | --- |
| [01-architecture-overview.md](01-architecture-overview.md) | 总体架构、组件关系、生命周期和数据流 |
| [02-core-runtime.md](02-core-runtime.md) | `VideoPlayer`、`PlayerCore`、Scheduler、Clock、队列和线程模型 |
| [03-media-audio-decoder.md](03-media-audio-decoder.md) | Demux、解码策略、音频输出、帧模型和媒体能力 |
| [04-rendering.md](04-rendering.md) | Renderer 抽象、SDL/D3D11/OpenGL/Vulkan 后端、输入与色彩输出 |
| [05-subtitles.md](05-subtitles.md) | 外挂/内嵌/位图字幕、ASS、字体、时间线和渲染集成 |
| [06-application-services.md](06-application-services.md) | 配置、热键、播放列表、日志、UI 骨架和入口装配 |
| [07-extensions-and-streaming.md](07-extensions-and-streaming.md) | 滤镜、插件、HTTP、HLS、DASH 和 ABR 基础设施 |
| [08-build-platform.md](08-build-platform.md) | CMake、平台能力、外部依赖、功能开关和打包边界 |
| [09-validation-and-maintenance.md](09-validation-and-maintenance.md) | 验证体系、诊断 CLI、维护建议、已知限制和扩展步骤 |
| [implementation-details/README.md](implementation-details/README.md) | 重点模块的函数级实现过程、源码位置、线程资源关系和风险清单 |
| [11-audio-video-interview-guide.md](11-audio-video-interview-guide.md) | 音视频开发面试知识地图、项目讲解模板、高频追问和简历表达 |
| [12-interview-code-walkthrough.md](12-interview-code-walkthrough.md) | 面试必须理解的源码模块、关键函数和带注释的简化代码块 |
| [13-platform-api-guide.md](13-platform-api-guide.md) | API、平台 API 和 API 细节定义，以及 FFmpeg/SDL/D3D11/OpenGL/Vulkan 掌握层级 |

## 架构结论

- `VideoPlayer` 是稳定的应用层门面，主要把公开 API 转发给 `core::PlayerCore`。
- `core::PlayerCore` 是播放会话、资源、状态机和工作线程的所有者。
- `Demuxer` 产生压缩包，`Scheduler` 驱动音视频解码及视频渲染，独立音频消费线程把 PCM 提交给 `AudioPlayer`。
- 音频设备可用时采用音频主时钟；无音频输出时采用视频主时钟。
- 渲染由 `render::IVideoRenderer` 统一抽象，后端按能力和偏好候选链逐项回退。
- 字幕是主播放链的一部分；流媒体解析、插件管理和皮肤系统目前主要是基础设施或诊断能力。
- `Display` 仍参与构建，但当前 `PlayerCore` 主链使用 `IVideoRenderer`，维护时不应把二者视为同一个显示路径。

## 源码范围

```text
src/main.cpp                    应用入口、CLI、播放列表循环和诊断命令
include/video_player.h          对外播放器门面
include/core/ + src/core/       播放核心、调度、时钟、帧和线程
include/render/ + src/render/   渲染抽象与平台后端
include/subtitle/ + src/subtitle/ 字幕解析、选择、字体和时间线
include/filters/ + src/filters/ 滤镜接口、注册表和管线
include/platform/ + src/platform/ 平台能力与硬件设备
include/streaming/ + src/streaming/ 流媒体基础设施
```

## 阅读顺序

首次接触项目时，建议先读架构总览，再读核心运行时和媒体管线。定位画面问题时转到渲染文档；定位音画同步、seek 或 EOF 问题时重点查看核心运行时；定位字幕样式或轨道问题时查看字幕文档。
