# 总体架构

## 1. 设计目标

项目采用分层和候选回退架构，把应用交互、播放会话编排、媒体处理、设备输出和可选扩展分开。核心目标是：同一套播放控制逻辑可以在不同平台和渲染/解码后端上运行，并在能力不足或初始化失败时退回软件路径。

## 2. 分层结构

```mermaid
flowchart TB
    Main[main / CLI / playlist loop] --> Facade[VideoPlayer facade]
    Facade --> Core[core::PlayerCore]
    Core --> Strategy[PlaybackStrategy]
    Core --> Demuxer[Demuxer]
    Core --> Scheduler[Scheduler]
    Core --> Audio[AudioPlayer]
    Core --> Renderer[IVideoRenderer]
    Core --> Subtitle[Subtitle subsystem]
    Core --> Filters[FilterPipeline]
    Strategy --> Platform[PlatformCapabilitiesProbe]
    Strategy --> DecoderFactory[DecoderFactory]
    Strategy --> RendererFactory[RendererFactory]
    Scheduler --> PacketQueues[Packet queues]
    Scheduler --> FrameQueues[Frame queues]
    Renderer --> Input[IPlaybackInputSource]
    Renderer --> Overlay[IRenderOverlaySink]
    Main --> Config[SettingsManager]
    Main --> Playlist[PlaylistManager]
    Main --> Plugin[PluginManager diagnostics]
    Main --> Streaming[Streaming diagnostics]
```

### 应用层

- `src/main.cpp`：解析普通播放参数和大量诊断参数，加载配置，构造播放列表，驱动 `open -> play -> pumpEvents -> stop -> close` 循环。
- `VideoPlayer`：对调用者提供播放控制、状态查询、字幕控制、章节、截图、A-B Repeat 等接口。

### 核心层

- `PlayerCore`：拥有当前会话的 Demuxer、decoder、renderer、AudioPlayer、队列、时钟和工作线程。
- `Scheduler`：拥有视频解码、音频解码和视频渲染线程。
- `Clock`：维护音频、视频或系统时钟，支持暂停、速度和 seek 重定位。
- `PlaybackStrategy`：根据平台能力、持久化设置和环境变量生成后端候选计划。

### 媒体与设备层

- FFmpeg：容器探测、解复用、音视频解码、重采样、像素转换和字幕解码。
- SDL2：窗口/输入的通用基础、软件渲染和音频设备输出。
- D3D11/OpenGL/Vulkan：可选视频渲染后端。
- D3D11VA/VAAPI：当前明确实现的硬件解码设备路径；其他枚举可能仅是构建或策略预留。

### 扩展与服务层

- 字幕、滤镜、配置、热键、播放列表、日志均与应用或核心链路集成。
- 插件、HTTP/HLS/DASH/ABR 和 SkinEngine 已有实现，但接入程度不同，不能统一视为完整用户功能。

## 3. 播放数据流

```mermaid
flowchart LR
    Source[File or FFmpeg URL] --> Demux[Demuxer]
    Demux --> VPackets[Video packet queue]
    Demux --> APackets[Audio packet queue]
    VPackets --> VDecode[Video decode worker]
    VDecode --> VFrames[Video frame queue]
    VFrames --> VFilter[Video filters]
    VFilter --> Render[Renderer / present]
    APackets --> ADecode[Audio decode worker]
    ADecode --> AFrames[Audio frame queue]
    AFrames --> AConsumer[Audio consumer]
    AConsumer --> AFilter[Audio filters]
    AFilter --> SDLQueue[AudioPlayer PCM queue]
    SDLQueue --> Device[SDL audio callback/device]
    Device --> Clock[Audio playback PTS]
    Clock --> Render
```

包队列和帧队列都是有界队列，容量限制形成背压。seek、stop 或失败恢复会增加 generation/timeline serial，使旧时间线中的阻塞操作和残留数据失效。

## 4. 生命周期

### Open

`VideoPlayer::open()` 转发到 `PlayerCore::open()`。核心关闭旧会话、打开 Demuxer、探测流和章节、生成后端计划、初始化 renderer/audio/decoder、配置队列和字幕，最终进入 Ready/Stopped/Idle。`open()` 不启动持续播放线程。

### Play

`play()` 启动 demux worker、音频消费 worker 和 Scheduler 内部线程，并把运行状态推进到 Running。

### Pause/Resume

暂停保留 decoder、队列和 Demuxer 状态，暂停 Scheduler、Clock 和音频设备。demux worker 可能继续工作，直到有界包队列产生背压。恢复时继续使用原时间线。

### Seek

seek 是一次同步时间线切换：暂停调度、停止 demux、清空包/帧/音频缓存、执行 `av_seek_frame` 等底层操作、flush codec、重置时钟并激活新 timeline serial，然后恢复 seek 前的运行状态。

### Stop/Close

stop 请求线程退出并 join，清空管线并将媒体位置恢复到起点；close 在 stop 之后按音频、渲染、解码、Demuxer、队列和字幕的顺序释放会话资源。

## 5. 关键架构约束

- 渲染器事件处理应在创建/打开会话的线程上调用。
- 工作线程内发生错误时采用延迟停止，避免线程自我 join。
- 正常 EOF 必须等待 packet、frame 和音频设备缓存全部排空。
- 启用视频滤镜时需要可写的软件帧，会中断硬件帧直接提交路径。
- 当前生产画面路径是 `IVideoRenderer`；`Display` 属于并存的旧/独立实现。
