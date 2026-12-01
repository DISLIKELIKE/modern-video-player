# 字幕实现过程

## 1. 所属代码

- 统一模型与工厂：[include/subtitle/subtitle_parser.h](../../include/subtitle/subtitle_parser.h)、[src/subtitle/subtitle_parser.cpp](../../src/subtitle/subtitle_parser.cpp)
- SRT：[include/subtitle/srt_parser.h](../../include/subtitle/srt_parser.h)、[src/subtitle/srt_parser.cpp](../../src/subtitle/srt_parser.cpp)
- ASS：[include/subtitle/ass_parser.h](../../include/subtitle/ass_parser.h)、[src/subtitle/ass_parser.cpp](../../src/subtitle/ass_parser.cpp)
- 内嵌字幕：[include/subtitle/embedded_subtitle_loader.h](../../include/subtitle/embedded_subtitle_loader.h)、[src/subtitle/embedded_subtitle_loader.cpp](../../src/subtitle/embedded_subtitle_loader.cpp)
- 时间线：[include/subtitle/subtitle_timeline.h](../../include/subtitle/subtitle_timeline.h)、[src/subtitle/subtitle_timeline.cpp](../../src/subtitle/subtitle_timeline.cpp)
- 字体：[include/subtitle/subtitle_font_registry.h](../../include/subtitle/subtitle_font_registry.h)、[src/subtitle/subtitle_font_registry.cpp](../../src/subtitle/subtitle_font_registry.cpp)
- 核心集成：[src/core/player_core.cpp](../../src/core/player_core.cpp)

## 2. 外挂字幕加载

main 在媒体打开后选择 CLI 指定字幕或同名字幕，再调用 `VideoPlayer::loadExternalSubtitle()`。该方法检查扩展名和文件存在性，`createParserForPath()` 根据 `.srt/.ass/.ssa` 创建 parser，解析后调用 `PlayerCore::setExternalSubtitles()`。

PlayerCore 对条目排序、保存 source path，并通过 `refreshActiveSubtitleTrackLocked()` 更新当前活动来源。只要外部字幕非空，它优先于内嵌字幕；清除外部字幕后恢复当前内嵌轨。

## 2.1 操作的数据类型与设计作用

| 类型 | 主要数据 | 设计作用 |
| --- | --- | --- |
| `SubtitleItem` | index/layer、起止秒、source path、文本、脚本分辨率、style、animation、drawing、bitmap 和 runs | 将 SRT、ASS、内嵌文本和位图字幕统一为 renderer 可消费的拥有型显示对象 |
| `SubtitleStyle` | 字体、RGBA、alignment、margin、border、outline、shadow、scale%、rotation 度、clip 和 position | 用结构化字段代替 renderer 重新解析 ASS 字符串，使不同后端共享同一语义模型 |
| `SubtitleStyleAnimation` | move、fade、transition 及秒单位时间 | 静态样式和时变参数分离，renderer 可用统一 subtitle clock 求当前动画状态 |
| `SubtitleTextRun` | 文本范围、局部样式和 karaoke 厘秒 | 支持一条字幕内部不同样式与逐字效果，无需拆成多个独立 SubtitleItem |
| `SubtitleBitmap` | 像素 x/y/width/height 和自有 RGBA 字节 vector | 将 PGS/DVD 调色板图像预转换为通用像素数据，renderer 不必依赖 FFmpeg subtitle rectangle |
| `EmbeddedSubtitleTrackInfo` | stream index、codec/language/title、default/forced/SDH、支持标记和 score | 把 FFmpeg metadata 转成稳定轨道目录，并保存选择策略所需信息 |
| `EmbeddedSubtitleSelectionPolicy` | language、forced、SDH 等枚举偏好 | 将用户偏好作为值对象传入选择算法，避免选择逻辑读取全局配置 |
| `vector<SubtitleItem>` | PlayerCore 在 mutex 下拥有，renderer 接口借用后复制 | 解析结果与 FFmpeg context 解耦，seek 和逐帧查询不需要再次访问 demux/decoder |

统一拥有型 `SubtitleItem` 的作用是把“解析/解码”和“逐帧渲染”彻底分开。代价是整轨字幕和位图可能占用较多内存，但换来了 seek、切换 renderer 和重复查询时无需重新解码。

## 3. SRT 解析

`SrtParser::parseStream()` 按字幕块读取序号、时间轴和文本行，非法块被跳过。条目使用默认样式并创建文本 run。

当前边界：时间格式主要接受逗号毫秒；HTML/样式标签不做完整解释；解析器不负责最终视觉布局。扩展 SRT 样式前要定义与 ASS run 模型的兼容方式。

## 4. ASS/SSA 解析

`AssParser::parseStream()` 读取 Script Info、V4/V4+ Styles 和 Events。Dialogue 解析后，`parseAssText()` 处理 override tags、可见文本、文本 run、karaoke、vector drawing 和动画。

支持范围包含字体、颜色/alpha、描边/阴影、定位/移动、裁剪、旋转/缩放/错切、fade、transform、karaoke 和 drawing。未知标签通常降级忽略，因此 parser 成功不代表与 libass 逐像素一致。

ASS run 的字符串位置与渲染后端的字符计数约定必须一致，尤其注意 UTF-8 code point 与 Windows UTF-16 code unit 差异。

## 5. 内嵌字幕加载

PlayerCore open 时注册 attachment font、列出字幕轨，并根据显式 stream、语言、forced、SDH 和 codec 支持度选轨。

`loadEmbeddedSubtitleTrack()` 当前会重新 `avformat_open_input()` 并扫描整文件：

- ASS/SSA packet 被收集并合成 ASS 文档，再交给 AssParser。
- 普通文本用 `avcodec_decode_subtitle2()` 解码，合成统一文本条目。
- PGS/DVD bitmap subtitle 解码 palette bitmap，转换为 RGBA rectangle。

切换内嵌轨也会同步重开并扫描完整媒体。长文件和网络 URL 可能明显阻塞控制线程，并产生重复网络读取，这是当前最重要的字幕性能边界。

## 6. 时间线与逐帧 overlay

`PlayerCore::updateSubtitleOverlay()` 使用 `position - subtitle_delay` 得到字幕时钟，查询活动条目。活动 index 集合变化时复制 SubtitleItem 并提交 renderer；动画时钟通过 `setSubtitleClock()` 每帧更新。

当前 `collectActiveSubtitleIndices()` 会线性扫描全部条目。复杂长字幕在每帧查询下约为 $O(FN)$。可优化为按 start time 二分定位候选区间，再维护仍未结束的活动集合。

区间判断使用闭区间，若前一条 end 与后一条 start 相等，边界帧可能同时显示两条。修改为半开区间前必须验证 ASS layer 和重叠字幕语义。

## 7. 字体生命周期

媒体 attachment font 在 open 时提取到缓存目录并注册，close 时注销并删除。外部字幕目录中的字体可能由 renderer 按 source path 延迟注册。

需要注意：外部来源的 per-source 字体缓存缺少完整释放路径时，长时间播放不同目录可能持续增长。字体注册应以会话或明确 cache policy 管理，异常退出也需要清理策略。

## 8. Renderer 差异

D3D11/OpenGL 对结构化 SubtitleItem、bitmap、动画和字体路径支持较完整。SDL/Vulkan 可能只提供降级文本或有限 overlay。验证字幕不能只跑 parser，应在目标 renderer 上检查实际截图或帧输出。

## 9. 修改时重点检查

- 外部字幕优先级和切内嵌轨后的显示语义。
- 长文件/网络输入的内嵌字幕同步整轨扫描阻塞。
- seek、pause、倍速和 subtitle delay 下的活动时间线。
- ASS 字符索引、Unicode、layer、动画和 drawing。
- PGS/DVD bitmap 的 palette、alpha、尺寸和位置。
- attachment/external font 的注册、缓存和 close 清理。
- 不同 renderer 的降级能力是否有明确 diagnostics。
