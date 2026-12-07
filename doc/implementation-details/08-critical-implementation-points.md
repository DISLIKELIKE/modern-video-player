# 重点实现部分与注意事项

## 1. P0：必须优先保证正确的部分

### 生命周期和资源释放

所属代码：`PlayerCore::open/play/pause/seek/stop/close` 及 `apply*SideEffects()`。

必须保证生产者先停止、阻塞队列被唤醒、worker 被 join、在途 frame 引用被释放，最后才能销毁 renderer、decoder、hardware device 和 Demuxer。任何逆序都可能导致死锁、use-after-free 或 GPU 设备引用泄漏。

### Seek 和时间线

所属代码：`PlayerCore::seek()`、`applySeekSideEffects()`、`flushPipelines()`、queue generation 和 TimelineSerial。

seek 不是单次 FFmpeg API 调用，而是完整时间线事务。packet、decoder、frame queue、audio queue、AudioPlayer、Clock 和 subtitle 都必须同步重置。重点验证连续 seek、暂停态 seek、EOF 后 seek、seek 失败和 seek 后立即 close。

### A/V 同步和实时音频

所属代码：Scheduler `pumpRenderOnce()`、Clock、audio consumer 和 AudioPlayer callback。

Audio master 必须使用设备已消费 PTS。callback 不能阻塞或执行重操作。修改丢帧阈值时要同时观察队列水位、音频 underrun、视频抖动和 position 更新。

### EOF 和 decoder drain

所属代码：`decodeVideoFrame()`、`decodeAudioFrame()`、`onRenderIdle()`。

EOF 必须区分 Demuxer 不再产包、decoder 已 drain、frame queue 已空和音频设备已播完。当前 drain completion 与最终 EOF 判定之间存在可加强的一致性边界。

## 2. P1：影响跨平台和视觉结果的部分

### 后端候选与回退

所属代码：PlatformCapabilitiesProbe、PlaybackStrategy、DecoderFactory、RendererFactory 和 PlayerCore open/initDecoders。

必须区分代码存在、构建启用、运行时可用和 init 成功。新增后端不能只扩枚举，需要完成能力探测、排序、工厂、CMake、diagnostics 和回归。

### 硬解直通与帧转换

所属代码：`tryConfigureHardwareDecode()`、`configureD3D11HardwareFramesContext()`、`prepareVideoOutputFrame()`。

硬件帧直通依赖 decoder/renderer 共享设备和目标格式。启用滤镜、后端不支持或 direct path 失败时要可靠下载/转换，并保留 PTS、serial 和色彩元数据。

### Renderer 线程和设备资源

SDL/OpenGL 有自有 render thread，D3D11 主要同步提交，Vulkan 当前有重 CPU copy。所有后端都需要验证 init failure、resize、fullscreen、device loss、close 和窗口线程约束。

### 字幕与字体

内嵌字幕当前整轨同步扫描，复杂 ASS 和 attachment font 涉及额外生命周期。必须验证长文件、网络 URL、轨道切换、外部字幕优先级、Unicode、位图字幕和不同 renderer 降级。

## 3. P2：接入前必须先补设计的部分

### 滤镜

现有调用钩子已进入音视频线程，但实例装配不足，格式契约也不完整。启用前应明确 pixel/sample format、可写性、实例生命周期、锁外执行和配置入口。

### 插件

当前主要用于检查命令。生产接入前必须解决 DLL 卸载前实例销毁、provider ownership、名称冲突、ABI 和线程安全。

### Streaming

HTTP/HLS/DASH/ABR 是基础组件，不是完整主链。接入前先定义输入、取消、缓存、重试、直播刷新、时间线和 ABR 切换协议。

### SkinEngine 和遗留 Display

SkinEngine 尚未绑定实际 UI。Display 虽参与构建，但主链通过 renderer 抽象使用。重构或删除前要先确认调用和迁移目标，避免形成第二套 UI/显示架构。

## 4. 风险与验证矩阵

| 修改内容 | 最高风险 | 必做验证 |
| --- | --- | --- |
| 状态机/生命周期 | 死锁、重复释放、错误公开状态 | 完整生命周期、重复 open/close、worker failure |
| seek/queue | 旧帧旧声音、卡死、位置错误 | 连续/暂停/EOF/失败 seek，多后端 |
| Scheduler/Clock | 音画漂移、抖动、过度丢帧 | 长播放、倍速、音频延迟、队列压力 |
| Demux/decoder | drain 丢帧、硬解崩溃、无回退 | 多容器、软硬解、未知时长、损坏输入 |
| AudioPlayer | underrun、callback 阻塞、PTS 错误 | 有/无设备、静音、seek、纯音频 |
| Renderer | 黑屏、设备丢失、资源泄漏 | init fallback、resize、全屏、截图、字幕 |
| Subtitle | 阻塞、乱码、时序/样式错误 | SRT/ASS/PGS、字体、切轨、长文件 |
| Filter/plugin | 内存破坏、死锁、卸载后调用 | 格式矩阵、并发启停、插件 load/unload |
| Config/playlist | 路径错误、设置丢失 | 非默认工作目录、非法值、相对列表 |
| Streaming | 假 EOF、无限缓存、切换不连续 | 超时/取消/重试、live、buffer/ABR |

## 4.1 数据类型设计重点

代码审查时应优先识别数据属于哪种语义：

- **独占移动数据**：`DemuxPacket`、`VideoFrame`。用于昂贵或不可复制的 FFmpeg/GPU 资源，不能把接口随意改成复制传参。
- **自有可复制数据**：`AudioFrame::samples`、`SubtitleItem`、MediaInfo、各种 diagnostics snapshot。用于跨线程或跨模块稳定保存，不借用短生命周期 FFmpeg 内存。
- **调用期借用数据**：`VideoFrame const&`、`VideoFrame&`、音频 `uint8_t*`、`const vp_host_api*`、`vp_video_frame_view*`、native device handle。调用者必须保证使用期间有效，被调用方不得私自释放。
- **控制快照**：`CoreStateSnapshot`、`SchedulerControlSnapshot`、`PlaybackOpenPlan`。用于从锁保护状态生成一致只读视图，避免 worker 直接耦合核心内部成员。
- **引用计数底层资源**：AVPacket buffer、AVFrame buffer、`AVBufferRef`、D3D11 COM device。跨组件共享时必须通过对应 ref/AddRef API，而不是复制裸指针。

如果修改接口改变了上述语义，例如把借用指针缓存到异步线程、把 move-only frame 改成复制、或让 snapshot 持有内部容器引用，就会破坏当前生命周期和线程安全设计。

## 5. 代码审查检查表

1. 该改动属于控制线程、解码线程、渲染线程还是音频 callback？
2. 是否改变锁顺序，或在持锁状态调用未知/第三方 callback？
3. stop/seek/close 能否唤醒该代码正在等待的条件？
4. 数据是否携带正确 timeline serial，并在最终提交前再次校验？
5. 硬件/软件格式和所有 renderer backend 是否有明确定义？
6. 失败是 EmitOnly、StopPlayback 还是 FailSession，状态是否同步？
7. 资源释放是否晚于所有使用者退出，早于其依赖设备销毁？
8. 功能是主链能力、可选后端、诊断能力还是尚未接入骨架？
9. 是否需要更新 diagnostics、配置、CLI、打包或验证脚本？
10. 是否有最小可执行验证覆盖正常、失败和回退路径？
