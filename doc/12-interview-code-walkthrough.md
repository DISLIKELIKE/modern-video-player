# 音视频面试源码导读与注释版代码块

本文配合 [音视频开发工程师面试讲解指南](11-audio-video-interview-guide.md) 使用，回答两个问题：面试前必须理解哪些源码，以及面试中如何借助关键代码块解释数据、线程、同步和设计取舍。

文中的代码块是依据当前实现整理的“注释版简化代码”，用于突出控制流程，不是可直接替换源码的完整实现。阅读时应同时打开对应源文件核对真实错误处理、统计和资源清理。

## 1. 阅读优先级

### P0：必须能逐行解释

| 主题 | 必看文件和函数 | 面试能力 |
| --- | --- | --- |
| 播放生命周期 | [player_core.cpp](../src/core/player_core.cpp)：`open/play/pause/seek/stop/close` | 状态机、资源顺序、seek 事务 |
| 线程模型 | [scheduler.cpp](../src/core/scheduler.cpp)：`start/videoDecoderLoop/audioDecoderLoop/pumpRenderOnce` | 生产者消费者、背压、A/V 同步 |
| 队列同步 | [thread_safe_queue.h](../include/thread_safe_queue.h)、[frame_queue.h](../include/core/frame_queue.h) | mutex、CV、generation、移动语义 |
| 解码协议 | [player_core.cpp](../src/core/player_core.cpp)：`decodeVideoFrame/decodeAudioFrame` | send/receive、EAGAIN、drain、PTS |
| 音频输出 | [audio_player.cpp](../src/audio_player.cpp)：`play/audioCallback` | PCM、设备消费 PTS、实时线程 |
| Seek 时间线 | [player_core.cpp](../src/core/player_core.cpp)：`applySeekSideEffects` | generation + TimelineSerial + codec flush |

### P1：必须理解设计与关键分支

| 主题 | 必看文件和函数 | 面试能力 |
| --- | --- | --- |
| 后端选择 | [playback_strategy.cpp](../src/core/playback_strategy.cpp)：`buildOpenPlan` | Strategy、能力探测、候选回退 |
| 硬解与帧输出 | [player_core.cpp](../src/core/player_core.cpp)：`tryConfigureHardwareDecode/prepareVideoOutputFrame` | 硬件帧、零拷贝、copy-back |
| Renderer | [render](../src/render) 下四个实现 | context 线程、上传、present、后端差异 |
| EOF/故障 | [player_core.cpp](../src/core/player_core.cpp)：`onRenderIdle/handleRuntimeFailure/serviceDeferredStop` | drain、deferred stop、线程收尾 |
| 字幕 | [subtitle](../src/subtitle)、`updateSubtitleOverlay` | 统一数据模型、时间线、overlay |

### P2：知道边界和扩展方式

- [filters](../src/filters)：理解原地处理、格式约束和锁内 callback 风险。
- [plugin](../src/plugin)：理解 DLL、factory、实例销毁和 ABI。
- [streaming](../src/streaming)：理解当前是基础设施，不是完整在线播放主链。
- [config](../src/config)、[playlist](../src/playlist)、[input](../src/input)：理解应用装配和单线程所有权。

## 2. 应用入口与 Facade

### 对应代码

- [main.cpp](../src/main.cpp)
- [video_player.h](../include/video_player.h)
- [video_player.cpp](../src/video_player.cpp)

### 注释版代码

```cpp
// 运行线程：main/control/event thread
// 输入：文件路径、配置、播放列表、CLI 覆盖项
// 输出：生命周期命令和 renderer 事件泵

VideoPlayer player;

player.setPreferredRenderer(settings.renderer);
player.setPreferHardwareDecode(settings.hardware_decode);
player.setVolume(settings.volume);

if (!player.open(media_path)) {       // 只初始化资源，不启动播放 worker
    return OpenFailed;
}

player.loadExternalSubtitle(path);    // 可选：安装外挂字幕
player.play();                         // 从这里启动 demux/decode/render/audio 管线

while (player.isPlaying() || player.isPaused()) {
    player.pumpEvents();               // SDL 输入 + deferred stop/failure 收尾
    consumePlaylistRequests(player);  // 上一项、下一项、打开文件等应用请求
}

player.stop();                         // 停线程、flush、rewind
player.close();                        // 释放会话资源
```

### 必须理解

- `VideoPlayer` 是 facade，不拥有实际 FFmpeg/renderer 细节。
- `open()` 和 `play()` 分离：open 建资源，play 启线程。
- `pumpEvents()` 不只是 UI；它还是 deferred stop 的安全收尾入口。
- `stop()` 保留可再次播放的会话语义，`close()` 才彻底释放。

### 面试讲法

> 我先用 facade 稳定应用 API，把状态机、线程和设备生命周期封装在 PlayerCore。这样 UI 或 CLI 不需要直接操作 FFmpeg context，也能避免业务层破坏资源释放顺序。

## 3. PlayerCore Open 与候选回退

### 对应代码

- [player_core.h](../include/core/player_core.h)
- [player_core.cpp](../src/core/player_core.cpp)：`PlayerCore::open()`、`initDecoders()`
- [playback_strategy.cpp](../src/core/playback_strategy.cpp)：`buildOpenPlan()`

### 注释版代码

```cpp
bool PlayerCore::open(const std::string& path) {
    close();                                  // 统一清理旧会话
    transitionSessionState(Opening);

    demuxer = std::make_unique<Demuxer>();
    if (!demuxer->open(path)) {
        return failOpen();                    // 容器/输入失败
    }

    MediaInfo info = demuxer->getMediaInfo();
    loadAttachmentFontsAndSubtitles(info);    // 字幕资源属于当前会话

    PlaybackOpenPlan plan =
        PlaybackStrategy::buildOpenPlan({
            info, preferences, platform_capabilities
        });

    // Factory 只负责创建；fallback 循环由 PlayerCore 执行。
    for (VideoRendererType type : plan.renderer_candidates) {
        auto candidate = RendererFactory::create(type);
        if (candidate && candidate->init(renderer_config)) {
            renderer = std::move(candidate);
            break;
        }
    }

    initAudioOutputIfPresent();

    // 每个 decoder 候选使用全新的 AVCodecContext，避免失败配置污染后续回退。
    if (!initDecoders(plan)) {
        return failOpen();
    }

    configurePacketAndFrameQueues(info);
    selectMasterClock();
    activateTimelineSerial(allocateNextTimelineSerial());
    transitionSessionState(Ready);
    return true;
}
```

### 必须理解

- Strategy 输出有序候选，Factory 创建实例，PlayerCore 执行初始化和回退。
- “已编译”不等于“运行时可用”，最终还要看 renderer/decoder init。
- Software decoder 是最终兜底，但运行阶段失败不会自动重新 open 下一候选。
- audio init 对视频媒体可降级为 video-only，纯音频媒体则不能忽略音频失败。

### 面试讲法

> 我把选择规则、对象创建和生命周期执行拆成 Strategy、Factory、PlayerCore 三层。这样平台策略可测试，Factory 不承担业务回退，核心能记录每个候选失败原因。

## 4. Demux Worker：Packet 生产者

### 对应代码

- [demuxer.cpp](../src/demuxer.cpp)：`open/readPacket/seek/detectStreams`
- [player_core.cpp](../src/core/player_core.cpp)：`startDemuxThread()`

### 注释版代码

```cpp
// 运行线程：demux worker
// 生产：video/audio DemuxPacket
// 消费者：两个 Scheduler decoder worker

const TimelineSerial serial = currentTimelineSerial();

while (!stopRequested() && !demuxer->isEof()) {
    PacketPtr packet(av_packet_alloc());

    if (!demuxer->readPacket(packet.get())) {
        videoPacketQueue.setEof(true);       // 没有更多视频 packet
        audioPacketQueue.setEof(true);       // 没有更多音频 packet
        setEofReached(true);
        break;
    }

    // AVPacket 将跨线程传递，确保底层 data 有引用计数生命周期。
    if (!packet->buf) {
        av_packet_make_refcounted(packet.get());
    }

    if (packet->stream_index == video_stream_index) {
        videoPacketQueue.push(
            DemuxPacket{std::move(packet), serial}, timeout);
    } else if (packet->stream_index == audio_stream_index) {
        audioPacketQueue.push(
            DemuxPacket{std::move(packet), serial}, timeout);
    }
}
```

### 必须理解

- `av_read_frame()` 输出压缩 `AVPacket`，不是解码 `AVFrame`。
- 一个 Demuxer 顺序读取两个 stream，因此 demux 是一个生产线程、两个输出队列。
- `DemuxPacket` 使用独占移动所有权并携带 TimelineSerial。
- 队列满时 demux 重试，形成从下游反向传播的背压。
- Demuxer mutex 保证 read/seek 内存安全，但 seek 前仍要停 demux，建立语义时间线边界。

## 5. 有界队列、Condition Variable 与 Generation

### 对应代码

- [thread_safe_queue.h](../include/thread_safe_queue.h)
- [frame_queue.h](../include/core/frame_queue.h)
- [frame.h](../include/core/frame.h)

当前两个压缩包队列的具体类型是 `ThreadSafeQueue<DemuxPacket>`；视频和音频解码帧分别使用 `FrameQueue<VideoFrame>` 与 `FrameQueue<AudioFrame>`。

### 注释版代码

```cpp
bool push(T&& item, timeout) {
    std::unique_lock lock(mutex);
    uint64_t observed = generation.load();

    // 谓词必须同时检查：有空间、停止、代际变化。
    bool ready = notFull.wait_for(lock, timeout, [&] {
        return queue.size() < capacity ||
               stopped.load() ||
               generation.load() != observed;
    });

    // seek/flush 后，即使队列现在有空间，旧等待操作也不能继续提交。
    if (!ready || stopped || generation != observed) {
        return false;
    }

    queue.push(std::move(item));
    notEmpty.notify_one();
    return true;
}

void flush() {
    std::lock_guard lock(mutex);
    clearQueue();
    generation.fetch_add(1);             // 使所有旧等待者失效
    notEmpty.notify_all();
    notFull.notify_all();
}
```

### 必须理解

- mutex 保护容器结构；atomic 不能代替该 mutex。
- condition variable 必须使用谓词，并允许虚假唤醒。
- 有界队列限制内存，也控制端到端延迟。
- generation 只处理队列等待操作；TimelineSerial 处理已经离开队列的数据。
- `VideoFrame` move-only，避免复制 AVFrame/GPU surface；`AudioFrame` 拥有 PCM vector。

### 面试追问

**为什么不是无锁队列？**

> 当前队列是 SPSC，但还承担 timeout、stop、EOF、flush generation 和动态容量语义。mutex/CV 更容易保证生命周期正确。若性能指标证明锁竞争是瓶颈，可以替换为预分配 SPSC ring buffer，但必须保留停止、代际和唤醒协议。

## 6. Scheduler：三个 Worker 与背压

### 对应代码

- [scheduler.h](../include/core/scheduler.h)
- [scheduler.cpp](../src/core/scheduler.cpp)：`start()`、`videoDecoderLoop()`、`audioDecoderLoop()`、`renderLoop()`

### 注释版代码

```cpp
void Scheduler::start() {
    running.store(true);
    paused.store(false);

    videoThread = std::thread([&] { videoDecoderLoop(); });
    audioThread = std::thread([&] { audioDecoderLoop(); });
    renderThread = std::thread([&] { renderLoop(); });
}

void videoDecoderLoop() {
    while (running) {
        SchedulerControlSnapshot control = getControlSnapshot();

        if (paused || !allowsDecoderWork(control)) {
            sleep(5ms);                         // pause/seek/flush 门控
            continue;
        }

        if (videoQueue.fillRatio() >= 0.92) {
            while (running && videoQueue.fillRatio() > 0.65) {
                sleep(2ms);                     // 高低水位，避免频繁抖动
            }
        }

        VideoFrame frame;
        if (decodeVideoFrame(frame) && frame.valid) {
            videoQueue.push(std::move(frame), 20ms);
        }
    }
}
```

### 必须理解

- Scheduler 固定创建 video decode、audio decode、render 三线程。
- 每个 decoder context 由单一 worker 驱动，保持 send/receive 顺序。
- 高低水位形成滞回，防止队列在一个阈值附近不断启停。
- Scheduler 通过 control snapshot 读状态，避免长期持有 PlayerCore 状态锁。
- `runProtectedLoop()` 提供 worker 异常重启预算，但预算耗尽后的核心状态一致性仍需关注。

## 7. FFmpeg Send/Receive 解码状态机

### 对应代码

- [player_core.cpp](../src/core/player_core.cpp)：`decodeVideoFrame()`、`decodeAudioFrame()`

### 注释版代码

```cpp
bool decodeVideoFrame(VideoFrame& out) {
    std::lock_guard codecLock(videoCodecMutex);

    while (true) {
        // 先取 decoder 内部已经准备好的帧。
        int ret = avcodec_receive_frame(codec, decodedFrame);

        if (ret == 0) {
            out.pts = toSeconds(decodedFrame->best_effort_timestamp, videoTimeBase);
            out.duration = estimateDuration(decodedFrame);
            out.serial = decoderPacketSerial;

            // 决定硬件帧直通、copy-back、直接软件格式或 swscale。
            return prepareVideoOutputFrame(decodedFrame, out);
        }

        if (ret == AVERROR_EOF) {
            return false;                       // decoder 已完全 drain
        }

        if (ret != AVERROR(EAGAIN)) {
            reportDecodeFailure(ret);
            return false;
        }

        // receive EAGAIN：decoder 需要更多输入。
        DemuxPacket packet;
        if (videoPacketQueue.pop(packet, 20ms)) {
            if (!isAcceptedTimelineSerial(packet.serial)) {
                continue;                       // 丢弃 seek 前旧 packet
            }

            decoderPacketSerial = packet.serial;
            ret = avcodec_send_packet(codec, packet.packet.get());
            if (ret == AVERROR(EAGAIN)) {
                // 必须先回到 receive，不能把 packet 当作成功消费后随意丢弃。
                continue;
            }
        } else if (videoPacketQueue.isEof() && !decoderDraining) {
            avcodec_send_packet(codec, nullptr); // 空 packet 启动 drain
            decoderDraining = true;
        } else {
            return false;
        }
    }
}
```

### 必须理解

- 一个 packet 不一定对应一个 frame。
- B 帧导致解码顺序和显示顺序不同，显示使用 PTS/best effort timestamp。
- receive EAGAIN 需要送输入；send EAGAIN 需要先取输出。
- Demux EOF 后要发送 null packet drain codec 缓存。
- 音频解码还要经过 SwrContext 转为 SDL 实际输出格式。

## 8. 视频帧输出：硬件直通、Copy-back 与 Swscale

### 对应代码

- [player_core.cpp](../src/core/player_core.cpp)：`prepareVideoOutputFrame()`、`convertVideoFrameToYuv420()`
- [hw_device_factory.cpp](../src/platform/hw_device_factory.cpp)

### 注释版代码

```cpp
bool prepareVideoOutputFrame(AVFrame* decoded, VideoFrame& out) {
    AVPixelFormat format = static_cast<AVPixelFormat>(decoded->format);
    bool filtersEnabled = filterPipeline.hasEnabledVideoFilters();

    // 最优路径：renderer 能直接采样硬件 surface，且没有 CPU 滤镜。
    if (renderer.supportsNativeFrameFormat(format) && !filtersEnabled) {
        return true;                            // out 已保留硬件 AVFrame
    }

    AVFrame* source = decoded;
    ScopedAvFrame softwareFrame;

    if (format == hardwarePixelFormat) {
        av_hwframe_transfer_data(softwareFrame, decoded, 0); // GPU -> CPU
        av_frame_copy_props(softwareFrame, decoded);         // 保留 PTS/色彩属性
        source = softwareFrame;
    }

    if (renderer.supportsDirectFrameFormat(source->format) && !filtersEnabled) {
        av_frame_ref(out.frame, source);         // 引用 FFmpeg buffer，不复制像素
        return true;
    }

    if (source->format != AV_PIX_FMT_YUV420P) {
        return swscaleToYuv420(source, out.frame); // 通用软件 fallback
    }

    return av_frame_ref(out.frame, source) >= 0;
}
```

### 必须理解

- 硬解、硬件帧和零拷贝是三个不同概念。
- D3D11VA 与 D3D11 renderer 共享 device，才有机会直接采样 decoder surface。
- CPU 视频滤镜要求可写软件帧，会阻断 native hardware path。
- copy-back 和 swscale 都应保留 PTS、duration、serial 和色彩属性。
- 转为 YUV420P 会损失 P010/P016 等高位深信息。

## 9. A/V 同步与 Render 决策

### 对应代码

- [scheduler.cpp](../src/core/scheduler.cpp)：`pumpRenderOnce()`
- [clock.cpp](../src/core/clock.cpp)
- [player_core.cpp](../src/core/player_core.cpp)：`renderFrame()`

### 注释版代码

```cpp
VideoFrame frame = videoQueue.popNow();
if (!frame.valid || frame.serial != control.acceptedSerial) {
    drop(frame);                                  // 无效或旧时间线
}

while (running && !paused) {
    double master = clock.getTime();
    double diff = frame.pts - master;

    if (audioMaster && diff > earlySlack(frame)) {
        sleep(min(diff - earlySlack(frame), 4ms)); // 视频早到：小步等待并重读状态
        continue;
    }

    double lateThreshold = dynamicLateThreshold(frame, videoQueue.fillRatio());
    if (diff < lateThreshold) {
        drop(frame);                              // 视频严重晚到：避免延迟累积
        return;
    }
    break;
}

updateSubtitleOverlay(frame.pts);                 // 先更新字幕和 OSD
processVideoFiltersIfSoftware(frame);
renderer.renderFrame(frame);
renderer.present();
clock.setVideoClock(frame.pts);                   // 成功呈现后再推进视频时钟
```

### 必须理解

- 有音频时 master clock 来自设备实际消费进度。
- `diff = videoPts - masterClock`：正值表示视频早，负值表示视频晚。
- 等待按小块执行，期间重新读取 pause、stop 和 serial，避免长睡眠延迟控制响应。
- 队列越满，晚帧阈值可更积极，优先降低实时延迟。
- decoder 不能推进最终播放时钟，因为已解码不等于已呈现。

## 10. Audio Consumer 与 SDL Callback

### 对应代码

- [player_core.cpp](../src/core/player_core.cpp)：`startAudioConsumer()`
- [audio_player.cpp](../src/audio_player.cpp)：`play()`、`audioCallback()`

### 注释版代码

```cpp
// audio-consumer worker：AudioFrame queue 的消费者，PCM queue 的生产者
while (!stopRequested()) {
    double playedPts = audioPlayer.getPlaybackPts();
    if (playedPts > 0 && isAcceptedTimelineSerial(audioOutputSerial)) {
        double contentPts = max(0.0, playedPts - audioDelay);
        clock.setAudioClock(contentPts);          // 设备已消费位置作为主时钟
        position.store(contentPts);
    }

    if (audioPlayer.getBufferedSeconds() > 0.35) {
        sleep(2ms);                               // PCM 软背压
        continue;
    }

    AudioFrame frame;
    if (!audioFrameQueue.pop(frame, 5ms)) continue;
    if (frame.serial != acceptedSerial) continue;

    processS16AudioFilters(frame.samples);
    audioOutputSerial.store(frame.serial);
    audioPlayer.play(frame.samples, frame.pts + audioDelay);
}

// SDL 音频设备线程：PCM queue 的消费者
void audioCallback(uint8_t* output, int requestedBytes) {
    std::lock_guard lock(queueMutex);
    clearToSilence(output, requestedBytes);

    while (requestedBytes > 0 && !chunks.empty()) {
        AudioChunk& chunk = chunks.front();
        int count = min(requestedBytes, chunk.remainingBytes());
        mixWithVolume(output, chunk.currentData(), count);
        chunk.offset += count;

        playbackPts = chunk.pts +
            chunk.offset / bytesPerSecond;       // 真正消费到的时间

        if (chunk.finished()) chunks.pop();
    }
}
```

### 必须理解

- AudioFrame 是自有交错 S16 PCM；AudioChunk 增加 offset 支持分段设备请求。
- callback 是实时路径，不能做解码、文件 I/O 或长日志。
- 音频时钟不是最后一次 `play()` 提交的 PTS，而是 callback 已消费到的位置。
- 当前 PCM queue 没有硬容量，上游 0.35 秒门限是软背压。

## 11. Seek：完整时间线事务

### 对应代码

- [player_core.cpp](../src/core/player_core.cpp)：`seek()`、`applySeekSideEffects()`、`flushPipelines()`

### 注释版代码

```cpp
void seek(double target) {
    target = clamp(target, 0.0, duration);
    bool wasPlaying = (runState == Running);
    bool demuxWasRunning = demuxWorker.isRunning();

    TimelineSerial pending = allocateNextTimelineSerial();
    setPendingSeekSerial(pending);                // 立即拒绝旧时间线数据
    transitionRunState(Seeking);

    if (wasPlaying) scheduler.pause();
    if (demuxWasRunning) stopDemuxThread();       // request stop + queue wake + join

    transitionPipelinePhase(Flushing);
    flushPipelines();                             // packet/frame generation++

    bool ok = demuxer.seek(target);

    {
        std::scoped_lock lock(videoCodecMutex, audioCodecMutex);
        avcodec_flush_buffers(videoCodec);
        avcodec_flush_buffers(audioCodec);
        clearDecoderDrainAndPacketSerial();
        releaseAudioResampler();
    }

    audioPlayer.stop();                           // 清除设备中的旧 PCM
    flushPipelines();
    resetPositionClockAndSubtitle(target);

    if (ok) activateTimelineSerial(pending);
    else clearPendingSeekSerial();

    if (demuxWasRunning) startDemuxThread();
    if (wasPlaying) resumeSchedulerAndAudio();
}
```

### 必须理解

- 停 demux 是为了阻断旧 packet 继续进入队列。
- flush queue 不会影响已经弹出的数据，所以还需要 TimelineSerial。
- codec flush 清 B 帧和内部缓存；AudioPlayer stop 清旧声音。
- `std::scoped_lock` 同时锁两把 codec mutex，避免锁顺序反转。
- seek 失败时当前 position/Clock 一致性是值得主动讨论的边界。

## 12. Renderer 后端需要读懂什么

### 对应代码

- [sdl_video_renderer.cpp](../src/render/sdl_video_renderer.cpp)、[display.cpp](../src/display.cpp)
- [d3d11_video_renderer.cpp](../src/render/d3d11_video_renderer.cpp)
- [opengl_video_renderer.cpp](../src/render/opengl_video_renderer.cpp)
- [vulkan_video_renderer.cpp](../src/render/vulkan_video_renderer.cpp)

### 阅读表

| 后端 | 必须理解的代码块 | 注释重点 |
| --- | --- | --- |
| SDL | `init/renderFrame/present/Display::renderLoop` | Scheduler 提交到单槽，Display thread 更新 YUV texture 并 present |
| D3D11 | `init/renderFrame/present/nativeDeviceHandle` | 同线程 present、AVFrame 引用、共享 device、NV12/P010 plane SRV |
| OpenGL | `init/renderFrame/present/renderLoop` | GL context 线程亲和、pending frame、submission id、shader 色彩转换 |
| Vulkan | `renderFrame/present` | 当前 CPU swscale RGBA、staging copy、fence 和同步 present |

### 注释版统一接口

```cpp
class IVideoRenderer {
public:
    virtual bool init(const VideoRendererConfig&) = 0;

    // 调用期借用 VideoFrame；后端决定增加 AVFrame 引用、复制像素或立即上传。
    virtual void renderFrame(const VideoFrame&) = 0;
    virtual void present() = 0;

    // 区分硬件原生格式和可直接处理的软件格式。
    virtual bool supportsNativeFrameFormat(AVPixelFormat) const = 0;
    virtual bool supportsDirectFrameFormat(AVPixelFormat) const = 0;

    // 借用的平台设备句柄，用于 decoder/renderer 设备共享，不转移所有权。
    virtual void* nativeDeviceHandle() const = 0;
};
```

### 面试讲法

> 统一接口只约束提交和呈现语义，不强迫所有后端采用同一种线程或复制策略。D3D11 可以引用硬件 surface，OpenGL 软件路径需要复制到 context 所在线程，Vulkan 当前还有 CPU RGBA 中转。这是抽象统一与平台最优路径之间的平衡。

## 13. 字幕加载与逐帧 Overlay

### 对应代码

- [subtitle_parser.h](../include/subtitle/subtitle_parser.h)
- [srt_parser.cpp](../src/subtitle/srt_parser.cpp)
- [ass_parser.cpp](../src/subtitle/ass_parser.cpp)
- [embedded_subtitle_loader.cpp](../src/subtitle/embedded_subtitle_loader.cpp)
- [subtitle_timeline.cpp](../src/subtitle/subtitle_timeline.cpp)
- [player_core.cpp](../src/core/player_core.cpp)：`updateSubtitleOverlay()`

### 注释版代码

```cpp
void updateSubtitleOverlay(double videoPts) {
    double subtitleTime = videoPts - subtitleDelay;
    std::vector<SubtitleItem> active;

    {
        std::lock_guard lock(subtitleMutex);
        // ASS 允许 layer 和重叠事件，所以结果可能不止一条。
        auto indices = collectActiveSubtitleIndices(items, subtitleTime);

        if (indices != lastActiveIndices) {
            active = copyItems(indices);          // 锁内复制稳定快照
            lastActiveIndices = indices;
        }
    }

    overlaySink.setSubtitleClock(subtitleTime);   // 动画每帧更新
    if (activeChanged) {
        overlaySink.setSubtitleItems(active);     // 未持 subtitle mutex 调 renderer
    }
}
```

### 必须理解

- SRT、ASS、内嵌文本和位图最终统一为拥有型 `SubtitleItem`。
- 正字幕延迟表示晚出现，所以查询使用 `position - delay`。
- ASS 允许同一时间多个 layer 活动，不能只做单条二分查找。
- 锁内复制、锁外调用 renderer，避免持内部锁执行未知后端代码。
- 当前内嵌字幕整轨同步扫描和逐帧线性活动查询是可讨论的性能边界。

## 14. EOF、Deferred Stop 与失败恢复

### 对应代码

- [player_core.cpp](../src/core/player_core.cpp)：`onRenderIdle()`、`handleRuntimeFailure()`、`serviceDeferredStop()`
- [scheduler.cpp](../src/core/scheduler.cpp)：`runProtectedLoop()`

### 注释版代码

```cpp
// 可能运行在 decoder/render worker：只请求停止，不 join 自身。
bool handleRuntimeFailure(ErrorCode code, RecoveryPolicy policy) {
    emitOrStoreError(code);

    if (policy == EmitOnly) return false;
    if (policy == FailSession) armDeferredFailSession(code);

    transitionRunState(Stopping);
    transitionPipelinePhase(Flushing);
    invalidateTimeline();
    requestStop(demuxWorker, scheduler, audioConsumer);
    stopPacketQueues();                          // 唤醒阻塞 push/pop
    return true;
}

// control/event thread：可以安全 join 和释放资源。
void serviceDeferredStop() {
    if (!consumeDeferredStopPending()) return;

    stopDemuxThread();
    scheduler.stop();
    stopAudioConsumer();
    flushPipelines();
    audioPlayer.stop();

    if (hasDeferredFailSession()) {
        releaseSessionResources();
        transitionSessionState(Failed);
        emitErrorAfterUnlock();
    }
}

void onRenderIdle() {
    if (packetQueuesEofAndEmpty() &&
        frameQueuesEmpty() &&
        audioPlayer.bufferedSeconds() <= 0.001) {
        transitionRunState(Ended);
        requestDeferredStop();
    }
}
```

### 必须理解

- 工作线程直接 stop/close 可能自 join，或释放正在使用的 codec/renderer。
- deferred stop 将“请求”和“完成”拆开，控制线程负责危险收尾。
- Demux EOF 不等于播放结束，还要 decoder drain、frame queue 和设备缓冲清空。
- 当前 EOF 判定可进一步显式加入 decoder drained 状态。

## 15. Clock 与状态快照

### 对应代码

- [clock.h](../include/core/clock.h)、[clock.cpp](../src/core/clock.cpp)
- [player_core.h](../include/core/player_core.h)：`CoreStateSnapshot`
- [scheduler.h](../include/core/scheduler.h)：`SchedulerControlSnapshot`

### 注释版代码

```cpp
double Clock::getTime() const {
    switch (source.load()) {
    case Audio:
        return audioClock.load();                // SDL callback 消费进度
    case Video:
        return videoClock.load();                // 成功 present 的帧 PTS
    case System: {
        std::lock_guard lock(baseMutex);
        if (paused) return baseTime;
        return baseTime + steadyElapsed() * speed.load();
    }
    }
}

SchedulerControlSnapshot makeControlSnapshot() {
    std::lock_guard lock(coreStateMutex);
    return {
        runState,
        pipelinePhase,
        acceptedTimelineSerial(),
        clockPolicy,
        eofReached
    };                                           // 锁外只读值对象
}
```

### 必须理解

- system clock 使用 steady clock，避免系统时间调整影响播放。
- 高频标量用 atomic，组合状态用 mutex + snapshot。
- snapshot 避免 worker 长期持有核心状态锁，也防止读取到互相矛盾的字段组合。

## 16. 面试前源码自检清单

打开代码后，应能直接指出以下位置并解释：

1. `open()` 中 renderer 和 decoder fallback 循环在哪里。
2. demux worker 如何确保 AVPacket 异步生命周期。
3. packet/frame queue 的满、空、stop、EOF 和 generation 谓词。
4. Scheduler 三线程在哪里创建，如何停止和 join。
5. `avcodec_receive_frame()` 和 `avcodec_send_packet()` 的循环关系。
6. null packet drain 在什么条件下发生。
7. PTS 如何从 stream time base 转为秒。
8. AudioFrame 如何转换成 SDL S16 PCM。
9. SDL callback 如何从消费字节更新 playback PTS。
10. `pumpRenderOnce()` 如何等待和丢晚帧。
11. seek 为什么先发布 pending serial，再停 demux 和 flush。
12. 硬件帧在什么条件下 direct、copy-back 或 swscale。
13. D3D11VA 如何获得 renderer 的 D3D11 device。
14. 四个 renderer 哪些有自有线程，present 在哪里执行。
15. 字幕为什么可能同时返回多个活动项。
16. severe failure 为什么通过 deferred stop 收尾。
17. EOF 为什么必须等音频设备缓冲排空。
18. callback 可能在哪些线程触发，为什么不能假设都是 UI 线程。

## 17. 现场讲代码的推荐方式

不要从文件第一行顺序念代码。建议采用以下方式：

1. 先说这个函数解决什么问题。
2. 标出输入、输出和运行线程。
3. 标出数据所有权如何变化。
4. 标出等待、锁、atomic 或 serial 的同步点。
5. 讲正常路径。
6. 讲 EOF/错误/seek 等非正常路径。
7. 讲为什么没有选择更简单的方案。
8. 最后给出验证方法和当前边界。

示例：

> 这段 `decodeVideoFrame` 运行在视频 decoder worker，输入是独占的 DemuxPacket，输出是 move-only VideoFrame。它采用 receive-first 的 FFmpeg 状态机，EAGAIN 时才取 packet；packet queue EOF 后发送 null packet drain。每个 packet/frame 都带 TimelineSerial，避免 seek 后旧帧进入 renderer。这里的重点不是调用了两个 FFmpeg API，而是保证 packet 不丢、decoder drain 完整、时间线正确，并且错误能转交控制线程收尾。

## 18. 不需要死记的代码

以下内容理解职责即可，不需要背实现细节：

- main 中大量诊断 CLI 参数解析。
- 每个 renderer 的全部 shader、D3D/Vulkan 初始化样板代码。
- ASS 所有 override tag 的逐个解析分支。
- 平台打包脚本的每个参数。
- Logger 配置 parser 的全部容错分支。

面试重点应放在可迁移能力：数据流、时钟、并发、格式、设备、生命周期和诊断。平台 API 细节只有在应聘对应岗位或面试官继续深挖时再展开，具体分类、源码位置和掌握层级见 [平台 API 与项目 API 导读](13-platform-api-guide.md)。
