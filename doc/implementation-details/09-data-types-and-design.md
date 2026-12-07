# 核心数据类型与设计作用

本文集中说明重点模块操作的数据类型、所有权、单位、线程传递方式，以及采用这些类型的目的。具体执行过程仍以本目录其他文档为准。

## 1. 数据语义分类

| 分类 | 代表类型 | 规则 | 作用 |
| --- | --- | --- | --- |
| 独占移动 | `DemuxPacket`、`VideoFrame`、`unique_ptr<IVideoRenderer>` | 禁止或避免复制，通过 `std::move` 转移 | 降低大数据复制成本，明确释放责任 |
| 自有值对象 | `AudioFrame`、`SubtitleItem`、`MediaInfo`、Plan/Diagnostics | 对内部字符串、vector 或字节拥有生命周期 | 脱离 FFmpeg/调用者临时内存，适合缓存和跨线程传递 |
| 调用期借用 | `VideoFrame const&`、`VideoFrame&`、`uint8_t*`、host/device pointer | 只能在调用约定期间使用，不得释放 | 避免热路径复制，同时保持资源所有者不变 |
| 引用计数资源 | AVPacket/AVFrame buffer、`AVBufferRef`、COM device | 使用 FFmpeg ref API 或 `AddRef/Release` | 在 decoder、queue、renderer 间安全共享底层数据 |
| 状态快照 | `CoreStateSnapshot`、`SchedulerControlSnapshot`、Diagnostics | 在锁内复制，锁外只读 | 提供一致观察结果，缩短锁持有时间并降低模块耦合 |

## 2. 核心控制数据

| 类型 | 数据和单位 | 所有权/并发 | 为什么这样设计 |
| --- | --- | --- | --- |
| `PlaybackState` | 三态公开枚举 | atomic | UI 高频查询成本低，隐藏内部过渡状态 |
| `SessionState/RunState/PipelinePhase` | 会话、运行、管线三个维度 | 由 core state mutex 保护 | 避免单个状态枚举产生组合爆炸，并准确约束 worker 行为 |
| `CoreStateSnapshot` | 三维状态、EOF、seek、serial、结束原因 | 值复制 | 一次获得一致状态组合，适合回调和诊断 |
| `TimelineSerial` | `uint64_t`，0 无效 | 原子/快照传递 | 为 seek/stop 建立逻辑时间线，不依赖对象地址或队列清空时机 |
| `PlaybackOpenPlan` | renderer/decoder candidate vector 和原因 | 值对象 | 策略与执行分离，便于回退、测试和诊断 |

## 3. 媒体流水线数据

### DemuxPacket

由 `PacketPtr packet` 和 `TimelineSerial serial` 组成。PacketPtr 是 `unique_ptr<AVPacket, AvPacketDeleter>`。Demuxer 生成 packet 后保证其 buffer 可引用，再把独占 packet 移动进有界队列。

作用：压缩包通常较小但指向引用计数码流 buffer。移动 unique_ptr 既避免复制 AVPacket 管理对象，也确保 packet 只被一个解码线程消费。

### VideoFrame

字段包括拥有的 `AVFrame*`、PTS/时长秒、serial 和 valid。禁止复制，移动构造转移 AVFrame 所有权。

作用：AVFrame 可能引用多平面软件图像或 GPU decoder surface。复制 C++ wrapper 容易引起双重释放，复制像素成本又很高，因此显式 move-only 最符合资源语义。需要共享底层帧时使用 `av_frame_ref()`。

### AudioFrame

字段包括自有 `vector<uint8_t> samples`、PTS/时长秒、serial、sample rate Hz、channels 和 valid。当前 samples 是 interleaved packed S16 PCM。

作用：完成重采样后将音频转为独立连续字节，使音频消费线程和 SDL callback 不依赖 decoder AVFrame。音频块相对视频帧较小，拥有型 vector 简化了排队和清理。

## 4. 队列数据

`ThreadSafeQueue<T>` 用于 DemuxPacket，具有容量、EOF、stop 和 generation；`FrameQueue<T>` 用于 VideoFrame/AudioFrame，只有移动 push，并提供 fill ratio 和 stats。

有界容量的作用是限制内存并形成自然背压。generation 的作用是让 flush 前已进入等待的操作失效；TimelineSerial 则继续保护已经离开队列的数据。两者解决不同层次的问题。

## 5. 媒体元数据

`MediaInfo` 使用整数尺寸/采样参数、秒单位 duration、浮点 FPS、原始 `AVRational` time base 和拥有型章节 vector。`ChapterInfo` 使用秒单位起止时间和拥有型标题。

作用：应用和核心控制统一使用秒，降低不同 stream time base 带来的复杂度；保留 AVRational 则允许解码层在需要时执行精确 PTS 换算。

## 6. Renderer 数据

`IVideoRenderer::renderFrame(const VideoFrame&)` 只借用输入。D3D11 可 `av_frame_ref()` 保存硬件 frame，OpenGL 可复制软件平面，SDL/Vulkan 可在调用内转换。`VideoRendererConfig` 是最小初始化值对象，`RendererDiagnostics` 是跨后端复制快照。

作用：统一接口不强迫所有后端使用同一种复制/同步策略。后端可以根据 GPU API 的资源规则选择最合适的持有方式，同时 PlayerCore 保持后端无关。

## 7. 音频设备数据

AudioPlayer 内部 `AudioChunk` 拥有 PCM vector、字节 offset 和起始 PTS。SDL callback 分段消费 chunk，并按 `sample_rate * channels * bytes_per_sample` 把已消费字节换算成播放时间。

作用：字节 offset 支持 callback 请求大小与提交块大小不一致；以实际消费位置更新 PTS，可反映设备真正播放进度，而不是生产线程提交进度。

## 8. 字幕数据

`SubtitleItem` 是统一拥有型显示对象，包含文本、样式、动画、绘图和 bitmap。`SubtitleBitmap` 拥有 RGBA 字节，`SubtitleTextRun` 表示局部样式范围，`EmbeddedSubtitleTrackInfo` 表示轨道 metadata。

作用：解析器和 renderer 通过统一数据模型解耦。SRT、ASS、文本内嵌和 PGS/DVD bitmap 都能进入同一时间线和 overlay 接口；renderer 无需持有 FFmpeg subtitle decoder 对象。

## 9. Filter 和 Plugin 数据

视频 filter 操作借用 `VideoFrame&` 并原地修改；音频 filter 操作借用 `uint8_t*` S16 buffer。Pipeline 用 unique_ptr 独占 filter。PluginDescriptor 是宿主复制的拥有型 metadata（插件侧为 C 结构体 `vp_plugin_descriptor`，字符串只需在 query 调用期间有效），`vp_host_api` 指针只在插件初始化/关闭调用期间借用。插件滤镜实例由宿主代理持有并共享动态库租约。

作用：原地 filter 避免大媒体 buffer 复制；unique_ptr 明确实例销毁；host 借用防止插件接管宿主。不过这些性能导向接口要求严格约束格式、线程和 DLL 生命周期。

## 10. 应用和 Streaming 数据

- SettingsManager 将磁盘值保存为 `unordered_map<string,string>`，typed getter 返回 optional，便于区分未配置/转换失败并统一回退默认值。
- HotkeyManager 使用 `PlayerAction` 枚举到 key code 的映射，使物理输入与播放语义解耦。
- PlaylistItem 拥有 URI/title 和媒体摘要，vector 保持播放顺序。
- HlsManifest、DashManifest 和 AdaptiveStreamVariant 使用拥有型结构化值，解析后不依赖原 manifest 文本。
- HttpStreamDownloader 保存单线程可变字节 buffer、EOF/error 和 AVIO 状态。

## 11. 修改类型时的规则

1. 时间字段必须注明秒、毫秒、厘秒、样本数或字节数，不能只使用无单位整数。
2. 裸指针必须明确是拥有还是借用；异步缓存借用指针前必须转换为引用计数或自有副本。
3. `VideoFrame` 等昂贵资源保持 move-only，不应为了容器便利恢复复制。
4. snapshot 不得保存指向被锁对象内部容器的 reference/pointer。
5. 跨 timeline 的新数据类型必须携带 TimelineSerial，或明确证明不会跨 seek/stop 存活。
6. 新 filter 格式必须显式声明 pixel/sample format、plane、stride、bit depth 和可写性。
7. GPU 句柄共享必须使用对应引用计数规则，不能仅复制裸 handle。
8. 实时音频 callback 使用的数据应预先拥有、连续、无需阻塞 I/O 或复杂分配。
