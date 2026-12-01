# 重点模块实现详解

本目录在 `doc/` 总体技术文档的基础上，进一步说明重要模块在代码中的具体位置、函数调用过程、线程与资源关系，以及修改时最需要关注的实现约束。

## 文档导航

| 文档 | 重点实现 |
| --- | --- |
| [01-player-lifecycle.md](01-player-lifecycle.md) | 播放会话状态机，open/play/pause/seek/stop/close |
| [02-threading-sync-eof.md](02-threading-sync-eof.md) | 五类工作线程、队列、时间线、A/V 同步、drain 和 EOF |
| [03-demux-decode-audio.md](03-demux-decode-audio.md) | Demux、软硬解回退、帧转换、重采样和音频输出 |
| [04-renderer-backends.md](04-renderer-backends.md) | RendererFactory、SDL/D3D11/OpenGL/Vulkan 的具体路径 |
| [05-subtitle-implementation.md](05-subtitle-implementation.md) | 外挂/内嵌字幕、ASS、位图、字体、时间线和 overlay |
| [06-filters-plugins-streaming.md](06-filters-plugins-streaming.md) | 滤镜、插件和流媒体组件的实现与当前接入边界 |
| [07-application-assembly.md](07-application-assembly.md) | main、配置、热键、播放列表和应用装配过程 |
| [08-critical-implementation-points.md](08-critical-implementation-points.md) | 重点实现清单、风险等级和修改验证矩阵 |
| [09-data-types-and-design.md](09-data-types-and-design.md) | 核心数据类型、字段单位、所有权、线程传递方式和设计作用 |
| [10-thread-model.md](10-thread-model.md) | 完整线程拓扑、生产者/消费者数量、队列背压和生命周期同步 |
| [11-video-decoding-flow.md](11-video-decoding-flow.md) | 从文件路径到 VideoFrame 的纯视频解码调用链、数据变化和 Scheduler 驱动过程 |

## 最重要的代码区域

| 优先级 | 模块 | 原因 |
| --- | --- | --- |
| P0 | `PlayerCore` 生命周期与 seek | 控制全部资源和线程，错误顺序会导致死锁、旧帧泄漏或状态错乱 |
| P0 | Scheduler、队列与 timeline serial | 决定并发正确性、背压、flush、drain 和 EOF |
| P0 | AudioPlayer 与 A/V 时钟 | 实时线程和音画同步核心，错误会造成卡顿、漂移或 underrun |
| P1 | Decoder/Renderer fallback | 决定跨平台可用性、硬解直通和软件回退 |
| P1 | 字幕加载与 overlay | 同时涉及 FFmpeg、ASS、字体、时间线和后端差异 |
| P1 | renderer 资源生命周期 | SDL/OpenGL 有额外渲染线程，D3D11/Vulkan 有设备同步约束 |
| P2 | 滤镜和插件 | 当前接入不完整，但未来启用时存在像素格式和 DLL 生命周期风险 |
| P2 | streaming 基础设施 | 当前主要用于诊断，不应误接为完整在线播放链 |

## 使用方式

定位问题时先从现象选择文档：状态或 seek 问题看生命周期；卡顿、丢帧、EOF 看线程同步；黑屏或后端失败看渲染；无声或不同步看媒体音频；字幕样式和切轨看字幕实现。每篇末尾均提供修改时的检查清单。

阅读具体执行过程时，应同时关注各篇的“操作的数据类型”章节。项目刻意使用不同数据语义：控制状态使用值快照，压缩包使用独占移动所有权，视频帧转移 `AVFrame` 所有权，音频帧持有独立 PCM 字节，renderer/filter 接口则以明确的借用参数工作。
