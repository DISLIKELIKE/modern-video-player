# 滤镜、插件与流媒体实现

## 1. 所属代码

- 滤镜接口和管线：[include/filters](../../include/filters)、[src/filters](../../src/filters)
- 插件 API 和管理器：[include/plugin](../../include/plugin)、[src/plugin](../../src/plugin)
- 流媒体基础设施：[include/streaming](../../include/streaming)、[src/streaming](../../src/streaming)
- 主链调用点：[src/core/player_core.cpp](../../src/core/player_core.cpp)
- 诊断装配：[src/main.cpp](../../src/main.cpp)

## 2. 滤镜注册和执行

`registerBuiltinFilters()` 把 brightness、contrast、saturation 和 volume_balance 的 factory 注册到全局 FilterRegistry。PlayerCore 构造时执行注册。

FilterPipeline 分别持有 video/audio filter 列表和 mutex。视频滤镜在 `PlayerCore::renderFrame()` 中、renderer 提交前执行；音频滤镜在 audio consumer 中、AudioPlayer 提交前执行。

当前重要事实：主播放装配没有从 FilterRegistry 创建实例并加入 FilterPipeline 的完整生产路径，因此管线调用点存在，但正常播放中的管线通常为空。内建滤镜和插件滤镜不等于已对用户启用。

## 2.1 操作的数据类型与设计作用

| 类型 | 数据契约 | 设计作用 |
| --- | --- | --- |
| `IFilter` | name、`FilterType`、enabled 和 `FilterPin` | 提供音视频滤镜共同生命周期和描述接口，Registry/Pipeline 无需知道具体实现类 |
| `FilterPin` | name 与 media format 字符串，不携带媒体数据 | 描述输入输出能力，为未来连接、校验和 UI 展示保留轻量元数据 |
| `IVideoFilter::process(VideoFrame&)` | 借用并原地修改 VideoFrame，不接管 AVFrame 所有权 | 避免每个滤镜复制完整视频帧，多个滤镜可按顺序处理同一可写帧 |
| `IAudioFilter::process(uint8_t*, size_t, int)` | 借用 interleaved S16 buffer；sample count 是跨声道样本元素数 | 直接处理连续 PCM，减少包装和复制，但要求格式契约必须明确 |
| `unique_ptr<IFilter>` | Registry factory 创建，Pipeline 独占实例 | 确保滤镜实例只有一个生命周期所有者，remove/clear 时自动析构 |
| `PluginDescriptor` | id/name/version/description/path、API version、enabled | 用可复制元数据描述动态模块，加载器无需长期借用插件内部字符串 |
| `const vp_host_api*` | initialize/shutdown 调用期借用的 C 函数表 | 插件可注册能力但不能拥有宿主，且不依赖宿主的 C++ 运行库 |
| `AdaptiveStreamVariant` | id 和 bandwidth bps | 为 ABR 算法提供最小、与 manifest 格式无关的候选模型 |
| `HlsManifest` / `DashManifest` | 拥有 variant/representation、URL 和 segment vector | parser 输出与原始文本解耦，后续下载和选择逻辑处理结构化数据 |
| `HttpStreamDownloader` buffer | 自有字节 vector、EOF/error、累计字节和借用/拥有的 AVIO 状态 | 把网络读取状态封装为单一可变对象，便于统计与分块消费 |

视频滤镜选择原地 `VideoFrame&` 是为了控制大帧复制成本；音频滤镜选择裸连续 buffer 是为了适配实时 PCM 热路径。两者都以性能换取了更严格的格式、可写性和生命周期要求。

## 3. 滤镜格式风险

部分内建视频滤镜直接访问 `AVFrame::data[0]` 并按宽度修改，隐含特定 YUV 平面和可写内存假设。真正启用前必须明确：

- 支持的 AVPixelFormat。
- plane、stride、负 stride 和 bit depth。
- AVFrame 是否可写，是否需要 `av_frame_make_writable()`。
- 硬件帧是否先下载。
- 色度平面是否应同时处理。

音频滤镜当前主要针对 packed S16 PCM。扩展其他 sample format 时不能继续把 buffer 解释为 `int16_t`。

## 4. FilterPipeline 并发

Pipeline 当前可能持 mutex 执行完整第三方 filter callback。慢滤镜会直接阻塞 render/audio worker；filter 内重入 add/remove/get API 可能死锁。

`getVideoFilter/getAudioFilter` 若在释放锁后返回裸指针，并发 remove 会产生悬空引用。更稳妥的设计是使用 `shared_ptr` 快照或在锁内复制稳定执行列表，再无锁调用。

## 5. 插件加载与卸载

PluginManager 加载动态库后检查 API version（当前为 2）、descriptor 和固定导出符号，调用插件 initialize。插件通过 `vp_host_api` 注册 C 滤镜函数表和日志，宿主为其生成 IVideoFilter/IAudioFilter 代理；Manager 记录当前插件注册的名称，卸载时从 Registry 注销并归还库租约。

当前插件只在显式 plugin check 中加载并立即卸载，正常播放器没有长期 PluginManager 生命周期。

注销 factory 不会销毁已经创建的 filter 实例。为此工厂和每个代理实例都持有库租约（`shared_ptr`，删除器调用 FreeLibrary/dlclose）；代理析构时先调用插件 destroy，再归还租约。因此实例在 `unloadAll` 后仍可安全使用和销毁，动态库在最后一个实例销毁后才释放，并记录“延迟释放”日志。

插件接口为纯 C ABI：只传递 C 结构体、函数指针和 UTF-8 字符串，宿主与插件不再需要相同的编译器、标准库或运行库。

## 6. HTTP/HLS/DASH/ABR

HttpStreamDownloader 使用 FFmpeg AVIO 同步读取到 vector buffer。前端 erase 消费会反复移动剩余数据，连续小块消费存在 $O(n)$ 内存搬移成本，适合改为 ring buffer 或读写游标。

HLS parser 提供基础 master/media playlist 解析，但不覆盖 encryption、byterange、map、discontinuity、live reload 等完整语义。DASH parser 主要提取有限 Representation/SegmentURL，不覆盖常见 SegmentTemplate、timeline 和复杂 namespace。

AdaptiveBitrateSelector 根据单次带宽估计和 headroom 选择可承受的最高码率，没有历史平滑、buffer health、滞回或实际切换执行。

## 7. 当前接入边界

上述 streaming 组件主要被 main 的诊断命令调用，没有连接到 PlayerCore/Demuxer 主链。普通 URL 能播放来自 FFmpeg protocol/demux 能力，不经过项目的 HLS/DASH/ABR 组件。

把 streaming 接入主链前需要先定义可取消输入源、manifest 刷新、分片缓存、重试、时间线连续性和自定义 AVIO 接口，而不是直接在 demux worker 中调用 parser。

## 8. 修改时重点检查

- filter 实例如何创建、排序、启停和持久化。
- filter callback 是否在锁外执行，并保持实例生命周期。
- 视频 pixel format 和音频 sample format 契约是否显式。
- 插件卸载前是否销毁所有插件代码实例。
- 插件名称冲突是否有 provider ownership。
- HTTP 读取是否支持超时、取消、重试和有界缓存。
- HLS/DASH parser 子集是否被误当作完整规范实现。
- ABR 是否同时考虑带宽、buffer、切换成本和时间线。
