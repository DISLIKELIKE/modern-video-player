# 扩展、滤镜与流媒体

## 1. 滤镜接口

目录：`include/filters/`、`src/filters/`。

滤镜体系由以下部分组成：

- `IFilter`：通用名称、初始化和启用状态契约。
- `IVideoFilter` / `IAudioFilter`：音视频处理接口。
- `FilterRegistry`：按名称保存 filter factory。
- `FilterPipeline`：PlayerCore 实际使用的音视频滤镜容器和执行入口。
- 内建滤镜：brightness、contrast、saturation、volume_balance。

PlayerCore 构造时注册内建滤镜。视频帧在提交 renderer 前处理，音频样本在提交 AudioPlayer 前处理。

### 性能与线程约束

- 视频滤镜需要可写软件帧时，会禁止硬件帧直接提交，产生下载/转换成本。
- 音频滤镜当前主要处理 16-bit 样本。
- Registry 返回的工厂可创建新实例；Pipeline 中的 filter 生命周期由管线管理。
- `getVideoFilter/getAudioFilter` 等裸指针访问不应与删除或插件卸载并发。

## 2. 插件系统

文件：`include/plugin/plugin_api.h`（纯 C）、`include/plugin/plugin_manager.h`、`src/plugin/plugin_manager.cpp`、`src/plugin/sample_logger_plugin.c`。

插件通过动态库和固定导出符号接入，API version 当前为 2，版本不符的插件拒绝加载。宿主通过 `vp_host_api` 函数表向插件提供日志和滤镜注册能力，插件以 `vp_video_filter_vtable` / `vp_audio_filter_vtable` 函数表注册滤镜；同名滤镜一律拒绝注册。PluginManager 负责加载、初始化、记录插件提供的滤镜并在卸载时注销。

当前插件主要由 `--plugin-check` 等自检路径加载，正常播放器启动没有完整的自动扫描和用户管理流程。

### ABI 风险

接口只传递 C 类型（结构体、函数指针、UTF-8 字符串、错误码），插件可由与宿主不同的编译器和运行库构建；示例插件以 C 语言编译以证明这一点。视频帧以 `vp_video_frame_view` 借用传递，首批仅支持 YUV420P 与 NV12，其他格式不交给插件。

### 卸载与实例生命周期

宿主用引用计数的库租约持有动态库：工厂与每个插件滤镜实例都持有租约。`unloadAll` 调用插件 shutdown 并注销工厂，若仍有存活实例，动态库延迟到最后一个实例销毁后释放。插件实现须允许 shutdown 之后仍对已有实例调用 process/destroy。

滤镜名称缺少命名空间和冲突所有权机制。同名注册可能覆盖其他 factory，卸载时也可能误注销后注册者。生产化插件系统前应增加 provider identity、冲突策略和引用生命周期管理。

## 3. HTTP 下载

文件：`http_stream_downloader.h/.cpp`。

HttpStreamDownloader 基于 FFmpeg AVIO 打开 URL 并读取数据，提供基础下载能力。当前缺少完整播放器级别通常需要的超时、取消、重试、限速、缓存策略和并发安全保证，调用方还需显式 close。

## 4. HLS 与 DASH parser

- `HlsManifestParser`：解析 HLS manifest 的基础标签和 variant 信息。
- `DashManifestParser`：解析 DASH MPD 的基础 representation 信息。

两者实现的是受控子集，适合诊断和基础验证。它们不覆盖完整 HLS 加密、live reload、discontinuity、URL 基址解析，也不覆盖完整 DASH SegmentTemplate/Timeline 等规范。

## 5. AdaptiveBitrateSelector

文件：`adaptive_bitrate_selector.h/.cpp`。

ABR selector 根据可用 representation 和带宽估计选择码率，提供算法基础。但当前没有与 Demuxer、分片下载、buffer health 和 renderer/decoder 切换形成完整在线自适应播放链。

## 6. 当前接入边界

```mermaid
flowchart LR
    URL[URL] --> FFmpegDemux[FFmpeg Demuxer direct open]
    FFmpegDemux --> MainPlayback[Current playback pipeline]
    HTTP[HttpStreamDownloader] --> Checks[Streaming checks]
    HLS[HLS parser] --> Checks
    DASH[DASH parser] --> Checks
    ABR[ABR selector] --> Checks
    Checks -. not yet wired .-> MainPlayback
```

普通 URL 播放由 FFmpeg Demuxer 直接处理。streaming 目录中的组件主要服务于 `--streaming-buffer-check`、`--adaptive-bitrate-check` 等验证路径，不能称为完整在线播放实现。

## 7. 建设完整流媒体链所需能力

至少需要统一 URL/manifest 输入层、相对 URL 解析、分片调度、live manifest 刷新、缓存和 backpressure、超时/取消/重试、加密和 key 管理、带宽与 buffer 联合估计、representation 切换、时间线连续性，以及通过自定义 AVIO 向 FFmpeg Demuxer 暴露连续数据源。
