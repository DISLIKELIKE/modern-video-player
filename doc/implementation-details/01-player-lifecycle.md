# 播放生命周期与状态机实现

## 1. 所属代码

- 门面接口：[include/video_player.h](../../include/video_player.h)
- 门面转发：[src/video_player.cpp](../../src/video_player.cpp)
- 核心状态与资源成员：[include/core/player_core.h](../../include/core/player_core.h)
- 生命周期实现：[src/core/player_core.cpp](../../src/core/player_core.cpp)
- 后端计划：[include/core/playback_strategy.h](../../include/core/playback_strategy.h)、[src/core/playback_strategy.cpp](../../src/core/playback_strategy.cpp)

`VideoPlayer` 是应用可见的 facade，真正决定生命周期行为的是 `core::PlayerCore`。分析或修改播放控制时，应从 `VideoPlayer` 确认公开语义，再进入 `PlayerCore` 的状态转换和副作用函数。

## 2. 状态模型

PlayerCore 使用三个正交状态维度，而不是单个 `playing` 标记：

- `SessionState`：Closed、Opening、Ready、Closing、Failed 等会话状态。
- `RunState`：Stopped、Starting、Running、Pausing、Paused、Seeking、Stopping、Ended 等运行状态。
- `PipelinePhase`：Idle、Normal、Flushing、Draining 等数据管线阶段。

转换入口分别是 `transitionSessionState()`、`transitionRunState()` 和 `transitionPipelinePhase()`。`publishPlaybackStateFromInternalState()` 将内部组合映射为对外 PlaybackState。

重点：新增状态时不能只改枚举。必须同步检查允许转换、公开状态映射、Scheduler control snapshot、事件回调、deferred stop 和诊断输出。

## 2.1 操作的数据类型与设计作用

| 类型 | 主要数据 | 设计作用 |
| --- | --- | --- |
| `PlaybackState` | `Stopped/Playing/Paused`，存于原子变量 | 向 facade 和 UI 提供低成本、稳定的粗粒度状态，不暴露内部状态机复杂度 |
| `SessionState` | Closed、Opening、Ready、Closing、Failed | 单独表达媒体会话和资源是否存在，避免把“资源已打开”和“正在播放”混为一体 |
| `RunState` | Stopped、Starting、Running、Pausing、Paused、Stopping、Ended | 表达播放控制过程，允许区分稳定状态和过渡状态 |
| `PipelinePhase` | Idle、Normal、Seeking、Draining、Flushing | 表达数据管线当前是否允许生产/消费，供 Scheduler 和 worker 做统一门控 |
| `CoreStateSnapshot` | 三层状态、EOF、pending seek、deferred stop、serial、结束原因 | 在 mutex 下形成一致值快照，避免其他线程分别读取多个字段得到互相矛盾的组合 |
| `TimelineSerial` | `uint64_t`，`0` 无效 | 标记 packet/frame 所属时间线，使 seek/stop 后的旧数据能在多个提交边界被丢弃 |
| `FailureRecoveryPolicy` | EmitOnly、StopPlayback、FailSession | 把故障严重度编码为类型，使错误处理和资源收尾策略明确、可审查 |
| `PlaybackOpenPlan` | renderer/decoder 候选 vector、硬解许可和原因字符串 | 将“策略计算”与“资源初始化”分离，PlayerCore 只消费计划并执行 fallback |

播放位置、速度和音视频延迟使用 `double`，时间单位统一为秒；音量使用 `float`。统一单位减少 FFmpeg time base、毫秒配置和设备样本位置混用造成的换算错误。

## 3. open 的具体过程

入口：`PlayerCore::open(const std::string&)`。

```mermaid
flowchart TD
    A[open] --> B[close previous session]
    B --> C[Opening / Stopped / Idle]
    C --> D[Demuxer::open and stream detection]
    D --> E[attachments, subtitles, chapters]
    E --> F[PlaybackStrategy::buildOpenPlan]
    F --> G[renderer candidate init loop]
    G --> H[AudioPlayer optional init]
    H --> I[initDecoders candidate loops]
    I --> J[configure packet/frame queues]
    J --> K[select master clock]
    K --> L[allocate and activate timeline serial]
    L --> M[Ready / Stopped / Idle]
```

详细步骤：

1. 调用 `close()` 清理上一会话，保证 open 从统一初始状态开始。
2. 清除 EOF、pending seek、deferred stop、ended reason 和上一会话诊断。
3. `Demuxer::open()` 打开输入并提取媒体流、duration、FPS 和章节。
4. 注册媒体 attachment font，枚举并按策略加载内嵌字幕。
5. `PlaybackStrategy::buildOpenPlan()` 组合平台能力、配置和环境变量。
6. 对 renderer 候选执行 `isSupported -> RendererFactory::create -> init`，失败继续下一候选。
7. 初始化 AudioPlayer。视频文件可在音频初始化失败后退化为 video-only；纯音频文件不能这样回退。
8. `initDecoders()` 对视频 decoder 候选逐项创建 codec context，硬解失败后退回软件解码。
9. `configureFrameQueues()` 根据媒体属性设置帧队列容量，并创建实际流对应的 packet queue。
10. 重置位置、Clock、音频缓存和 decoder drain 状态。
11. 音频设备有效时选择 Audio master，否则选择 Video/System master。
12. 分配初始 timeline serial，进入 Ready/Stopped/Idle。

`open()` 只构造资源，不启动持续播放线程。若把线程启动提前到 open，会破坏当前“打开后可配置、play 才运行”的契约。

## 4. play、pause 与恢复

### play

入口：`PlayerCore::play()`。

- 如果当前是 Ended，先执行 `seek(0)`。
- 如果当前是 Paused，调用 `applyResumePlaybackSideEffects()`。
- 如果当前是 Stopped，进入 Starting/Normal，调用 `applyStartPlaybackSideEffects()`。

启动副作用依次建立 demux worker、audio consumer worker 和 Scheduler 的视频解码、音频解码、视频渲染线程。全部启动后进入 Running。

### pause

入口：`PlayerCore::pause()`，具体副作用在 `applyPausePlaybackSideEffects()`。

暂停 Scheduler、Clock 和 SDL 音频设备，但不 flush decoder 和队列，也不销毁线程。demux worker 可能继续读取，直到 packet queue 满后由背压阻塞。

### resume

PlayerCore 没有独立公开 `resume()`；恢复是 `play()` 对 Paused 状态的分支。底层顺序由 `applyResumePlaybackSideEffects()` 调用 Scheduler、Clock 和 AudioPlayer 的 resume。

重点：暂停态必须保留时间线和 codec 内部缓存。若在 pause 中 clear queue，会把“恢复”变成未完成的 seek/stop。

## 5. seek 的具体过程

入口：`PlayerCore::seek(double)`，主要副作用在 `applySeekSideEffects()`。

1. 将目标裁剪到合法时长范围。
2. 保存 seek 前是否播放、demux 是否运行。
3. `allocateNextTimelineSerial()` 分配新 serial，并通过 `setPendingSeekSerial()` 发布。
4. 进入 Seeking；暂停 Scheduler，停止 demux worker。
5. 进入 Flushing，调用 `flushPipelines()` 清 packet/frame queue 和音频缓存。
6. 调用 `Demuxer::seek()` 执行容器级跳转。
7. 在 video/audio codec mutex 下调用 `avcodec_flush_buffers()`。
8. 清除 decoder draining、decoder packet serial，释放或重建 resampler 状态。
9. 停止/清空 AudioPlayer，重置 position、Clock 和字幕活动状态。
10. 成功时 `activateTimelineSerial(pending)`；失败时清 pending，保留旧 active serial。
11. 按 seek 前状态重启 demux、恢复 Scheduler 和音频设备。

seek 的正确性依赖“停止生产者、flush 各层缓存、切换时间线、再恢复”的完整顺序。只调用 `Demuxer::seek()` 会留下 decoder、frame queue 和音频设备中的旧数据。

当前需要注意：seek 失败路径仍可能把公开 position/Clock 设置到请求目标，而 Demuxer 保持原位置；修改此处必须验证 UI 位置和实际帧 PTS 一致。

## 6. stop 与 close

### stop

`stop()` 先进入 Stopping/Flushing：

- `applyStopRequestSideEffects()` 先切换 timeline，使所有在途旧数据失效。
- 请求 demux、audio consumer 和 Scheduler 异步停止，并 stop packet queue 唤醒阻塞操作。
- `applyStopCompletionSideEffects()` join worker、flush 管线、停止音频、将 Demuxer seek 到零、重置位置和 Clock。
- 最终进入 Stopped/Idle。

### close

`close()` 进入 Closing，调用 stop，再执行 `applySessionReleaseSideEffects()`。释放顺序必须照顾硬件帧和设备引用：停止提交者并清缓存帧，关闭 renderer，释放 decoder/hardware context，关闭 Demuxer，最后清队列、字幕、字体和会话数据。

## 7. 失败恢复

`handleRuntimeFailure()` 支持三种策略：

- `EmitOnly`：仅通知错误，适合可保留会话的失败。
- `StopPlayback`：请求停止当前播放，但保留可重新操作的会话。
- `FailSession`：延迟停止后释放会话，进入 Failed。

worker 线程不能直接 join 自身或销毁其正在使用的资源，因此通过 `requestDeferredStop()` 和 `serviceDeferredStop()` 把收尾转移到控制线程。`pumpEvents()`、play、seek、stop 等入口会服务 deferred stop。

## 8. 修改时重点检查

- 所有状态转换是否同步更新三个状态维度。
- 是否在持有 codec/queue/renderer mutex 时 join 可能等待该锁的线程。
- seek/stop 是否先使旧 timeline 失效，再允许新数据提交。
- close 是否先停止生产者，再释放消费者或设备。
- 错误是否从 worker 转移到安全控制线程收尾。
- open 失败的局部资源是否按逆序释放。
- Ended 后再次 play、暂停后 play、重复 close 是否仍是幂等或可预测行为。
