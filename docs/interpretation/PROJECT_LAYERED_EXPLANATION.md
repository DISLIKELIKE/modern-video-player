# Modern Video Player 项目分层讲解

日期：2026-07-01
范围：`CMakeLists.txt`、`include/`、`src/`、`docs/design/ARCHITECTURE.md`

## 1. 项目一句话概括

Modern Video Player 是一个基于 C++17、FFmpeg 和 SDL2 的桌面视频播放器。它已经不是一个只演示“打开视频并播放”的 demo，而是一个带有播放状态机、多线程调度、音画同步、多渲染后端、硬解策略、字幕系统、滤镜管线、插件系统、配置持久化和大量诊断命令的播放器工程。

它的核心思路是：

```text
应用入口 main.cpp
  -> VideoPlayer 门面
  -> PlayerCore 播放核心
  -> Demuxer / Decoder / Scheduler / Renderer / Audio / Subtitle
  -> FFmpeg / SDL2 / D3D11 / OpenGL / Vulkan / OS API
```

也就是说，上层负责“用户想做什么”，中间层负责“播放器状态怎么安全变化”，底层负责“具体媒体、线程、硬件和系统 API 怎么工作”。

## 2. 为什么要分层

播放器项目天然复杂，因为它同时处理这些问题：

1. 媒体容器读取和解复用。
2. 视频、音频分别解码。
3. 音频输出、视频渲染和音画同步。
4. seek、pause、stop、close、reopen 等状态切换。
5. Windows/Linux/macOS 能力差异。
6. SDL、D3D11、OpenGL、Vulkan 等后端差异。
7. SRT/ASS/内嵌字幕/位图字幕。
8. 用户输入、快捷键、播放列表、配置、诊断命令。

如果这些逻辑全部写在一个类里，后续加一个渲染后端或修一个 seek bug 都会影响整条链路。当前代码把项目拆成多层，是为了把变化点隔离开：

- 渲染后端可以换，但播放核心不应该重写。
- 硬解策略可以变，但主播放状态机不应该跟着变。
- 字幕解析可以扩展，但解码调度不应该知道 ASS 标签细节。
- CLI 检查命令可以很多，但播放器核心 API 应保持稳定。

## 3. 第一层：应用入口和 CLI 层

主要文件：

- `src/main.cpp`
- `include/config/settings_manager.h`
- `include/playlist/playlist_manager.h`
- `include/input/hotkey_manager.h`

这一层负责：

- 解析命令行参数。
- 加载和保存配置。
- 构建播放列表。
- 创建 `VideoPlayer`。
- 进入正常播放循环。
- 分发大量验证命令，例如 `--probe-file`、`--capabilities`、`--opengl-diagnostics`、`--vulkan-diagnostics`、`--settings-persistence-check`、`--subtitle-style-check`。

为什么这样实现：

`main.cpp` 不是播放器核心，它更像“应用编排层”。它知道用户从命令行传了什么、要不要跑检查、是否要加载配置、是否要播放下一项，但它不应该知道 FFmpeg 解码器怎么 flush，也不应该直接操作渲染线程。

这里的一个明显设计取舍是：`main.cpp` 很大，因为它承载了大量本地验证命令。好处是所有工程级检查都有统一入口；代价是 CLI 分发和检查代码集中在一个大文件里，阅读时需要先区分“正常播放路径”和“测试/诊断路径”。

这一层用到的技术：

- `std::filesystem`：处理路径、临时文件、插件目录、截图文件、配置文件。
- `std::optional`：配置项、快捷键解析等“可能存在，也可能不存在”的值。
- `std::chrono`：检查命令中的播放采样时长和超时控制。
- C++ lambda 和小型 helper 函数：简化大量 CLI 分支中的重复逻辑。

## 4. 第二层：VideoPlayer 门面层

主要文件：

- `include/video_player.h`
- `src/video_player.cpp`

`VideoPlayer` 是应用层使用播放器的稳定 API。它提供：

- `open / close`
- `play / pause / stop`
- `seek`
- 音量、倍速、音频延迟、字幕延迟
- 截图、逐帧、A-B repeat、章节跳转
- 外挂字幕和内嵌字幕选择
- 事件泵 `pumpEvents()`
- 诊断快照 `getDiagnosticsSnapshot()`

为什么要有这一层：

`PlayerCore` 内部有解码器、队列、线程、状态机、字幕、渲染器、音频设备等大量状态。应用层如果直接依赖 `PlayerCore`，会很容易把内部实现暴露出去。`VideoPlayer` 作为 facade，把复杂实现收起来，只给外部一个稳定、比较容易理解的播放器对象。

这里使用了 Facade 设计模式。

具体体现：

- `VideoPlayer` 内部用 `std::unique_ptr<core::PlayerCore>` 持有真正的播放核心。
- 构造时注册 `onStateChanged`、`onPositionChanged` 回调，把底层状态同步到门面层缓存。
- `open()` 会先把用户偏好重新应用给 `PlayerCore`，例如硬解偏好、渲染器偏好、字幕开关、音量和倍速。

为什么这样做：

用户设置可能早于媒体打开，例如先设置首选渲染器，再打开文件。门面层缓存这些偏好，打开新文件时重新应用，可以让应用层代码不必关心底层 open/close 时对象是否重建。

## 5. 第三层：播放核心层 PlayerCore

主要文件：

- `include/core/player_core.h`
- `src/core/player_core.cpp`

这是项目最核心的一层。`PlayerCore` 负责：

- 媒体打开和关闭。
- 播放状态变化。
- seek、pause、resume、stop 的副作用。
- 解封装线程、解码调度、音频消费线程。
- renderer/audio/decoder 的创建与释放。
- 字幕状态、A-B repeat、截图、章节。
- 诊断计数和运行时错误恢复。

### 5.1 状态机拆成三条线

`PlayerCore` 不是只用一个 `Playing/Paused/Stopped` 表示所有状态，而是拆成：

- `SessionState`：`Closed / Opening / Ready / Closing / Failed`
- `RunState`：`Stopped / Starting / Running / Pausing / Paused / Stopping / Ended`
- `PipelinePhase`：`Idle / Normal / Seeking / Draining / Flushing`

为什么要拆：

播放器有些状态不是同一个维度。例如“文件已经打开但暂停了”和“文件没打开”都可能不是 playing，但释放资源方式完全不同。再比如 seek 时，播放会短暂停止输出、flush 队列、重置解码器、重新启动 demux，这属于 pipeline phase，不应该和 session open/close 混在一起。

这样拆以后，代码可以更精确地表达：

- 文件生命周期是否有效。
- 播放运行态是否在跑。
- 当前流水线是否正在 seek/flush/drain。

这是一个显式状态机设计。它的主要价值是降低并发播放器里“状态看起来一样但副作用不同”的风险。

### 5.2 PlayerCore 的打开流程

`PlayerCore::open()` 的主要顺序是：

1. 关闭旧会话。
2. 创建 `Demuxer` 并打开媒体。
3. 注册媒体附件字体，扫描内嵌字幕轨道。
4. 读取 `MediaInfo`。
5. 探测平台能力：`PlatformCapabilitiesProbe::detect()`。
6. 构建播放计划：`PlaybackStrategy::buildOpenPlan()`。
7. 按候选链创建渲染器：`RendererFactory::create()`。
8. 初始化音频设备：`AudioPlayer::init()`。
9. 初始化解码器：`initDecoders(open_plan)`。
10. 配置 packet queue、frame queue、scheduler、clock。

这个流程说明 `PlayerCore` 是“执行者”，但不是所有策略都写死在里面。后端选择逻辑被放到了策略层和工厂层。

## 6. 第四层：平台能力和播放策略层

主要文件：

- `include/platform/platform_capabilities.h`
- `src/platform/platform_capabilities.cpp`
- `include/core/playback_strategy.h`
- `src/core/playback_strategy.cpp`
- `include/decoder/decoder_factory.h`
- `src/decoder/decoder_factory.cpp`
- `include/render/renderer_factory.h`
- `src/render/renderer_factory.cpp`

这一层解决的问题是：当前机器上应该优先用哪个渲染器和哪个解码器。

### 6.1 PlatformCapabilitiesProbe

`PlatformCapabilitiesProbe::detect()` 会生成：

- 当前平台：Windows、Linux、macOS 或 Unknown。
- 渲染器支持列表：是否编译进来、运行时是否可用、默认优先级。
- 解码器支持列表：是否编译进来、运行时是否可用、是否硬件加速、默认优先级。
- SDL window/audio 是否可用。

为什么这么做：

跨平台项目最怕把 `#ifdef _WIN32`、`#ifdef __linux__` 分散到业务逻辑里。当前实现把平台差异集中到 capability probe 里，上层只看结构化结果。

### 6.2 PlaybackStrategy

`PlaybackStrategy::buildOpenPlan()` 根据这些输入生成播放计划：

- 媒体信息。
- 视频 codec 名称。
- 用户是否偏好硬解。
- 用户是否指定渲染器。
- 平台能力。
- 环境变量覆盖，例如 `MVP_RENDERER_BACKEND`。

输出是：

- renderer candidate chain
- decoder candidate chain
- 是否允许硬解
- 计划原因字符串

这里使用了 Strategy 设计模式。

为什么用 Strategy：

“应该选什么后端”是一种策略，不是播放执行细节。把它从 `PlayerCore` 拆出来后，未来调整 Windows 默认 D3D11、Linux 默认 Vulkan/OpenGL、某些驱动回退规则时，不需要改动核心播放生命周期。

### 6.3 RendererFactory 和 DecoderFactory

`RendererFactory::create()` 根据 `VideoRendererType` 创建具体 renderer：

- `SoftwareSDL`
- `D3D11`
- `OpenGL`
- `Vulkan`

`DecoderFactory::selectBackendOrder()` 生成 decoder 顺序，例如硬解优先，再 fallback 到 software。

这里使用了 Factory 设计模式。

为什么用 Factory：

`PlayerCore` 不应该知道 `new D3D11VideoRenderer()` 或 `new OpenGLVideoRenderer()` 的编译条件和头文件细节。Factory 把“类型枚举 -> 具体对象”封装起来，同时结合 CMake 宏控制哪些后端真正编译可用。

## 7. 第五层：媒体输入和解码层

主要文件：

- `include/demuxer.h`
- `src/demuxer.cpp`
- `include/core/frame.h`
- `include/thread_safe_queue.h`
- `include/decoder/decoder_capability.h`
- `src/core/player_core.cpp`

这一层围绕 FFmpeg 工作。

### 7.1 Demuxer

`Demuxer` 封装：

- `AVFormatContext`
- 视频流、音频流索引
- 宽高、fps、采样率、声道、时长、章节
- `readPacket()`
- `seek()`

为什么单独封装：

FFmpeg 的 C API 资源生命周期复杂，直接暴露给上层会让调用方到处处理 `AVFormatContext`、stream index、time base。`Demuxer` 把“打开容器、找流、读包、seek”这些容器层职责集中起来。

### 7.2 解码器初始化

`PlayerCore::initDecoders()` 负责创建 FFmpeg `AVCodecContext`。视频解码器会按 `PlaybackOpenPlan` 的候选后端尝试：

1. 创建 codec context。
2. 配置线程参数。
3. 如果是硬解，尝试配置 hardware device 和 hardware frames context。
4. 调用 `avcodec_open2()`。
5. 失败则尝试下一个后端。
6. 最终保留 software decode 作为稳定 fallback。

为什么这样实现：

硬件解码不是“能编译就一定能用”。驱动、设备、codec profile、像素格式、renderer 能力都可能导致失败。所以候选链和 fallback 是必须的。

### 7.3 Frame 和 Packet 的所有权

`VideoFrame` 是 move-only 类型：

- 持有一个 `AVFrame*`。
- 禁止拷贝。
- 支持移动构造和移动赋值。
- 析构时释放内部 frame。

为什么要 move-only：

视频帧通常很大，拷贝成本高，而且 `AVFrame` 的所有权必须清晰。禁止拷贝可以避免多个对象误以为自己拥有同一个 FFmpeg frame。

这里体现了 RAII 和移动语义。

## 8. 第六层：调度、线程和同步层

主要文件：

- `include/core/scheduler.h`
- `src/core/scheduler.cpp`
- `include/core/frame_queue.h`
- `include/core/clock.h`
- `include/core/worker_thread.h`
- `include/thread_safe_queue.h`

播放器运行时的数据流是：

```text
Demuxer.readPacket()
  -> video/audio PacketQueue
  -> Scheduler video/audio decoder threads
  -> video/audio FrameQueue
  -> render thread / audio consumer thread
  -> renderer / SDL audio callback
```

### 8.1 Scheduler 的职责

`Scheduler` 启动三类工作：

- 视频解码循环。
- 音频解码循环。
- 视频渲染循环。

它不直接拥有播放器全部状态，而是通过 `SchedulerControlSnapshot` 读取当前控制快照。

为什么这样实现：

Scheduler 只需要知道“现在能不能解码、能不能渲染、当前接受哪个 timeline serial、使用什么 clock policy”。它不应该直接操作 `PlayerCore` 的复杂状态。这样可以降低双向依赖。

### 8.2 背压控制

视频和音频解码线程都会检查 frame queue 的填充比例：

- 队列接近满时暂停解码一小段时间。
- 队列下降到安全比例后继续。

为什么要背压：

如果解码速度大于渲染/播放速度，队列会一直增长，占用内存并增加延迟。背压让解码速度跟输出速度匹配。

### 8.3 音画同步

`Clock` 支持：

- Audio
- Video
- System

`Scheduler::pumpRenderOnce()` 渲染视频帧前会比较：

```text
diff = frame.pts - master_clock
```

- 如果帧早到了，就等待。
- 如果帧太晚了，就丢弃。
- 如果同步策略关闭或处于特殊 ended policy，就跳过同步。

为什么要这样做：

播放器最终要保证“用户听到的声音”和“看到的画面”在时间上尽量一致。音频通常更稳定，所以有音频设备时通常以音频 clock 为主；没有音频或音频不可用时可以用视频或系统 clock。

### 8.4 timeline serial 和 queue generation

这是项目里比较关键的难点。

seek 或 flush 时，旧 packet 和旧 frame 可能还残留在多个线程和多个队列里。如果不识别它们，就可能出现 seek 后又渲染旧画面、播放旧音频的问题。

当前代码用了两层机制：

- `TimelineSerial`：每条播放时间线一个序号，packet/frame 带着自己的 serial。
- queue `generation`：队列 clear/flush 后 generation 增加，等待中的 push/pop 可以感知队列已换代。

为什么这样实现：

多线程播放器里，不能只靠清空队列。因为另一个线程可能已经取出了旧 frame，还没来得及渲染。serial 可以在最终消费点再检查一次，确保旧数据不会进入输出。

## 9. 第七层：视频渲染和输入层

主要文件：

- `include/render/video_renderer.h`
- `include/render/sdl_video_renderer.h`
- `include/render/d3d11_video_renderer.h`
- `include/render/opengl_video_renderer.h`
- `include/render/vulkan_video_renderer.h`
- `src/render/*`
- `include/input/playback_input_source.h`
- `include/render/render_overlay_sink.h`

### 9.1 IVideoRenderer

`IVideoRenderer` 定义了渲染后端共同能力：

- `init`
- `close`
- `renderFrame`
- `present`
- `clear`
- 是否支持 native/direct frame format
- native device handle
- diagnostics
- backend name

具体实现包括：

- `SdlVideoRenderer`
- `D3D11VideoRenderer`
- `OpenGLVideoRenderer`
- `VulkanVideoRenderer`

这里使用了 Bridge/Adapter 风格的接口抽象。

为什么这样实现：

播放器核心只关心“把 frame 渲染出去”，不应该关心 SDL texture、D3D11 texture、OpenGL shader、Vulkan swapchain 的细节。统一接口让 `PlayerCore::renderFrame()` 可以用同一套流程处理所有后端。

### 9.2 渲染器同时实现输入和 overlay 接口

很多 renderer 类同时继承：

- `IVideoRenderer`
- `input::IPlaybackInputSource`
- `IRenderOverlaySink`

`PlayerCore::open()` 里通过 `dynamic_cast` 获取这些可选接口。

为什么这样做：

窗口事件和 overlay 通常和渲染窗口绑定，例如 SDL 事件、鼠标拖动进度条、字幕 overlay、播放控制条。如果完全分离，会需要额外窗口抽象。当前做法允许渲染器提供窗口相关能力，但 `PlayerCore` 仍然通过接口访问，不依赖具体 renderer 类。

### 9.3 Pimpl

`D3D11VideoRenderer` 和 `OpenGLVideoRenderer` 都有内部 `class Impl`，头文件只暴露 `std::unique_ptr<Impl>`。

这里使用了 Pimpl 习惯用法。

为什么用 Pimpl：

D3D11、DXGI、DWrite、OpenGL、Windows 头文件和平台 API 很重。把实现细节藏到 `.cpp` 里，可以减少头文件依赖、缩短重编译范围，也避免平台类型污染公共接口。

## 10. 第八层：音频输出层

主要文件：

- `include/audio_player.h`
- `src/audio_player.cpp`
- `include/audio/audio_mixer.h`
- `include/audio/audio_equalizer.h`

`AudioPlayer` 基于 SDL audio：

- 初始化音频设备。
- 维护音频队列。
- SDL audio callback 从队列取 PCM 数据。
- 支持音量、静音、暂停、恢复。
- 维护播放 PTS。

为什么音频单独成层：

音频输出有自己的线程模型。SDL audio callback 由 SDL 驱动调用，它不能被视频渲染线程阻塞。把音频输出封装成 `AudioPlayer`，可以让 `PlayerCore` 只负责提交 PCM，而不直接处理设备回调细节。

难点：

音频 PTS 既是输出进度，也是音画同步依据。如果音频设备初始化失败，播放器还要支持 video-only fallback，所以 `PlayerCore` 里会记录 audio init strategy，并根据是否有音频设备调整 clock source。

## 11. 第九层：字幕层

主要文件：

- `include/subtitle/subtitle_parser.h`
- `src/subtitle/srt_parser.cpp`
- `src/subtitle/ass_parser.cpp`
- `include/subtitle/embedded_subtitle_loader.h`
- `src/subtitle/embedded_subtitle_loader.cpp`
- `include/subtitle/subtitle_timeline.h`
- `include/subtitle/subtitle_font_registry.h`

字幕层统一成 `SubtitleItem` 模型。它支持：

- 外挂 SRT。
- 外挂 ASS/SSA。
- 内嵌字幕轨道列表和选择。
- forced / SDH / preferred language 策略。
- PGS/DVD 位图字幕。
- ASS 样式、动画、karaoke、clip、vector drawing、transform。
- 字体附件注册。

为什么这样实现：

渲染层不应该关心字幕来自 SRT 文件、ASS 文件、MKV 内嵌轨道还是 PGS 位图。统一成 `SubtitleItem` 后，渲染层只消费“当前时间点有哪些字幕项”。

这一层的难点：

- ASS 不是简单文本，它有 override tags、样式继承、动画和绘图。
- 内嵌字幕需要通过 FFmpeg stream metadata 和 codec 类型判断是否支持。
- 字幕轨道选择要考虑语言、forced、SDH、默认轨、codec 支持和用户偏好。
- 位图字幕和文本字幕的数据形态不同，但最终都要进入统一 overlay 模型。

当前代码的解决方法：

- 用 `ISubtitleParser` 抽象不同字幕文件解析器。
- 用 `EmbeddedSubtitleTrackInfo` 描述内嵌轨道。
- 用 selection policy 和 score 选择最佳字幕轨。
- 用 `SubtitleItem` 同时承载文本、样式、动画和 bitmap rects。

## 12. 第十层：滤镜和插件扩展层

主要文件：

- `include/filters/*`
- `src/filters/*`
- `include/plugin/plugin_api.h`
- `include/plugin/plugin_manager.h`
- `src/plugin/plugin_manager.cpp`

### 12.1 滤镜管线

滤镜层包含：

- `IFilter`
- `IVideoFilter`
- `IAudioFilter`
- `FilterPipeline`
- `FilterRegistry`
- 内置滤镜：brightness、contrast、saturation、volume_balance

这里使用了 Pipeline 和 Registry 模式。

为什么这样实现：

滤镜是典型可扩展功能。主播放链路只需要在合适位置调用 `filter_pipeline_.processVideo(frame)` 或 `processAudio(...)`，而不需要知道有哪些滤镜、参数是什么、谁注册的。

`FilterPipeline` 还会捕获滤镜异常并记录日志，避免一个滤镜崩掉整条播放链。

### 12.2 插件系统

插件 API 使用 C 风格导出符号：

- `vp_plugin_api_version`
- `vp_plugin_query_descriptor`
- `vp_plugin_initialize`
- `vp_plugin_shutdown`

`PluginManager` 在 Windows 用 `LoadLibraryW/GetProcAddress`，在 Linux/macOS 用 `dlopen/dlsym`。

为什么插件 API 用 C ABI：

C++ ABI 在不同编译器、编译选项和平台之间不稳定。插件接口（API 版本 2）只传递 C 结构体、函数指针和 UTF-8 字符串：宿主通过 `vp_host_api` 函数表提供日志和注册能力，插件以 `vp_video_filter_vtable` / `vp_audio_filter_vtable` 注册滤镜，宿主再包装成 `IVideoFilter` / `IAudioFilter` 代理接入滤镜注册表。工厂与每个实例共同持有动态库租约，最后一个实例销毁后才卸载动态库；同名滤镜拒绝注册。

## 13. 第十一层：配置、播放列表、流媒体和媒体能力

主要文件：

- `include/config/settings_manager.h`
- `include/playlist/playlist_manager.h`
- `include/streaming/*`
- `include/media/format_support.h`
- `src/media/format_support.cpp`

这些是播放器主链路之外的功能支撑层。

### 配置层

`SettingsManager` 读写 ini，并提供：

- `getString/getInt/getDouble/getBool`
- `setString/setInt/setDouble/setBool`

使用 `std::optional` 表达配置项不存在。

### 播放列表层

`PlaylistManager` 保存 `PlaylistItem`，支持：

- 添加、删除、清空。
- 按标题/时长排序。
- 读取/保存本地 m3u8。

### 流媒体层

`streaming/` 里有：

- HTTP downloader
- HLS manifest parser
- DASH manifest parser
- adaptive bitrate selector

当前它更像基础设施和验证能力，还不是完整在线播放主链路。

### 媒体能力层

`FormatSupport` 描述容器、codec 和目标播放规格是否适合实时播放。它用于能力查询和 CLI 评估。

## 14. 横切层：日志、诊断和验证

主要文件：

- `include/logger.h`
- `src/logger.cpp`
- `include/core/player_core.h` 中的 `DiagnosticsSnapshot`
- `src/main.cpp` 中大量 `run*Check`
- `tools/run_*.ps1`
- `tools/run_linux_mvp_checks.sh`

项目很重视诊断。`DiagnosticsSnapshot` 包含：

- audio 初始化结果。
- renderer/decoder 编译和运行时能力。
- backend 候选链和实际选择。
- fallback 原因。
- packet/frame queue generation。
- demux/decode/render 计数。
- stale packet/frame drop 计数。
- scheduler wait/backpressure/restart 计数。
- OpenGL/D3D11 HDR、present、LUT、interop 状态。

为什么这样实现：

播放器 bug 很多是时序、驱动、平台、硬件相关问题，无法只靠“函数返回 false”定位。结构化诊断快照让 CLI gate、日志和本地检查可以看到同一组事实。

## 15. 构建层和依赖

主要文件：

- `CMakeLists.txt`
- `cmake/mvp_version.h.in`
- `cmake/version_info.rc.in`

项目使用 CMake 和 C++17：

```cmake
set(CMAKE_CXX_STANDARD 17)
target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_17)
```

主要依赖：

- FFmpeg：`avformat`、`avcodec`、`avutil`、`swscale`、`swresample`
- SDL2：窗口、事件、软件渲染、音频输出
- D3D11/DXGI/DWrite：Windows 渲染、HDR、字体相关能力
- OpenGL：OpenGL 渲染后端
- Vulkan：Vulkan 渲染后端和诊断
- libass/fontconfig/freetype：Linux 字幕和字体相关能力
- Quill：可选日志依赖

CMake feature switches 包括：

- `ENABLE_D3D11_RENDERER`
- `ENABLE_OPENGL_RENDERER`
- `ENABLE_SDL_RENDERER`
- `ENABLE_VULKAN_RENDERER`
- `ENABLE_D3D11VA`
- `ENABLE_DXVA2`
- `ENABLE_VAAPI`
- `ENABLE_VIDEOTOOLBOX`

为什么用这些开关：

跨平台播放器不是每个平台都有所有后端。CMake 开关把“编译期是否包含某功能”明确化，再由运行时 capability probe 判断“当前机器是否真的可用”。

## 16. C++17 和现代 C++ 用法

项目没有追求复杂模板技巧，而是比较务实地使用 C++17 标准库能力。

### 16.1 RAII 和智能指针

典型用法：

- `std::unique_ptr<core::PlayerCore>`
- `std::unique_ptr<IVideoRenderer>`
- `std::make_unique`
- 自定义 deleter 管理 FFmpeg 对象，例如 `AVCodecContext`、`AVFormatContext`、`AVFrame`。

为什么这样用：

FFmpeg、SDL、平台 API 都有手动释放资源的要求。RAII 可以让对象析构时自动释放，减少异常、早返回和失败回滚中的泄漏风险。

### 16.2 move-only 对象

`VideoFrame` 禁止拷贝，允许移动。

为什么这样用：

视频帧所有权必须明确，而且拷贝大帧代价很高。移动语义适合在线程队列中传递帧所有权。

### 16.3 `enum class`

项目大量使用强类型枚举：

- `PlaybackState`
- `SessionState`
- `RunState`
- `PipelinePhase`
- `VideoRendererType`
- `DecoderBackend`
- `SubtitleFormat`

为什么这样用：

强类型枚举不会隐式变成整数，可以减少状态误用，也让 switch 分支更清晰。

### 16.4 `std::optional`

用于配置读取、环境变量读取、快捷键解析等。

为什么这样用：

“没有配置项”和“配置项值为空/为 0”不是同一件事。`optional` 可以表达缺失状态。

### 16.5 `std::filesystem`

用于：

- 配置路径。
- 插件目录。
- 临时文件。
- 截图文件检查。
- 媒体路径规范化。

为什么这样用：

比手写字符串拼接路径更安全，也更容易跨平台。

### 16.6 `std::atomic`、`std::mutex`、`std::condition_variable`

用于线程间状态和队列同步。

为什么这样用：

播放器至少有 demux、decode、render、audio consumer、SDL audio callback 多条执行路径。共享状态必须有明确同步策略。

### 16.7 `std::function` 和 lambda

用于：

- `PlayerCore` 的状态/位置/错误/帧渲染回调。
- `Scheduler` 的 decoder/render callback。
- 工厂函数和局部策略函数。

为什么这样用：

调度器不需要知道 `PlayerCore` 的具体类型，只要持有“如何解码一帧”“如何渲染一帧”的可调用对象即可。

### 16.8 C++17 nested namespace 和 inline constexpr

代码使用 `namespace vp::core`、`namespace vp::render` 这类嵌套命名空间写法，也使用 `inline constexpr` 定义插件 API 常量。

为什么这样用：

嵌套命名空间减少样板代码；`inline constexpr` 适合在头文件定义编译期常量，避免多重定义问题。

### 16.9 `std::scoped_lock`

seek 时会同时锁住视频和音频 codec mutex。

为什么这样用：

同时锁多个 mutex 时，`std::scoped_lock` 能降低死锁风险，并让锁的生命周期跟作用域绑定。

## 17. 主要设计模式总结

| 模式 | 代码位置 | 为什么用 |
| --- | --- | --- |
| Facade | `VideoPlayer` | 给应用层稳定 API，隐藏 `PlayerCore` 复杂性 |
| Strategy | `PlaybackStrategy` | 把后端选择策略从播放执行流程中拆出来 |
| Factory | `RendererFactory`、`DecoderFactory` | 按枚举和能力创建/选择具体后端 |
| Observer/Callback | `PlayerCore::onStateChanged` 等 | 门面层和应用层订阅状态变化 |
| Producer-Consumer | packet/frame queues + scheduler | demux、decode、render、audio 分线程协作 |
| Pipeline | `FilterPipeline`、播放数据流 | 按顺序处理视频/音频数据 |
| Registry | `FilterRegistry` | 插件或内置模块按名称注册滤镜工厂 |
| Pimpl | D3D11/OpenGL renderer | 隐藏平台实现细节，降低头文件依赖 |
| Adapter/Bridge | `IVideoRenderer`、`IPlaybackInputSource`、`IRenderOverlaySink` | 让不同后端通过统一接口接入核心 |
| RAII | frame、decoder、plugin library 等资源管理 | 避免手动释放遗漏 |

## 18. 项目里最难的地方

### 18.1 seek 和旧数据清理

难点：

seek 时多个线程可能同时持有旧 packet/frame。只清空队列不够，因为旧数据可能已经被某个线程 pop 出来了。

解决方法：

- 分配新的 `TimelineSerial`。
- packet/frame 都带 serial。
- 队列 flush 时增加 generation。
- 消费时检查当前 serial，不匹配就丢弃。
- 同时 flush FFmpeg codec buffers 和音频输出队列。

### 18.2 音画同步

难点：

视频帧渲染节奏、音频设备播放进度、系统时间三者不完全一致。解码快慢也会波动。

解决方法：

- 用 `Clock` 抽象主时钟。
- 有音频时优先以 audio clock 为主。
- scheduler 根据 `frame.pts - master_clock` 决定等待或丢帧。
- 使用 audio master policy 和 ended policy 处理特殊状态。

### 18.3 硬解和渲染后端 fallback

难点：

硬解能否使用取决于 codec、平台、驱动、GPU、FFmpeg build、渲染器能力和运行时环境。

解决方法：

- CMake 表示编译期能力。
- `PlatformCapabilitiesProbe` 表示运行时能力。
- `PlaybackStrategy` 生成候选链。
- `RendererFactory` 和 `DecoderFactory` 执行具体创建。
- 初始化失败后自动尝试下一个候选。

### 18.4 多线程生命周期

难点：

播放器 close、stop、seek、EOF、失败恢复都可能发生在不同线程运行期间。释放顺序错了可能导致崩溃或卡死。

解决方法：

- `WorkerThread` 封装启动、停止、join。
- `Scheduler` 有 protected loop 和 restart budget。
- `PlayerCore` 把 session/run/pipeline 状态分开。
- 关闭时按顺序停止线程、清空队列、关闭音频、释放 renderer、释放 decoder、关闭 demuxer。

### 18.5 字幕系统

难点：

字幕不是只有纯文本。ASS 有样式、动画、绘图、变换；内嵌字幕有轨道策略；PGS/DVD 是位图。

解决方法：

- 统一 `SubtitleItem` 数据模型。
- parser 只负责把不同来源转成统一模型。
- 轨道选择通过 policy 和 score 完成。
- 渲染层只消费当前时间点活跃的字幕项。

### 18.6 诊断可观测性

难点：

播放失败经常不是单点错误，而是平台、后端、驱动、队列、时钟共同导致。

解决方法：

- `DiagnosticsSnapshot` 集中记录关键运行事实。
- `main.cpp` 提供大量 CLI 检查入口。
- `tools/` 提供 Windows/Linux gate 脚本。
- fallback 原因、候选链、运行时可用性都进入日志和诊断输出。

## 19. 推荐阅读顺序

如果要继续深入这个项目，建议按下面顺序读：

1. `docs/design/ARCHITECTURE.md`：先看当前官方架构摘要。
2. `include/video_player.h`、`src/video_player.cpp`：理解外部 API。
3. `include/core/player_core.h`：先看状态、成员和回调。
4. `src/core/player_core.cpp` 的 `open/play/seek/close/renderFrame`。
5. `include/core/scheduler.h`、`src/core/scheduler.cpp`：理解线程和同步。
6. `include/core/frame_queue.h`、`include/thread_safe_queue.h`：理解 generation。
7. `src/core/playback_strategy.cpp`、`src/platform/platform_capabilities.cpp`：理解后端选择。
8. `include/render/video_renderer.h` 和一个具体 renderer，例如 SDL 或 OpenGL。
9. `include/subtitle/subtitle_parser.h`、`src/subtitle/ass_parser.cpp`、`src/subtitle/embedded_subtitle_loader.cpp`。
10. `include/filters/*`、`src/plugin/plugin_manager.cpp`：理解扩展机制。

## 20. 总结

这个项目的核心不是“调用 FFmpeg 播放视频”，而是围绕播放器工程化问题做分层：

- `main.cpp` 负责应用和验证入口。
- `VideoPlayer` 提供稳定门面。
- `PlayerCore` 管理播放生命周期和状态机。
- `Scheduler`、`FrameQueue`、`Clock` 解决多线程和音画同步。
- `PlaybackStrategy`、`PlatformCapabilitiesProbe`、`RendererFactory`、`DecoderFactory` 解决跨平台后端选择。
- `IVideoRenderer` 抽象多个渲染后端。
- 字幕、滤镜、插件、配置、播放列表、流媒体作为功能扩展层接入。

最值得学习的地方是：它没有把所有复杂性藏在一个巨大播放循环里，而是把“策略选择、状态机、线程调度、资源所有权、后端抽象、诊断可观测性”拆开处理。这是从 demo 走向真实播放器工程时必须跨过的一步。
