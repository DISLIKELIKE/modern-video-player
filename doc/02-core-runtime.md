# 核心运行时

## 1. VideoPlayer 门面

文件：`include/video_player.h`、`src/video_player.cpp`。

`VideoPlayer` 通过 PImpl 风格持有 `std::unique_ptr<core::PlayerCore>`，把应用层 API 与内部状态机隔离。主要接口分为：

- 生命周期：open、play、pause、stop、close、seek、pumpEvents。
- 播放属性：音量、静音、速度、音频/字幕延迟、当前位置和总时长。
- 导航：章节、播放列表切换请求、百分比跳转、帧步进。
- 功能：A-B Repeat、截图、全屏、外挂字幕、内嵌字幕轨道选择。

门面通过状态和位置回调缓存公开状态。新增核心能力时，若需要稳定公开 API，应先在门面定义语义，再转发到 `PlayerCore`。

## 2. PlayerCore

文件：`include/core/player_core.h`、`src/core/player_core.cpp`。

`PlayerCore` 是主播放链的编排器和资源所有者，主要职责包括：

- 管理会话状态、运行状态和管线阶段。
- 创建并释放 Demuxer、decoder、renderer 和 AudioPlayer。
- 管理 packet/frame queue、timeline serial 和 codec flush。
- 驱动 Scheduler、demux worker 与 audio consumer worker。
- 处理输入请求、字幕 overlay、滤镜、错误恢复、EOF 和诊断快照。

内部状态不是单个布尔值，而是多个正交维度：SessionState 表示会话是否关闭/打开/就绪/失败；RunState 表示停止、启动、运行、暂停、seek、停止过程；PipelinePhase 表示正常、flush、drain 等数据阶段。公开 PlaybackState 是这些内部状态的映射。

## 3. Scheduler

文件：`include/core/scheduler.h`、`src/core/scheduler.cpp`。

Scheduler 固定管理三个工作循环：

| Worker | 输入 | 输出 | 主要职责 |
| --- | --- | --- | --- |
| 视频解码 | video packet queue | video frame queue | FFmpeg send/receive、drain、序列校验 |
| 音频解码 | audio packet queue | audio frame queue | 解码、重采样准备、drain |
| 视频渲染 | video frame queue | renderer | 时钟同步、早帧等待、晚帧丢弃、present |

Scheduler 通过回调调用 `PlayerCore` 所拥有的实际解码和渲染逻辑。无对应媒体流时，相关 worker 会快速返回并短暂等待，不会读取不存在的队列数据。

## 4. Clock 与同步

文件：`include/core/clock.h`、`src/core/clock.cpp`。

Clock 支持 Audio、Video、System 三种来源：

- Audio master：以 SDL 音频设备实际消费后的 PTS 为准，是存在有效音频输出时的首选。
- Video master：无音频输出时由已渲染视频帧推进。
- System clock：用于内部基准和需要按墙钟推进的场景。

渲染线程比较视频帧 PTS 和主时钟：帧过早则等待，帧过晚且超过动态阈值则丢弃。暂停会冻结时钟；修改倍速会改变时钟推进比例；seek 会把各时钟重定位到目标时间。

## 5. 队列与时间线安全

### ThreadSafeQueue

文件：`include/thread_safe_queue.h`。主要用于压缩 packet，支持容量限制、超时 push/pop、stop、EOF、clear 和 generation。

### FrameQueue

文件：`include/core/frame_queue.h`。用于解码帧，提供容量、填充率、统计、flush 和 generation。

### Timeline serial

generation 解决“队列被 flush 后旧阻塞操作仍继续”的问题；timeline serial 解决“旧时间线数据已经离开队列，仍可能在 decoder、audio 或 renderer 中提交”的问题。seek 和 stop 都会切换 serial，消费者必须拒绝不匹配的数据。

当前包队列容量为 256。视频帧队列按媒体属性在约 16 到 24 之间配置，音频帧队列约为 32 到 48。具体容量由核心初始化逻辑决定，不应在新模块中重复硬编码。

## 6. WorkerThread、TaskQueue 与 CommandQueue

- `WorkerThread`：封装线程启动、停止请求和 join，用于 demux/audio consumer 等核心 worker。
- `TaskQueue`：容量受限的通用任务队列，目前属于核心基础设施。
- `CommandQueue`：承载 Command/CommandType 的控制命令模型，目前主播放控制更多采用直接方法和输入请求。

后两者存在于核心目录，但文档和扩展代码应先确认真实引用关系，避免把基础类型误认为当前关键路径。

## 7. 故障与 EOF

- worker 内故障先记录并请求 deferred stop，由可安全 join 的控制线程完成收尾。
- decoder 收到队列 EOF 后发送空包完成 FFmpeg drain。
- 只有 packet queue、frame queue、decoder drain 和音频设备缓存都完成后，状态才进入 Ended。
- 失败恢复策略和 worker restart budget 位于核心类型中，修改时需要同时验证状态转换和线程退出顺序。
