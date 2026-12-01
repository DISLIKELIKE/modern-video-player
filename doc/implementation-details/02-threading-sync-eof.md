# 线程、同步、队列与 EOF 实现

完整的线程数量、逐队列生产者/消费者关系、renderer 后端差异和生命周期时序，另见 [10-thread-model.md](10-thread-model.md)。本文重点解释队列代际、时间线和 EOF 机制。

## 1. 所属代码

- Scheduler：[include/core/scheduler.h](../../include/core/scheduler.h)、[src/core/scheduler.cpp](../../src/core/scheduler.cpp)
- Worker 封装：[include/core/worker_thread.h](../../include/core/worker_thread.h)、[src/core/worker_thread.cpp](../../src/core/worker_thread.cpp)
- packet queue：[include/thread_safe_queue.h](../../include/thread_safe_queue.h)
- frame queue：[include/core/frame_queue.h](../../include/core/frame_queue.h)
- 帧与 timeline：[include/core/frame.h](../../include/core/frame.h)
- 线程回调实现：[src/core/player_core.cpp](../../src/core/player_core.cpp)
- Clock：[include/core/clock.h](../../include/core/clock.h)、[src/core/clock.cpp](../../src/core/clock.cpp)

## 2. 五类工作线程

```mermaid
flowchart LR
    DW[Demux worker] --> VP[video packet queue]
    DW --> AP[audio packet queue]
    VP --> VD[Scheduler video decoder]
    AP --> AD[Scheduler audio decoder]
    VD --> VF[video frame queue]
    AD --> AF[audio frame queue]
    VF --> RT[Scheduler render thread]
    AF --> AC[Audio consumer worker]
    RT --> VR[IVideoRenderer]
    AC --> AO[AudioPlayer]
```

## 2.1 操作的数据类型与设计作用

| 类型 | 所有权与线程传递 | 设计作用 |
| --- | --- | --- |
| `DemuxPacket` | `PacketPtr` 加 `TimelineSerial`；`PacketPtr` 是带 `av_packet_free` deleter 的 `unique_ptr<AVPacket>`，通过移动进入 packet queue | 保证每个压缩包只有一个明确所有者，避免跨线程手工引用计数和重复释放 |
| `VideoFrame` | 拥有 `AVFrame*`，禁止复制、允许移动；附带秒单位 PTS/duration、serial 和 valid | 移动对象只转移 AVFrame 所有权，不复制高分辨率像素或 GPU surface |
| `AudioFrame` | 拥有 `vector<uint8_t>` PCM，通常以右值移动；附带 sample rate、channels、PTS/duration 和 serial | 音频转成自有连续字节后脱离 FFmpeg frame 生命周期，便于跨线程排队和 SDL 消费 |
| `ThreadSafeQueue<DemuxPacket>` | 有界 `queue<T>`，支持 move push/pop、EOF、stop、generation | 同时提供背压、生产结束语义和 flush 后旧等待操作失效 |
| `FrameQueue<VideoFrame/AudioFrame>` | 只接受右值，使用 not-empty/not-full 条件变量 | 强制大对象按移动语义传递，并分别唤醒生产者和消费者 |
| `FrameQueueStats` | size、capacity、peak、push timeout、generation 的值快照 | 供 Scheduler 背压和 diagnostics 使用，不暴露内部容器或锁 |
| `SchedulerControlSnapshot` | 当前运行/管线/时钟策略等值类型 | worker 每轮读取一致控制面，减少直接访问 PlayerCore 可变成员的耦合 |
| `Clock` | 原子音频/视频时间、速度和 source；system base 由 mutex 保护 | 高频读写不必争抢单一大锁，同时用 steady clock 避免系统时间调整影响播放 |

这里采用“队列拥有数据、消费者移动取走”的模型。其作用是把跨线程生命周期落实到 C++ 类型系统中：队列不保存借用裸指针，flush 或线程退出时容器析构即可释放剩余 packet/frame。

### Demux worker

由 `PlayerCore::startDemuxThread()` 创建。循环调用 `Demuxer::readPacket()`，按 stream index 投递 packet。启动时捕获当前 `demux_serial`，所有 packet 都携带该 serial。EOF 时设置 packet queue EOF 和核心 EOF 标记。

`stopDemuxThread()` 请求停止，stop packet queue 唤醒阻塞 push，join 后再恢复 queue 可用状态。

### 视频/音频解码线程

由 `Scheduler::start()` 创建，入口分别是 `videoDecoderLoop()` 和 `audioDecoderLoop()`。它们调用 PlayerCore 注册的 decoder callback，把输出推入 frame queue。

暂停、Seeking、Flushing 时不继续解码。视频队列约在 92% 时背压、降至 65% 后恢复；音频约为 94%/70%。阈值用于避免队列在高负载下频繁启停。

### 视频渲染线程

入口 `renderLoop()`，每轮调用 `pumpRenderOnce()`。它读取当前 Scheduler control snapshot，取出可接受 serial 的视频帧，执行时钟比较、等待或丢弃，然后调用 PlayerCore 的 `renderFrame()`。

### 音频消费线程

由 `PlayerCore::startAudioConsumer()` 创建。它从 audio frame queue 取 PCM，检查 serial，执行音频滤镜与 delay，调用 `AudioPlayer::play()`。AudioPlayer 缓冲超过限制时由外层循环背压。

## 3. WorkerThread 停止语义

WorkerThread 把“请求停止”和“等待线程结束”分开：

- `requestStop()` 只设置原子标记。
- 队列 stop/flush 用于唤醒正等待条件变量的线程。
- `join()` 等待线程体结束并回收系统线程。
- 线程体自然返回后仍需 join 或 `joinIfFinished()`。

重点：停止标记本身不能唤醒 queue pop/push。每条停止路径都必须同时处理线程正在等待的阻塞源。

## 4. generation 与 timeline serial

项目使用两层失效机制。

### Queue generation

`ThreadSafeQueue::clear()` 和 `FrameQueue::flush()` 清空数据并递增 generation。阻塞 push/pop 在进入等待前记录 observed generation；被唤醒后发现 generation 已改变，就返回失败，不把旧操作延续到新管线。

### Timeline serial

DemuxPacket、VideoFrame 和 AudioFrame 都携带 TimelineSerial。seek/stop 分配新 serial，旧数据即使已经离开队列，也会在 decode、frame enqueue、audio submit、Scheduler render 和最终 renderer 提交边界被拒绝。

两者不能互相替代：generation 保护队列操作边界，serial 保护跨队列和正在处理的数据。

## 5. FFmpeg send/receive 与 drain

`decodeVideoFrame()` 和 `decodeAudioFrame()` 遵循 FFmpeg 协议：

1. 优先 `avcodec_receive_frame()` 读取 codec 已有输出。
2. 返回 EAGAIN 时从 packet queue 取包。
3. 校验 packet serial，再调用 `avcodec_send_packet()`。
4. packet queue EOF 且无剩余包时，发送 `nullptr` packet 启动 drain。
5. 持续 receive，直到 FFmpeg 返回 `AVERROR_EOF`。

发送空包成功后设置 `*_decoder_draining_`。seek 时必须 `avcodec_flush_buffers()` 并清该标记，否则新时间线 decoder 会保持旧 drain 状态。

## 6. EOF 判定

最终判定位于 `PlayerCore::onRenderIdle()`。它要求：

- packet queue 已 EOF 且为空。
- video/audio frame queue 为空。
- AudioPlayer 缓冲接近清空。
- 当前运行状态允许进入 Ended。

满足条件后异步停止 worker，设置 `EndedReason::Eof` 并进入 Ended。

重点实现边界：当前判定主要观察队列和音频缓冲，没有把 decoder drain completion 作为显式完整条件。队列瞬时为空但 codec 内仍有缓存帧时可能存在并发窗口。修复时应引入明确的 video/audio decoder drained 状态，而不是简单延迟 EOF。

## 7. A/V 同步

Clock 支持 Audio、Video、System 来源。

- Audio master 使用 `AudioPlayer::getPlaybackPts()`，表示设备实际消费进度。
- Video master 在帧成功 present 后更新视频时钟。
- System clock 基于 steady clock、base time 和 speed 推进。

Scheduler 在音频主时钟下：帧早到时分块等待，每次最多约 4 ms；晚帧阈值根据帧 duration 和视频队列填充率动态调整，约限制在 30 到 120 ms。队列越满，越积极丢弃晚帧。

视频主时钟下主要依据 frame duration 和上次提交墙钟时间调度，严重晚帧阈值更宽。Ended 状态可保持最后一帧而不继续做时钟同步。

## 8. 线程异常恢复

`Scheduler::runProtectedLoop()` 捕获线程异常，并按 restart budget 尝试重启。预算按时间窗口和次数限制，防止无限异常循环。

当前需要注意：Scheduler 重启预算耗尽后主要停止自身 running 标记，不一定同步通知 PlayerCore 进入失败状态，可能造成公开状态仍显示 Running。修改时应把 fatal worker exit 显式上报核心。

## 9. 修改时重点检查

- 新增队列操作是否支持 stop、flush 和 generation 唤醒。
- 所有跨线程数据是否携带并校验 timeline serial。
- 是否在 callback 或 worker 内直接 join 自身。
- EOF 是否等待 codec drain、frame queue 和设备缓冲全部结束。
- Audio master 是否继续使用设备已消费 PTS，而不是 decoded/submitted PTS。
- 队列背压是否会在 pause/stop/seek 时及时解除。
- Scheduler 状态和 PlayerCore 状态是否在 worker fatal exit 后一致。
