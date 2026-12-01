# Demux、解码、帧转换与音频实现

## 1. 所属代码

- Demuxer：[include/demuxer.h](../../include/demuxer.h)、[src/demuxer.cpp](../../src/demuxer.cpp)
- DecoderFactory：[include/decoder/decoder_factory.h](../../include/decoder/decoder_factory.h)、[src/decoder/decoder_factory.cpp](../../src/decoder/decoder_factory.cpp)
- 硬件设备：[include/platform/hw_device_factory.h](../../include/platform/hw_device_factory.h)、[src/platform/hw_device_factory.cpp](../../src/platform/hw_device_factory.cpp)
- 核心解码与转换：[src/core/player_core.cpp](../../src/core/player_core.cpp)
- AudioPlayer：[include/audio_player.h](../../include/audio_player.h)、[src/audio_player.cpp](../../src/audio_player.cpp)

## 2. Demuxer 打开和读包

`Demuxer::open()` 为 FFmpeg 输入设置较大的 probe/analyze 参数和 `genpts`，再调用 `avformat_open_input()` 与 `avformat_find_stream_info()`。`detectStreams()` 优先使用 `av_find_best_stream()`，失败后线性寻找媒体流，并提取 time base、FPS、声道、duration 和章节。

`readPacket()` 与 `seek()` 共享 Demuxer mutex，保证 FFmpeg format context 不被并发访问。demux worker 仍应在 seek 前停止，因为互斥只能保证内存安全，不能自动保证 packet 属于正确时间线。

对于无 `packet->buf` 的 packet，投递异步队列前会调用 `av_packet_make_refcounted()`，避免原始 packet 生命周期结束后数据悬空。

需要注意：当前 `av_read_frame()` 的非成功结果主要按 EOF 处理，对网络输入的 EAGAIN、超时和真正 EOF 区分有限；未知 duration 也需要防止 `AV_NOPTS_VALUE` 传播为异常值。

## 2.1 操作的数据类型与设计作用

| 类型 | 字段或单位 | 设计作用 |
| --- | --- | --- |
| `MediaInfo` | stream index、width/height、FPS、sample rate Hz、channels、duration 秒、`AVRational` time base、章节 vector | 把 FFmpeg stream 元数据转换为核心易消费的值对象，同时保留原 time base 供精确换算 |
| `ChapterInfo` | start/end 秒、拥有型 title 字符串 | 统一不同容器的章节 time base，使应用导航只处理秒 |
| `AVFormatContext*` | Demuxer 独占，getter 返回借用指针 | 保留 FFmpeg 完整上下文供低层能力使用，但由 Demuxer 统一 open/close，避免多所有者释放 |
| `AVPacket` | 压缩码流数据和 stream index；包装为 `DemuxPacket` 后移动 | 保留 FFmpeg 引用计数 buffer，跨线程时不复制完整压缩数据 |
| `AVCodecContext*` | 每个候选单独分配，成功后由 PlayerCore 持有 | 候选失败可以完整释放并创建新上下文，避免失败配置污染软件 fallback |
| `AVBufferRef*` | FFmpeg hardware device/frames context 的引用计数句柄 | 允许 decoder、frame pool 和 renderer device 共享底层 GPU 资源生命周期 |
| `SwsContext*` | 像素转换缓存 | 复用转换配置，避免每帧重新创建 scaler |
| `SwrContext*` | 音频重采样缓存 | 保存重采样延迟和格式状态，在输入格式变化或 seek 时显式重建 |
| `AudioChunk` | 自有 `vector<uint8_t>`、字节 offset、起始 PTS 秒 | SDL callback 可以分段消费同一块 PCM，并按实际消费字节推进播放时钟 |
| `AudioInitReport` | 初始化结果和输出设备诊断值 | 把设备协商结果从布尔成功扩展为可观测信息，便于 fallback 和问题诊断 |

解码前保留 FFmpeg 原生 `AVPacket/AVFrame`，是为了利用引用计数和硬件帧能力；音频输出阶段转为自有 S16 PCM，是为了让实时 SDL callback 不再依赖 codec context 或 FFmpeg frame 生命周期。

## 3. Decoder 候选和打开阶段回退

`DecoderFactory::selectBackendOrder()` 根据 codec 白名单、平台 runtime capability 和硬解偏好生成顺序，并强制把 Software 放在最后。

`PlayerCore::initDecoders()` 对每个候选执行：

1. 查找 FFmpeg decoder。
2. 分配新的 AVCodecContext。
3. 从 stream codec parameters 复制配置。
4. 硬解候选调用 `tryConfigureHardwareDecode()`。
5. 配置 `get_format` 和硬件 frames context。
6. 调用 `avcodec_open2()`。
7. 失败时释放当前 context，继续下一候选。

回退只发生在 open 阶段。播放中出现 send/receive、格式转换或 renderer 错误时，不会自动重建下一 decoder，而是进入 StopPlayback 或 FailSession。

## 4. D3D11VA 设备共享

`tryConfigureHardwareDecode()` 先询问当前 renderer 的 `nativeDeviceHandle()`。D3D11 renderer 可以返回自身 `ID3D11Device*`，HwDeviceFactory 对其 AddRef，并写入 FFmpeg `AVD3D11VADeviceContext`。

共享设备的目标是让 decoder surface 可被 renderer 直接创建 Y/UV shader resource view，减少下载和复制。`configureD3D11HardwareFramesContext()` 尝试建立带 `D3D11_BIND_SHADER_RESOURCE` 的 frame pool。

如果无法共享设备，则由 `av_hwdevice_ctx_create()` 创建独立设备。VAAPI 设备节点可通过环境配置指定。

重点：硬解 context、frames context、AVFrame 和 renderer device 之间存在引用关系。close 时必须先停止提交并释放持有硬件帧的缓存，再关闭 renderer/decoder 设备。

## 5. 视频帧输出准备

入口：`PlayerCore::prepareVideoOutputFrame()`。

```mermaid
flowchart TD
    A[decoded AVFrame] --> B{hardware frame?}
    B -- yes --> C{renderer native support and no filters?}
    C -- yes --> D[retain AVFrame reference / direct path]
    C -- no --> E[av_hwframe_transfer_data]
    B -- no --> F{renderer accepts format and no filters?}
    F -- yes --> G[av_frame_ref]
    F -- no --> H[sws_scale to YUV420P]
    E --> F
    D --> I[VideoFrame queue]
    G --> I
    H --> I
```

启用视频滤镜时，即使 renderer 支持硬件帧，也要先下载并转换为软件可写帧。统一 YUV420P 转换会损失高位深精度，因此高位深/HDR 路径应尽量保持后端原生格式。

## 6. 音频解码和重采样

`decodeAudioFrame()` 同样执行 receive-first、send packet 和 EOF drain。得到 AVFrame 后，`ensureAudioResampler()` 比较输入格式、采样率、channel layout 与 SDL 实际输出；参数变化时重建 SwrContext。

输出固定适配 packed signed 16-bit PCM：

1. `swr_get_delay()` 计算历史延迟。
2. `av_rescale_rnd()` 估算目标样本数。
3. 分配输出 buffer。
4. `swr_convert()` 转换为交错 PCM。
5. 深拷贝到 AudioFrame 的字节容器，进入 audio frame queue。

## 7. AudioPlayer 队列与回调

`AudioPlayer::init()` 请求 SDL `AUDIO_S16SYS`，允许 SDL 调整频率和声道，但拒绝改变 sample format。`play()` 把 PCM 深拷贝为 AudioChunk 并放入内部队列。

SDL audio callback：

1. 对输出 buffer 清零。
2. 在 mutex 下读取队首 AudioChunk。
3. 使用 `SDL_MixAudioFormat()` 应用音量和静音。
4. 按实际消费字节更新 chunk offset。
5. chunk 完成后弹出队列。
6. 根据已消费样本更新 playback PTS。

AudioPlayer 内部队列没有严格硬容量，外层 audio consumer 通过 `getBufferedSeconds()` 实现背压。竞态下允许短时超出目标缓冲。

## 8. 实时音频注意事项

- callback 是实时线程，不能做文件 I/O、日志洪泛、动态设备初始化或长时间等待。
- callback 当前持 mutex 执行混音；生产线程不能长时间占用同一锁。
- 主时钟必须由 callback 已消费数据推进，不能改为 AudioPlayer::play 的提交时间。
- seek/stop 必须清 AudioPlayer 队列和 PTS 基准，否则旧声音会在新画面后继续播放。
- 扩展浮点 PCM 时，需要同步修改 SDL format、resampler 输出、音量混音和音频滤镜格式契约。

## 9. 修改时重点检查

- Demuxer 错误是否正确区分 EOF、暂时不可读和永久网络错误。
- decoder fallback 是否每次使用全新的 codec context。
- 硬件 AVFrame 是否在设备释放前全部解除引用。
- 帧转换是否保留 PTS、duration、serial 和色彩元数据。
- resampler 是否在输入格式变化、seek 和 close 时正确重建/释放。
- AudioPlayer callback 是否保持短小、无阻塞和无分配热点。
- 未知 duration、无音频设备和纯音频输入的行为是否分别验证。
