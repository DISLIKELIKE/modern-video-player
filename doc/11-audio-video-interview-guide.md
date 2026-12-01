# 音视频开发工程师面试讲解指南

本文以 Modern Video Player 当前代码为依据，说明作为音视频开发工程师参加面试时需要真正理解什么、如何用该项目证明能力，以及面对追问时怎样从原理、实现、权衡和改进四个层次回答。

相关深入材料：

- [总体架构](01-architecture-overview.md)
- [核心运行时](02-core-runtime.md)
- [媒体、解码与音频](03-media-audio-decoder.md)
- [视频渲染](04-rendering.md)
- [字幕](05-subtitles.md)
- [重点模块实现详解](implementation-details/README.md)
- [当前线程模型](implementation-details/10-thread-model.md)
- [核心数据类型](implementation-details/09-data-types-and-design.md)
- [面试源码导读与注释版代码块](12-interview-code-walkthrough.md)
- [平台 API 与项目 API 导读](13-platform-api-guide.md)

## 1. 面试目标

讲解这个项目时，不要停留在“使用 FFmpeg 解码、SDL 播放”的功能描述。一个成熟的音视频工程师需要证明以下能力：

1. 能完整解释压缩包到画面和声音的端到端数据流。
2. 理解 PTS、DTS、time base、音视频时钟、延迟和丢帧。
3. 能设计并维护多线程生产者/消费者管线。
4. 理解 seek、flush、drain、EOF 和资源释放的时序。
5. 能处理像素格式、采样格式、重采样、色彩和硬件帧。
6. 能说明硬件解码、GPU 渲染、零拷贝和 fallback 的条件。
7. 能主动指出当前设计的边界，而不是只讲成功路径。
8. 能通过指标、日志、诊断和回归证明系统行为。

面试官通常并不只判断“功能有没有实现”，而是判断候选人是否知道：数据是什么、由谁拥有、在哪个线程操作、以什么时间为准、失败后如何恢复、为什么没有采用另一种设计。

## 2. 项目一句话定位

推荐表述：

> 这是一个基于 C++17、FFmpeg 和 SDL2 的跨平台桌面播放器。核心不是简单调用 FFmpeg，而是建立了带状态机、多线程解码调度、音视频同步、多 renderer/decoder 回退、硬件帧路径、字幕和诊断体系的完整播放管线。

不要直接说“所有能力都已生产化”。当前字幕和主播放链接入较完整；插件、流媒体解析和 SkinEngine 仍主要是基础设施或诊断能力。准确说明接入程度，比夸大功能更能体现工程判断。

## 3. 不同时长的讲解模板

### 3.1 30 秒版本

> 项目采用 `VideoPlayer -> PlayerCore -> Scheduler -> Decoder/Renderer` 的分层结构。Demux 线程读取 packet，音视频 decoder 分别生产 frame，render 和 audio consumer 负责最终输出。音频设备可用时以实际消费的音频 PTS 为主时钟，视频按时钟等待或丢帧。seek 通过停止 demux、flush 队列和 codec、清音频缓存，再切换 timeline serial，避免旧帧和旧声音进入新时间线。渲染支持 SDL、D3D11、OpenGL 和 Vulkan，并通过能力探测和候选链回退。

### 3.2 2 分钟版本

> 这个项目的入口是 `VideoPlayer` facade，真正管理资源和状态的是 `PlayerCore`。打开媒体时先由 Demuxer 探测流和章节，再通过 PlatformCapabilities 和 PlaybackStrategy 生成 renderer/decoder 候选链。PlayerCore 逐项初始化，硬件路径失败后可以退回软件路径。
>
> 播放阶段是典型的生产者消费者模型：一个 demux worker 分别生产音视频 packet；视频和音频 decoder 各自消费 packet 并生产 frame；Scheduler render 消费视频帧；audio consumer 消费音频帧并提交 SDL 音频队列。主媒体队列都是单生产者单消费者的有界队列，用容量和水位做背压。
>
> 同步上，音频可用时以 SDL 设备实际消费的 PTS 为主时钟，因为解码或提交完成不等于用户已经听到。视频帧早到就等待，严重晚到就丢弃。seek 同时使用 queue generation 和 timeline serial：generation 让 flush 前正在等待的队列操作失败，serial 让已经离开队列的旧数据也无法提交到新时间线。
>
> 我认为这个项目最值得讨论的是多线程生命周期、硬解与 renderer 共享设备、A/V 同步和异常收尾，而不只是支持了多少格式。

### 3.3 8 分钟版本

建议按照以下顺序讲：

1. 项目目标：跨平台、多后端、可回退、可诊断。
2. 分层：main、VideoPlayer、PlayerCore、Scheduler、Strategy/Factory、平台后端。
3. 数据流：DemuxPacket、VideoFrame、AudioFrame、AudioChunk。
4. 线程模型：5 条流水线 worker，加控制、设备和可选 renderer 线程。
5. A/V 同步：Audio master、实际消费 PTS、早帧等待和晚帧丢弃。
6. seek：停止生产者、flush、codec lock、serial、恢复原状态。
7. 硬解与渲染：D3D11VA 共享设备、native frame、copy-back 和软件 fallback。
8. 工程边界：EOF drain、回调线程、PCM 软容量、Vulkan CPU copy、字幕整轨扫描。
9. 诊断和验证：能力探测、后端名称、队列水位、丢帧和回归脚本。
10. 下一步改进：选择一个有证据的边界深入，而不是泛泛说“优化性能”。

## 4. 白板上的整体架构

```mermaid
flowchart LR
    Main[Main / Control] --> VP[VideoPlayer]
    VP --> Core[PlayerCore]
    Core --> Strategy[PlaybackStrategy]
    Strategy --> Cap[PlatformCapabilities]
    Strategy --> RF[RendererFactory]
    Strategy --> DF[DecoderFactory]
    Core --> Demux[Demuxer]
    Demux --> VPQ[Video Packet Queue]
    Demux --> APQ[Audio Packet Queue]
    VPQ --> VD[Video Decoder]
    APQ --> AD[Audio Decoder + Resample]
    VD --> VFQ[Video Frame Queue]
    AD --> AFQ[Audio Frame Queue]
    VFQ --> Sync[Scheduler / A-V Sync]
    AFQ --> AC[Audio Consumer]
    Sync --> Renderer[SDL / D3D11 / OpenGL / Vulkan]
    AC --> SDLQ[AudioPlayer PCM Queue]
    SDLQ --> Device[SDL Audio Device]
    Device --> Clock[Audio Playback Clock]
    Clock --> Sync
```

画图时边画边说明三件事：

- packet 是压缩数据，frame 是解码数据，二者不能混称。
- queue 不只是解耦线程，还提供有界缓存和背压。
- Clock 来自最终消费端，而不是 decoder。

## 5. 必须理解的音视频知识地图

| 知识领域 | 本项目对应实现 | 面试必须能解释 |
| --- | --- | --- |
| 容器与解复用 | Demuxer、`AVFormatContext`、`AVPacket` | 容器、stream、codec、packet 的关系 |
| 解码协议 | `avcodec_send_packet/receive_frame` | EAGAIN、EOF、B 帧重排、drain |
| 时间戳 | PTS、DTS、`AVRational`、秒单位 Clock | 显示时间、解码时间和 time base 换算 |
| 视频数据 | `AVFrame`、YUV420P、NV12、P010 | plane、stride、位深、色彩元数据 |
| 音频数据 | sample rate、channels、S16 PCM、SwrContext | sample、frame、字节数、重采样和设备格式 |
| A/V 同步 | Clock、Scheduler、AudioPlayer playback PTS | 主时钟选择、早帧等待、晚帧丢弃 |
| 多线程 | packet/frame queue、worker、callback | 生产者消费者、背压、停止和 join |
| Seek | queue generation、TimelineSerial、codec flush | 为什么只调用 `av_seek_frame` 不够 |
| EOF | packet EOF、decoder drain、frame/device drain | 为什么 demux EOF 不等于播放结束 |
| 硬件加速 | D3D11VA/VAAPI、AVHWDeviceContext | 硬解、硬件帧、零拷贝和 copy-back |
| GPU 渲染 | SDL/D3D11/OpenGL/Vulkan | 纹理上传、shader 色彩转换、present |
| 字幕 | SRT/ASS/PGS、SubtitleItem、字体 | 文本/位图、时间线、样式和 overlay |
| 工程质量 | diagnostics、fallback、gate 脚本 | 如何定位问题和证明修复有效 |

## 6. 端到端播放链怎么讲

推荐采用“输入、转换、输出、时间、失败”五个维度。

### 6.1 输入

`Demuxer::open()` 调用 FFmpeg 打开输入并探测 stream。`av_read_frame()` 输出 `AVPacket`，packet 仍是编码压缩数据。Demux worker 根据 stream index 把包放入视频或音频 packet queue。

可说的设计点：

- Demuxer 单线程顺序读取，因为一个 `AVFormatContext` 对应一个容器读取位置。
- packet 入异步队列前确保有引用计数 backing，防止原始内存失效。
- packet 包装为 move-only `DemuxPacket`，明确只有一个消费者拥有它。

### 6.2 转换

视频 decoder 执行 send/receive，产生 `AVFrame`；`prepareVideoOutputFrame()` 决定保留硬件帧、下载到软件帧、直接引用软件格式，还是用 swscale 转成 YUV420P。

音频 decoder 产生音频 AVFrame，再由 SwrContext 转换为 SDL 输出需要的交错 S16 PCM，保存到 `AudioFrame::samples`。

可说的设计点：

- 视频 frame 使用 move-only wrapper，因为像素或 GPU surface 很昂贵。
- 音频转为自有 PCM vector，让 SDL callback 不依赖 decoder frame 生命周期。
- swscale/swresample context 复用，避免每帧重复创建。

### 6.3 输出

视频由 Scheduler render 做时钟决策后提交 renderer。音频由 audio consumer 放入 AudioPlayer，SDL callback 按设备请求大小分段消费 AudioChunk。

### 6.4 时间

所有核心播放时间统一成秒，但保留 FFmpeg `AVRational` 用于精确 time base 换算。音频可用时以设备实际消费 PTS 为主时钟；无音频时由成功呈现的视频帧推进时钟。

### 6.5 失败

打开阶段 renderer/decoder 候选可以回退；运行阶段错误按 EmitOnly、StopPlayback 或 FailSession 分类。worker 不能直接 join 自身，因此严重失败采用 deferred stop，由控制线程完成资源释放。

## 7. 线程模型怎么讲

### 7.1 核心答案

> 主媒体链是四条单生产者单消费者有界队列。一个 demux worker 是两个 packet queue 的生产者；两个 decoder 分别消费 packet 并生产 video/audio frame；render 和 audio consumer 分别消费 frame。Audio consumer 又是 PCM queue 的生产者，SDL callback 是消费者。

### 7.2 线程数量

- 5 条项目级播放 worker：demux、video decode、audio decode、render、audio consumer。
- 1 条 main/control/event 线程。
- 1 条 SDL audio callback/device 线程。
- SDL/OpenGL 各有 1 条额外 renderer thread；D3D11/Vulkan 没有项目自建 renderer thread。

不应说进程“固定只有 7 或 8 条线程”，因为 FFmpeg、SDL 音频后端和 GPU 驱动可能创建内部线程。

### 7.3 同步方式

- Queue mutex + condition variable：空/满等待和唤醒。
- 有界容量：限制内存并形成背压。
- atomic：running、paused、position、Clock 和统计等高频标量。
- 状态 mutex + snapshot：提供一致控制状态。
- queue generation：flush 后让旧等待操作失败。
- TimelineSerial：丢弃已经离开队列的旧时间线数据。
- codec mutex：seek 时安全 flush codec。

### 7.4 为什么不是多消费者解码

单一 `AVCodecContext` 的 send/receive、帧重排和 drain 都需要严格顺序。增加 decoder worker 不只是换一个 MPMC queue，还需要多个 codec context、packet 分片、重排合并和 PTS 顺序控制。播放器当前首先选择正确性和可预测性。

## 8. A/V 同步怎么讲

### 8.1 为什么音频做主时钟

音频设备连续播放，对中断和跳变更敏感，而且设备缓冲决定用户实际听到的进度。项目使用 SDL callback 已消费字节推导 playback PTS，而不是使用解码 PTS或提交 PTS。

换算关系可以这样表达：

$$
\text{bytesPerSecond} = \text{sampleRate} \times \text{channels} \times \text{bytesPerSample}
$$

$$
\text{playbackPts} = \text{chunkStartPts} + \frac{\text{consumedBytes}}{\text{bytesPerSecond}}
$$

### 8.2 视频如何追随音频

令视频帧时间为 $P_v$，主时钟为 $C_m$，差值为：

$$
\Delta = P_v - C_m
$$

- $\Delta$ 为正且超过 early slack：视频早到，等待。
- $\Delta$ 为负且超过 late threshold：视频晚到，丢帧。
- 接近零：提交 renderer。

项目晚帧阈值会结合 frame duration 和视频队列水位动态调整。队列越满，越需要积极丢弃过期帧，否则延迟持续扩大。

### 8.3 面试追问

**为什么不用系统时钟一直做主时钟？**

系统时钟不知道音频设备缓冲和实际消费进度，容易在设备延迟、underrun 或暂停恢复后产生偏差。系统时钟适合作为无音频时的基准，不适合忽略设备反馈。

**为什么不通过加速视频追赶？**

短期同步通常通过等待或丢帧。动态改变视频播放速率会引入节奏抖动；改变音频速率还需要时间拉伸和音调保持算法。当前设计选择简单、可控的策略。

## 9. Seek 怎么讲

面试中不要只回答“调用 `av_seek_frame` 后 flush decoder”。完整回答应为：

1. 裁剪目标时间并记录 seek 前运行状态。
2. 分配 pending TimelineSerial，使新旧时间线开始隔离。
3. 暂停 Scheduler，停止并 join demux worker。
4. clear packet queue、flush frame queue，generation 加一。
5. 调用 Demuxer seek。
6. 同时锁住音视频 codec，调用 `avcodec_flush_buffers()`。
7. 清 decoder drain、packet serial 和 resampler 状态。
8. 清 AudioPlayer PCM queue，防止旧声音继续播放。
9. 重置 position、audio/video/system Clock 和字幕状态。
10. 成功后激活新 serial，并按 seek 前状态恢复 demux、Scheduler 和音频设备。

### 为什么 generation 和 serial 都需要

- generation 处理仍在 queue condition variable 上等待的旧 push/pop。
- serial 处理已经从队列弹出、正在 decoder、filter、audio 或 renderer 中处理的数据。

这是一个很适合展示并发理解的回答。只说“清空队列”无法处理已经离开队列的旧帧。

## 10. EOF 和 Drain 怎么讲

Demuxer 返回 EOF 只表示没有新 packet，不表示播放结束。decoder 内可能仍有 B 帧或音频缓存，frame queue 和音频设备也还有待消费数据。

正确链路：

1. Demux worker 设置 packet queue EOF。
2. decoder 发现 queue EOF 且为空，向 codec 发送 null packet。
3. 持续 `avcodec_receive_frame()`，直到 `AVERROR_EOF`。
4. 等待 video/audio frame queue 排空。
5. 等待 AudioPlayer 缓冲播放完成。
6. 才进入 Ended。

可以主动指出：当前最终 EOF 判定主要由 render idle 观察队列和设备缓冲，decoder drain completion 的显式一致性还可以加强。这种“能指出边界并给出改进方向”的表达通常比宣称完美更可信。

## 11. 硬件解码与零拷贝怎么讲

### 11.1 三个层次

1. Hardware decode：解码发生在 GPU/专用视频单元。
2. Hardware frame：输出 AVFrame 引用 GPU surface，而不是 CPU YUV buffer。
3. Zero-copy/direct rendering：renderer 可以直接采样该 surface，不需要下载到 CPU。

硬解不自动等于零拷贝。只要 renderer 不支持硬件 frame、设备不共享、格式不兼容或启用了 CPU 视频滤镜，就需要 `av_hwframe_transfer_data()` 下载并可能再做 swscale。

### 11.2 本项目 D3D11VA 路径

D3D11 renderer 可以暴露 `ID3D11Device`，PlayerCore 通过 HwDeviceFactory 把它包装为 FFmpeg D3D11VA device context。decoder surface 使用 shader-resource binding 时，renderer 可以直接创建 NV12/P010/P016 plane SRV。

这样设计的作用：

- decoder 和 renderer 在同一个 D3D11 device 上工作。
- 减少 GPU 到 CPU 的下载和再上传。
- 保留高位深和 HDR 数据路径。

### 11.3 回退

候选初始化失败时创建新的 codec context 尝试下一 backend，最终保证 Software 在候选链末尾。运行中 direct path 失败目前不会完整重建 decoder/renderer，属于可以继续优化的边界。

## 12. 像素格式与色彩怎么讲

至少需要理解：

- YUV420P：三平面，色度水平和垂直各降采样一半。
- NV12：Y 平面加交错 UV 平面，常用于硬件 surface。
- P010/P016：高位深双平面格式。
- RGB/RGBA：更适合显示或截图，但转换和带宽成本通常更高。
- stride 不一定等于 width，也可能为负，不能把图像当作紧密连续数组。

色彩不能只看像素格式，还要考虑 range、matrix coefficients、transfer、primaries 和显示输出能力。OpenGL/D3D11 路径对 HDR、tone mapping、ICC/LUT 的处理更完整；SDL/Vulkan 当前路径能力不同。

一个好的面试回答应该主动说：截图当前从源 AVFrame 转 RGB24，不读取最终 backbuffer，因此可能不包含字幕、OSD、ICC/LUT 和 tone mapping。这说明“解码帧颜色”和“最终显示颜色”不是同一件事。

## 13. 音频怎么讲

### 13.1 基础概念

- sample rate：每秒每声道采样次数，例如 48000 Hz。
- channels：声道数。
- sample format：每个样本的数据表示，如 S16、FLT、planar/packed。
- audio frame：一段包含多个声道和多个 sample 的数据，不等同于单个 sample。

项目把 FFmpeg 音频帧重采样为交错 S16 PCM，以匹配 SDL 设备。SwrContext 根据输入格式、采样率、channel layout 和实际输出参数动态重建。

### 13.2 实时 callback

SDL callback 是实时消费路径，应避免文件 I/O、长日志、设备初始化和长时间锁等待。当前 callback 在 mutex 下做混音和队列推进，生产线程必须避免长时间占用同一锁。

### 13.3 可主动指出的改进

- PCM queue 目前无硬容量，只有 0.35 秒软背压。
- 可以改成预分配 ring buffer，降低 allocation、queue node 和 mutex 抖动。
- 如果扩展 float PCM，需要同步修改 resampler、SDL format、混音和滤镜契约。

## 14. Renderer 怎么讲

| 后端 | 线程模型 | 数据路径 | 面试重点 |
| --- | --- | --- | --- |
| Software SDL | 独立 Display render thread | YUV texture 更新和 SDL present | 通用 fallback、单槽最新帧、CPU/SDL 路径 |
| D3D11 | Scheduler render 同步 present | 软件 YUV 或 D3D11VA surface | 共享设备、plane SRV、HDR、direct path |
| OpenGL | 独立 renderer thread | 软件平面复制或 D3D11 interop | GL context 线程亲和、shader 色彩管线 |
| Vulkan | Scheduler render 同步 present | 当前 swscale 到窗口 RGBA 再 staging copy | 尚非理想原生 YUV/GPU surface 路径 |

讲后端时不要只列 API 名称。应该比较：

- 谁拥有渲染线程和 context。
- frame 是引用、复制还是调用期上传。
- 是否支持硬件帧直通。
- present 阻塞会影响哪条线程。
- 字幕、HDR、截图和事件能力是否一致。

## 15. 字幕怎么讲

项目把 SRT、ASS、内嵌文本和 PGS/DVD bitmap 统一成 `SubtitleItem`。PlayerCore 根据播放时间和字幕延迟选择活动条目，通过 `IRenderOverlaySink` 交给 renderer。

重点知识：

- SRT 主要是时间和文本；ASS 还包含样式、layer、定位、动画、karaoke 和 drawing。
- PGS/DVD 是位图字幕，需要 palette/RGBA、矩形位置和 alpha。
- attachment font 生命周期应与媒体会话绑定。
- 外部字幕优先于内嵌字幕。
- renderer 不应重新实现字幕轨道选择策略。

可以主动指出当前内嵌字幕会同步重开并扫描整文件，长媒体或网络 URL 可能阻塞；活动字幕多条查询当前也可以进一步优化索引结构。

## 16. 状态机和故障恢复怎么讲

PlayerCore 把状态拆成三维：

- SessionState：资源会话。
- RunState：播放控制。
- PipelinePhase：数据管线。

这样做比单一大枚举更容易表达“会话已准备但播放停止”“正在 seek 且管线 flush”等组合，也让 Scheduler 能按管线阶段停止解码和渲染。

故障恢复分为：

- EmitOnly：报告但不破坏会话。
- StopPlayback：停止当前播放。
- FailSession：释放会话并进入失败。

工作线程只请求 deferred stop，控制线程完成 join 和资源释放，避免线程自我 join 或在回调栈中销毁正在使用的资源。

## 17. 设计模式如何讲

不要只背模式名称，要结合它解决的问题。

| 模式/方法 | 项目位置 | 解决的问题 |
| --- | --- | --- |
| Facade | VideoPlayer | 隐藏 PlayerCore 的线程、设备和状态复杂度 |
| Strategy | PlaybackStrategy | 将平台/配置选择规则与资源初始化分开 |
| Factory | RendererFactory、DecoderFactory | 根据候选类型创建后端，支持编译条件和 fallback |
| Producer-Consumer | packet/frame/PCM queue | 解耦不同速率阶段并形成背压 |
| State Machine | PlayerCore 三维状态 | 约束生命周期和并发阶段 |
| Policy | FailureRecoveryPolicy | 将错误等级映射为明确收尾行为 |
| Snapshot | Core/Scheduler/Diagnostics snapshots | 在锁内形成一致值，锁外读取和输出 |
| RAII/Move Ownership | PacketPtr、VideoFrame、renderer unique_ptr | 明确跨线程资源所有权和释放顺序 |

## 18. 高频面试问题与回答

### 18.1 `AVPacket` 和 `AVFrame` 有什么区别？

`AVPacket` 通常保存某个 stream 的编码压缩数据；`AVFrame` 保存 decoder 输出的解码数据或硬件 surface 引用。一个 packet 不一定对应一个 frame，一个 frame 也可能需要多个 packet；B 帧还会引起解码顺序和显示顺序不同。

### 18.2 PTS 和 DTS 有什么区别？

DTS 表示送入 decoder 的解码顺序时间，PTS 表示最终呈现顺序时间。存在 B 帧时二者可能不同。播放器同步和显示主要依据 PTS。

### 18.3 `EAGAIN` 怎么处理？

send 返回 EAGAIN 表示需要先 receive；receive 返回 EAGAIN 表示需要继续 send 输入。实现不能把 EAGAIN 当作永久错误，也不能丢弃尚未成功发送的 packet。

### 18.4 为什么队列要有界？

无界队列在下游变慢时会持续占用内存并扩大延迟。有界队列把下游压力反馈给上游，使系统在吞吐、内存和延迟之间保持可控。

### 18.5 pause 为什么不停 demux？

当前 pause 冻结 decoder/render/Clock 和音频设备，但允许 demux 填充到 packet queue 上限，随后自然背压。恢复无需重建线程和重新定位。代价是暂停后会占用最多一个队列窗口的压缩数据内存。

### 18.6 为什么 seek 前要停 demux？

即使 Demuxer 内部有 mutex，read 和 seek 交替也可能产生属于旧位置的 packet。停止并 join demux 可以建立清晰的时间线边界，然后再 flush 和 seek。

### 18.7 为什么音频 callback 不能做复杂操作？

callback 必须按设备周期及时提供数据。阻塞、I/O 或大分配会导致 underrun，表现为爆音、断音或时钟不连续。

### 18.8 硬解为什么有时反而更慢？

如果 decoder 输出硬件 frame，但 renderer 或滤镜只能处理 CPU 数据，就会发生 GPU 到 CPU 下载、像素转换和再上传。小分辨率、短视频或频繁 copy-back 时，硬解收益可能被传输开销抵消。

### 18.9 什么是真正的零拷贝？

decoder 输出的 GPU surface 能被 renderer 在同一设备或可互操作设备上直接采样，且中间没有 CPU 下载和再上传。仅仅使用硬件 decoder 不能称为零拷贝。

### 18.10 如何判断播放器性能瓶颈？

分阶段观察 demux、decode、convert/copy-back、queue fill ratio、render/present、drop、audio buffer 和 CPU/GPU 时间。队列水位能帮助判断瓶颈位于上游还是下游，不能只看最终 FPS。

### 18.11 如何避免死锁？

明确锁顺序，不在持锁时调用未知回调，不在工作线程中 join 自身；stop 时先设置标记并唤醒条件变量，再由控制线程 join。seek 同时锁音视频 codec 使用统一 `scoped_lock`，避免锁顺序反转。

### 18.12 为什么 callback 要复制后解锁再调用？

用户 callback 可能重入播放器、耗时或获取其他锁。锁内调用会扩大死锁和阻塞风险。先复制 callback 列表，释放内部锁后再执行，可以保护播放器内部状态。

## 19. 深挖题：怎样表现出高级工程能力

面试官追问时，回答结构建议固定为：

1. 现象或需求。
2. 根因或约束。
3. 当前设计。
4. 取舍。
5. 如何验证。
6. 下一步改进。

示例：

> seek 后偶尔出现旧声音。根因通常不是 Demuxer 没 seek，而是旧 PCM 已经进入设备队列。当前设计在停止 demux和 flush codec/queue 后，还会停止并清空 AudioPlayer；同时切 timeline serial，拦截已经离开队列的旧 AudioFrame。代价是 seek 是同步事务，可能阻塞控制线程。验证时我会做连续 seek、暂停态 seek、seek 后立即 close，并记录首个音视频 PTS和队列 generation。下一步可以把 seek 做成控制命令并异步完成，但仍要保持同一事务边界。

## 20. 主动讲出的项目边界

建议主动选择两三个边界，不要一次罗列所有缺陷。

### 20.1 EOF 一致性

最终 EOF 判定还可以显式合并 decoder drained 状态，消除队列瞬时为空但 codec 仍有缓存输出的窗口。

### 20.2 回调线程

状态、位置和错误 callback 可能来自 control、audio consumer 或 render worker，没有统一 UI dispatcher。GUI 化时应增加 control/UI marshal 层。

### 20.3 PCM 缓冲

AudioPlayer queue 没有硬容量，可改为有界预分配 ring buffer，降低实时线程锁和分配压力。

### 20.4 Vulkan 路径

当前 Vulkan 每帧先 CPU swscale 到 RGBA，再 staging copy，不是理想的原生 YUV shader 或硬件帧路径。

### 20.5 字幕加载

内嵌字幕整轨同步扫描对长文件和网络输入不友好，可改为主 demux 实时字幕 packet 或后台索引。

### 20.6 插件和流媒体

插件与 HLS/DASH/ABR 目前主要是基础设施或诊断能力，不应包装成完整生产功能。插件生产化还需解决 DLL 卸载前实例销毁和 ABI 稳定性。

## 21. 如何回答“你做了什么”

必须根据自己的真实贡献选择表述。不能把仓库全部代码默认说成个人独立完成。

推荐格式：

> 我主要负责/深入分析的是 X。具体工作包括 A、B、C。我遇到的关键问题是 D，根因是 E，最后采用 F，并通过 G 验证。项目其他模块由团队/现有代码提供，我负责了与它们的接口和联调。

如果这是学习或二次开发项目，可以诚实表述：

> 我基于现有工程完成了系统级代码分析和模块改造，重点掌握了播放线程模型、A/V 同步、seek 时间线和多后端回退，并能从源码解释每一层的数据类型、所有权和失败路径。

## 22. 简历项目描述模板

只保留自己确实完成或能现场深入解释的条目：

- 基于 C++17、FFmpeg 和 SDL2 参与设计/实现跨平台播放器，构建 Demux、音视频解码、A/V 同步、音频输出和多后端渲染链路。
- 设计有界 packet/frame queue 与单生产者消费者线程模型，通过背压控制解码速度和内存占用。
- 完善 seek 时间线事务，结合 queue generation、TimelineSerial、codec flush 和音频缓存清理，避免旧帧/旧声音污染新时间线。
- 接入 D3D11/OpenGL/Vulkan/Software SDL renderer 候选与 fallback，支持 D3D11VA 共享设备和硬件帧直通路径。
- 建立 Audio master 同步策略，根据设备实际消费 PTS 调度视频早帧等待和晚帧丢弃。
- 完善 SRT/ASS/内嵌/位图字幕数据模型、时间线查询和 renderer overlay 集成。
- 建立 diagnostics 和平台检查脚本，覆盖后端能力、回退、字幕、性能和异常路径。

## 23. 现场演示建议

演示不要只打开一个视频。推荐展示一个正常路径和一个工程路径：

1. `--capabilities`：说明 compiled-in 和 runtime available 的区别。
2. 指定 renderer 播放：展示候选选择和最终 backend 日志。
3. 连续 seek：观察无旧帧/旧声音，解释 generation 和 serial。
4. 字幕切换：展示外部/内嵌策略与 overlay。
5. 性能检查：展示 decode、render、drop、backpressure 或 copy-back 指标。
6. 强制不可用后端：展示软件 fallback，而不是只展示成功初始化。

演示前应准备稳定的 H.264/AAC、10-bit/HDR、ASS 和 PGS 样本，并确认 GPU、音频设备和字体依赖。

## 24. 面试前自检题

能不看代码回答以下问题，才算真正准备完成：

1. 从 `av_read_frame()` 到 `SDL_MixAudioFormat()` 经过哪些数据类型和线程？
2. 为什么 `VideoFrame` 禁止复制，而 `AudioFrame` 可以拥有 vector？
3. 四条主队列分别是谁生产、谁消费、容量是多少？
4. 音频 playback PTS 是怎样从消费字节推导的？
5. 视频帧何时等待、何时丢弃？
6. pause、seek、stop 对 demux 和 Scheduler 的处理有何不同？
7. generation 与 TimelineSerial 分别解决什么问题？
8. demux EOF、decoder EOF 和 playback Ended 有何区别？
9. D3D11VA 如何与 D3D11 renderer 共享设备？
10. 什么情况下硬件帧必须下载到 CPU？
11. OpenGL、D3D11、Vulkan 的线程和 present 路径有何差异？
12. 为什么截图结果可能和屏幕显示颜色不同？
13. SRT、ASS 和 PGS 的数据模型有什么区别？
14. 为什么严重错误不能直接在 decoder worker 中 close session？
15. 如何判断卡顿来自 demux、decode、render 还是 audio device？

## 25. 面试表达注意事项

- 不要只报功能数量，要讲数据流、线程、时间和失败路径。
- 不要把 packet 说成解码帧，也不要把 sample 和 audio frame 混用。
- 不要把硬解等同于零拷贝。
- 不要说“加锁就线程安全”，要说明保护的数据、锁粒度和唤醒条件。
- 不要说“队列越大越流畅”，队列过大会增加内存和延迟。
- 不要把 demux EOF 当作播放结束。
- 不要夸大插件、流媒体或 SkinEngine 的当前接入程度。
- 不要回避缺陷。能准确说明边界、风险和验证方案，往往更能体现资深程度。
- 不要背固定答案。面试官改变条件时，应回到数据所有权、线程边界、时钟和资源生命周期重新推导。

## 26. 可以反问面试官的问题

1. 团队主要做点播、直播、RTC、编辑还是播放器 SDK？
2. 当前主要平台、codec、分辨率和 HDR 要求是什么？
3. 硬件解码与渲染之间是否已有统一零拷贝抽象？
4. A/V 同步和低延迟的目标指标是什么？
5. 线上主要通过哪些 QoE 指标定位卡顿、首帧和音画不同步？
6. 团队如何覆盖 GPU/驱动/系统版本矩阵？
7. 音视频核心与 UI、业务层之间采用怎样的线程和回调模型？
8. 当前最希望新成员解决的是性能、稳定性、跨平台还是媒体兼容性问题？

这些问题能帮助你判断岗位真正需要的是 FFmpeg API 使用者，还是能维护媒体系统、性能和跨平台交付的工程师。
