# 当前线程模型与生产者/消费者关系

## 1. 结论概览

正常播放一个同时包含视频和音频的媒体时，项目自身固定创建 5 条播放流水线工作线程：

1. Demux worker：读取容器 packet。
2. Scheduler video decoder：解码视频 packet。
3. Scheduler audio decoder：解码音频 packet并生成 PCM frame。
4. Scheduler render：同步视频帧并向 renderer 提交。
5. Audio consumer：向 AudioPlayer 提交 PCM。

除此之外还有：

- 1 条 main/control/event 线程，调用 open/play/pause/seek/stop 和 `pumpEvents()`。
- SDL 音频系统管理的 callback/device 线程，消费 AudioPlayer PCM queue。
- Software SDL 或 OpenGL renderer 各自创建的 1 条 renderer thread。
- D3D11 和 Vulkan 不创建项目级 renderer thread，present 在 Scheduler render 线程执行。

因此，不计算 FFmpeg codec、SDL 音频后端和 GPU 驱动可能创建的内部线程：

| Renderer | 控制线程 | 播放工作线程 | Renderer 自有线程 | SDL 音频回调 | 通常合计 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Software SDL | 1 | 5 | 1 | 1 | 8 |
| OpenGL | 1 | 5 | 1 | 1 | 8 |
| D3D11 | 1 | 5 | 0 | 1 | 7 |
| Vulkan | 1 | 5 | 0 | 1 | 7 |

Scheduler 即使遇到缺少视频流或音频流的媒体，仍创建三条线程；没有对应 decoder/queue 的线程会短暂休眠。因此上述是当前实现的线程结构，不是按流数量动态裁剪后的最小线程数。

软件视频解码当前显式限制为单线程；硬件视频和音频 decoder 允许 FFmpeg 自动配置内部线程，所以操作系统实际看到的进程线程数可能更多。

## 2. 总体线程拓扑

```mermaid
flowchart LR
    CT[Main / Control / Event thread]
    DW[Demux worker]
    VD[Scheduler video decoder]
    AD[Scheduler audio decoder]
    SR[Scheduler render]
    AC[Audio consumer]
    SDLA[SDL audio callback/device]
    RR[SDL or OpenGL renderer thread]
    GPU[Renderer / GPU / Driver]

    CT -->|state, commands, snapshots| DW
    CT -->|state, pause, stop| VD
    CT -->|state, pause, stop| AD
    CT -->|state, pause, stop| SR
    CT -->|SDL event pump| CT

    DW -->|1 producer| VPQ[(Video packet queue\ncapacity 256)]
    VPQ -->|1 consumer| VD
    DW -->|1 producer| APQ[(Audio packet queue\ncapacity 256)]
    APQ -->|1 consumer| AD

    VD -->|1 producer| VFQ[(Video frame queue\ncapacity 16-24)]
    VFQ -->|1 consumer| SR
    AD -->|1 producer| AFQ[(Audio frame queue\ncapacity 32-48)]
    AFQ -->|1 consumer| AC

    AC -->|1 producer| PCMQ[(AudioChunk queue\nsoft gate 0.35s)]
    PCMQ -->|1 consumer| SDLA

    SR -->|SDL/OpenGL latest-frame slot| RR
    RR --> GPU
    SR -->|D3D11/Vulkan synchronous present| GPU
```

主媒体管线本质上由四条严格的单生产者/单消费者队列组成：两个 packet queue 和两个 frame queue。PCM queue 也是逻辑上的 1:1；Software SDL/OpenGL 的 pending frame 槽同样是 1:1，但它是“最新帧覆盖槽”，不是 FIFO 队列。

## 3. 各线程职责

| 线程 | 创建位置 | 输入 | 输出 | 退出条件 |
| --- | --- | --- | --- | --- |
| Main/control/event | `src/main.cpp` | CLI、renderer 输入请求、状态回调 | PlayerCore 生命周期调用 | 应用退出 |
| Demux worker | `PlayerCore::startDemuxThread()` | Demuxer/FFmpeg input | video/audio `DemuxPacket` | stop request、Demuxer EOF 或错误 |
| Video decoder | `Scheduler::start()` | video packet queue | `VideoFrame` queue | Scheduler `running=false` |
| Audio decoder | `Scheduler::start()` | audio packet queue | `AudioFrame` queue | Scheduler `running=false` |
| Scheduler render | `Scheduler::start()` | video frame queue、Clock snapshot | renderer frame submission | Scheduler `running=false` |
| Audio consumer | `PlayerCore::startAudioConsumer()` | audio frame queue、AudioPlayer buffer state | AudioChunk/PCM queue | worker stop request |
| SDL audio callback | SDL 音频设备初始化 | AudioPlayer AudioChunk queue | 操作系统音频 stream | 音频设备 pause/close |
| SDL renderer thread | `Display::init()` | 单个 PendingVideoFrame 槽 | SDL texture/present | `render_running=false` |
| OpenGL renderer thread | OpenGL renderer init | 单个 pending frame 槽 | GL upload/shader/swap | `render_running=false` |

D3D11/Vulkan 的 `renderFrame()` 和 `present()` 在 Scheduler render 线程同步执行。若 GPU driver、swapchain 或 fence 阻塞，该线程会停止消费 video frame queue，随后背压逐级传播到 video decoder 和 demux worker。

## 4. 逐队列生产者/消费者

| 队列或交换槽 | 生产者 | 消费者 | P:C | 容量/行为 |
| --- | --- | --- | ---: | --- |
| Video packet queue | Demux worker | Scheduler video decoder | 1:1 | `ThreadSafeQueue<DemuxPacket>`，256 packets |
| Audio packet queue | Demux worker | Scheduler audio decoder | 1:1 | `ThreadSafeQueue<DemuxPacket>`，256 packets |
| Video frame queue | Scheduler video decoder | Scheduler render | 1:1 | `FrameQueue<VideoFrame>`，动态 16-24 frames |
| Audio frame queue | Scheduler audio decoder | Audio consumer | 1:1 | `FrameQueue<AudioFrame>`，动态 32-48 frames |
| AudioPlayer PCM queue | Audio consumer | SDL audio callback | 1:1 | `std::queue<AudioChunk>`，无硬容量，上游以 0.35 秒软门限背压 |
| Software SDL pending slot | Scheduler render | Display render thread | 1:1 | 单槽，后提交帧可替换未消费帧 |
| OpenGL pending slot | Scheduler render | OpenGL render thread | 1:1 | 单槽，submission id 可等待呈现并超时 |
| D3D11 current frame | Scheduler render | 同一线程 present | 同线程 | 单个 AVFrame 引用，无跨线程 FIFO |
| Vulkan RGBA snapshot | Scheduler render | 同一线程 present | 同线程 | 单个 RGBA snapshot，无 renderer worker |

### 为什么采用 1:1

- Demuxer 的 `AVFormatContext` 由单线程顺序读取，避免多个 reader 破坏容器读取位置。
- 每个 `AVCodecContext` 由单一 decoder worker 驱动，避免 send/receive 协议被并发调用。
- 视频时序由单一 render worker 决策，保证 frame PTS 顺序、丢帧统计和 Clock 更新一致。
- AudioPlayer 只有一个 PCM 提交者和一个设备消费者，简化 playback PTS 推导。

如果未来增加多个 decoder worker，不能只把 SPSC 队列改成 MPMC；还必须解决 codec context 并发、帧重排、serial、PTS 顺序和 drain 协调。

## 5. 队列同步实现

### Packet queue

`ThreadSafeQueue<T>` 使用一个 mutex 和一个 condition variable。push 在队列满时等待，pop 在队列空时等待；成功 push/pop 后 `notify_one()` 唤醒对端。

它还维护：

- `stopped`：停止时让 push/pop 退出并唤醒所有等待者。
- `eof`：生产结束后，消费者在空队列上不再继续等待。
- `generation`：clear 时递增，使 clear 前已经进入 wait 的 push/pop 返回失败。

Demux worker 对 packet push 使用约 20 ms timeout，失败后检查 stop 并短暂重试。decoder 也使用有超时 pop，以便周期性检查 Scheduler 状态和 timeline。

### Frame queue

`FrameQueue<T>` 使用一个 mutex、`not_empty` 和 `not_full` 两个 condition variable。只接受右值 push，保证 VideoFrame/AudioFrame 按移动语义传递。

`flush()` 清队列、递增 generation、短暂设置 flushed，并 `notify_all()` 唤醒生产者和消费者。generation 改变后，旧等待操作不能把 seek 前的 frame 放入新管线。

### PCM queue

AudioPlayer 使用 `queue_mutex_` 保护 `std::queue<AudioChunk>`。Audio consumer 调用 `play()` 复制/移动 PCM chunk 入队，SDL callback 持同一 mutex 分段消费。

PCM queue 没有固定容量。Audio consumer 通过 `getBufferedSeconds() > 0.35s` 暂停从 audio frame queue 取数据，形成软背压。它限制正常积累速度，但不是严格的内存上界。

### Renderer pending slot

Software SDL 和 OpenGL 使用 mutex、condition variable 和单个 pending frame。提交线程写入 pending frame 并通知 renderer thread；renderer thread 取走后清空槽。

它们选择单槽而不是 FIFO，是为了优先显示最新帧，避免 GPU 或窗口线程落后时积累大量过期画面。代价是中间提交帧可能被主动覆盖。OpenGL 通过 submission id 记录已提交/已呈现关系；Software SDL 没有同等级别的提交确认。

## 6. 控制状态同步

PlayerCore 的权威状态由 `core_state_mutex_` 保护，包括 SessionState、RunState、PipelinePhase、EOF、pending seek、timeline serial 和结束原因。

工作线程不长期持有该锁。PlayerCore 在锁内复制 `CoreStateSnapshot`，再生成 `SchedulerControlSnapshot`；Scheduler 每轮读取快照决定是否允许 decoder 或 renderer 工作。

高频简单字段使用 atomic，例如：

- Scheduler `running/paused`。
- position、volume、speed、audio/subtitle delay。
- audio/video Clock 值。
- stop requested、EOF 和 diagnostics counters。

Scheduler 暂停和状态门控主要采用 1-5 ms sleep 轮询，不使用统一状态 condition variable。实现简单且避免复杂唤醒协议，但会产生少量调度延迟和空转。

## 7. 数据时间线同步

同步不仅依赖 mutex，还使用两层代际：

1. Queue generation：解决 flush 时仍在条件变量中等待的旧 push/pop。
2. TimelineSerial：解决已经离开队列、正在 decoder/filter/renderer/audio 中处理的旧数据。

每个 DemuxPacket、VideoFrame 和 AudioFrame 都携带 serial。seek 先发布 pending serial，Scheduler 随即把它作为 accepted serial；旧 packet/frame 即使逃过 flush，也会在 packet dequeue、decode output、frame enqueue、audio submit 和 render submit 等边界被丢弃。

generation 不能替代 serial，因为队列无法控制已经弹出的数据；serial 也不能替代 generation，因为旧阻塞 push 可能在 clear 后才成功进入队列。

## 8. A/V 同步

音频设备可用时采用 Audio master：

- SDL callback 按真正消费的字节数更新 AudioPlayer playback PTS。
- Audio consumer 读取 playback PTS，扣除 audio delay 后更新 Clock 和 position。
- Scheduler render 比较视频帧 PTS 与 Audio Clock，早到则等待，严重晚到则丢弃。

无音频输出时采用 Video master：帧成功 present 后更新 Video Clock 和 position，下一帧主要按 frame duration 调度。

这里没有让 video decoder 或 audio decoder 直接推进主时钟，因为“已解码”不等于“已经呈现/播放”。时钟更新放在最终消费端，可以反映 renderer 和设备缓冲造成的真实延迟。

## 9. 生命周期如何协调线程

### Play

从 Stopped 播放时，PlayerCore 先进入 Starting/Normal，再依次启动 demux worker、audio consumer 和 Scheduler 三线程，最后进入 Running。队列在 worker 启动前恢复 start 状态。

### Pause/Resume

pause 设置 Scheduler paused，使 decoder/render 循环不继续工作；Clock 冻结，SDL 音频设备暂停。demux worker 不停止，会继续填充 packet queue，直到队列满后由背压阻塞。

resume 清 Scheduler paused、恢复 Clock 和 SDL 音频设备。线程和队列不重建，继续使用原 timeline。

### Seek

```mermaid
sequenceDiagram
    participant C as Control thread
    participant S as Scheduler workers
    participant D as Demux worker
    participant Q as Queues
    participant Codec as FFmpeg codecs
    participant A as AudioPlayer

    C->>C: publish pending TimelineSerial
    C->>S: pause
    C->>D: request stop and join
    C->>Q: clear/flush and increment generation
    C->>Codec: lock video+audio codec mutexes
    C->>Codec: avcodec_flush_buffers
    C->>A: stop and clear PCM
    C->>C: reset Clock/position/subtitle
    C->>C: activate pending serial
    C->>D: restart if previously running
    C->>S: resume if previously playing
```

seek 同时使用线程停止、队列 generation、codec mutex 和 timeline serial。缺少任何一层都可能留下旧 packet、旧 frame 或旧声音。

### Stop/Close

stop request 先激活新 serial，使所有在途旧数据失效；然后设置 worker stop requested、停止 packet queue、暂停音频设备。completion 阶段依次 join demux、停止并 join Scheduler、停止 audio consumer、flush 队列并清 AudioPlayer。

close 在所有提交者退出后，再释放 renderer、decoder/hardware context、Demuxer 和字幕/字体资源。这样 renderer thread 或 SDL callback 不会访问已经释放的帧和设备。

### EOF

Demux worker 设置 packet queue EOF。decoder 在 packet queue 空且 EOF 后向 FFmpeg 发送 null packet，继续 receive 直到 codec drain 完成。Scheduler render 的 idle callback 检查 packet/frame queue 和 PCM buffer，在全部排空后进入 Ended 并请求 worker 停止。

当前 EOF 收尾依赖 Scheduler render 的 idle callback，即使纯音频播放也需要常驻 render worker 负责最终生命周期判断。

### Worker failure

decoder/render worker 内错误不能直接 join 自身。它们只记录 failure 并请求 deferred stop；main/control 线程在 `pumpEvents()` 或后续 API 中调用 `serviceDeferredStop()`，完成 join 和资源释放。

Scheduler 三线程由 `runProtectedLoop()` 捕获异常并按预算重启；Demux WorkerThread 和 audio consumer 没有相同层级的异常重启包装。

## 10. 回调运行线程

| 回调或操作 | 线程 |
| --- | --- |
| Video decoder callback | Scheduler video decoder |
| Audio decoder callback | Scheduler audio decoder |
| Renderer callback、frame rendered、render idle | Scheduler render |
| AudioPlayer audio callback | SDL 音频设备线程 |
| Position changed | 有音频时主要为 audio consumer；无音频时主要为 render；seek 时也可能是 control |
| State changed | 通常 control；EOF 可来自 Scheduler render |
| Error callback | 可能来自 decoder worker、render worker或 control；FailSession 最终通知通常在 control |
| SDL 窗口/键鼠事件 | renderer 初始化时记录的 control/event 线程 |

用户回调没有统一 marshal 到 main/UI 线程。回调实现如果操作线程亲和对象，必须自行投递到目标线程，不能假设所有回调都在 main thread。

## 11. 当前重点风险

1. AudioPlayer PCM queue 无硬容量，0.35 秒是软背压，不是严格内存上界。
2. Software SDL/OpenGL 单槽会覆盖尚未呈现的中间帧，这是延迟优先的主动丢帧设计。
3. D3D11/Vulkan present 在 Scheduler render 线程同步执行，驱动阻塞会沿视频队列向上游传播。
4. Scheduler 使用 sleep 轮询状态，状态切换存在毫秒级响应延迟。
5. EOF 最终判定由 render idle 驱动，并需要进一步确保 decoder drain completion 无并发窗口。
6. 用户回调来自多个线程，没有 UI 线程封送。
7. Scheduler 重启预算耗尽后，需要确保 PlayerCore 公开状态同步进入失败或停止状态。
8. 修改为多生产者或多消费者会改变 codec 顺序、PTS 重排和 drain 语义，不能只替换队列实现。

## 12. 修改线程模型时的检查表

1. 新线程由谁创建、停止和 join？异常退出后谁回收？
2. 它生产和消费哪种数据，队列是 1:1、N:1、1:N 还是 N:N？
3. 队列是否有硬容量、超时、stop、EOF 和 flush 唤醒？
4. 跨 seek/stop 存活的数据是否携带 TimelineSerial？
5. 是否在持有 codec、queue、renderer 或 callback mutex 时等待另一个线程退出？
6. 回调在哪个线程执行，是否需要 marshal 到 UI/control thread？
7. GPU present 或音频 callback 阻塞时，背压是否能有界传播？
8. EOF 是否等待 Demuxer、decoder drain、frame queue 和设备 buffer 全部完成？
9. pause 是冻结线程、停止生产者还是仅禁止消费，恢复语义是否保持？
10. 实际线程数是否考虑 FFmpeg、SDL 和驱动内部线程，而非只统计 `std::thread`？
