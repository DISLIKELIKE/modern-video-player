# 媒体、解码与音频

## 1. Demuxer

文件：`include/demuxer.h`、`src/demuxer.cpp`。

Demuxer 封装 FFmpeg `AVFormatContext`，提供 open、readPacket、seek、close、流探测和章节信息。它维护视频、音频及相关流索引，并把容器信息整理为 `MediaInfo`。

open 成功后，`PlayerCore` 使用探测结果创建 decoder 和输出设备。readPacket 由独立 demux worker 调用，根据 stream index 把 packet 放入视频或音频有界队列。Demuxer 内部 mutex 串行化 open/read/seek/close，seek 前仍需停止读取 worker，避免语义上的并发时间线切换。

## 2. 解码器能力与工厂

文件：`include/decoder/decoder_capability.h`、`include/decoder/decoder_factory.h`、`src/decoder/decoder_factory.cpp`。

DecoderFactory 根据 codec、平台能力、硬解偏好和渲染计划生成候选顺序。软件解码始终作为最终回退。当前代码明确包含 Software、D3D11VA、VAAPI 等路径，DXVA2 和 VideoToolbox 等开关可能属于预留能力，必须结合平台探测结果判断可用性。

硬件解码通常需要 FFmpeg `AVHWDeviceContext`。Windows D3D11VA 可以尝试复用 D3D11 renderer 的原生设备，以减少设备不一致和帧传输成本；无法复用时由硬件设备工厂创建独立上下文。

## 3. 平台硬件设备

文件：`include/platform/hw_device_factory.h`、`src/platform/hw_device_factory.cpp`。

HwDeviceFactory 将项目内部 backend 枚举映射为 FFmpeg hardware device type，并负责创建、返回和释放设备上下文。新增硬解后端时需要同时更新：

1. 构建功能开关和 compile definition。
2. 平台能力探测。
3. DecoderFactory 候选排序。
4. HwDeviceFactory 映射与设备创建。
5. renderer 对目标硬件帧格式的支持或下载回软件帧路径。

## 4. 帧模型与内存

文件：`include/core/frame.h`、`src/core/frame.cpp`、`include/core/frame_pool.h`、`src/core/frame_pool.cpp`。

- `VideoFrame`：持有 AVFrame 引用、PTS、duration、timeline serial 和渲染所需元数据。
- `AudioFrame`：持有音频帧、PTS、采样等信息。
- `FramePool`：降低重复分配成本，管理可复用帧对象。

帧对象不可随意跨时间线复用。任何缓存或新滤镜都必须保留 serial，并在提交前校验当前活动时间线。

## 5. AudioPlayer

文件：`include/audio_player.h`、`src/audio_player.cpp`。

AudioPlayer 封装 SDL 音频设备和 PCM 缓冲，负责：

- 根据输入格式选择输出 sample rate、channel layout 和 SDL format。
- 提交解码/重采样后的 PCM。
- 暂停、恢复、停止、清空缓存。
- 音量、静音和实际播放 PTS 统计。
- Windows 默认音频输出端点探测及初始化诊断。

音频消费线程从 audio frame queue 取帧，完成必要的重采样和滤镜处理后提交到 AudioPlayer。SDL 音频回调/设备实际消费 PCM，并据此更新 playback PTS；主时钟不应直接以“已解码”或“已提交”的 PTS 代替“已播放”的 PTS。

## 6. AudioMixer 与 AudioEqualizer

文件：`include/audio/audio_mixer.h`、`src/audio/audio_mixer.cpp`、`include/audio/audio_equalizer.h`、`src/audio/audio_equalizer.cpp`。

这两个组件提供音频混合和均衡基础能力。当前主音频输出的核心仍位于 AudioPlayer 与音频滤镜管线中。扩展这些组件前应检查实际调用点，避免建立与 `filters::IAudioFilter` 重复的处理链。

## 7. Media FormatSupport

文件：`include/media/format_support.h`、`src/media/format_support.cpp`。

FormatSupport 提供静态格式信息、FFmpeg 运行时格式枚举，以及对高分辨率/高帧率媒体的启发式评估。该组件用于 capability/probe 和信息展示，不是 Demuxer 是否能成功打开文件的最终判定器，也不构成实时性能保证。

`include/media/ffmpeg_channel_layout_compat.h` 用于隔离不同 FFmpeg 版本的 channel layout API 差异。升级 FFmpeg 时应优先在此兼容层处理 API 变化。

## 8. 重要边界

- 视频滤镜通常要求软件可写帧，启用后可能失去硬件零拷贝。
- 音频滤镜当前主要覆盖 16-bit 输出路径，新增浮点输出前需扩展滤镜格式契约。
- decoder backend 的“已编译”不等于“运行时可用”，最终要以设备创建和 codec 初始化结果为准。
- URL 可由 FFmpeg Demuxer 直接打开，但这不代表项目 streaming 子系统已接入主播放链。
