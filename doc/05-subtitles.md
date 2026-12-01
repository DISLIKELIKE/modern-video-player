# 字幕子系统

## 1. 组件范围

字幕子系统位于 `include/subtitle/` 和 `src/subtitle/`，覆盖外挂文本字幕、内嵌文本字幕、位图字幕、附件字体、ASS 样式和时间线查询。它与 PlayerCore 和 renderer overlay 深度集成，是当前主播放能力的一部分。

## 2. 数据模型与解析接口

文件：`subtitle_parser.h`、`subtitle_parser.cpp`。

`ISubtitleParser` 是外挂字幕解析接口；`SubtitleItem` 是统一显示单元，包含起止时间、文本、样式、动画或 bitmap 数据。模型支持：

- 字体、字号、颜色、边框、阴影和位置。
- ASS fade、transition、karaoke 和 vector drawing 等扩展信息。
- 位图矩形及 RGBA/调色板转换后的像素数据。

`createParserForPath()` 根据扩展名选择具体 parser。新增外挂格式时应实现接口并扩展该工厂入口。

## 3. SRT 与 ASS

- `SrtParser`：解析序号、时间范围和文本，适合作为结构简单的外挂字幕路径。
- `AssParser`：解析 Script Info、Style、Events 和 override tags，生成更丰富的 `SubtitleStyle` 与动画信息。
- `libass_probe`：验证 libass shaping 和复杂样式能力，主要用于诊断和平台验收。

ASS 的真实呈现由 parser 结果、字体注册和 renderer 后端共同决定。只验证解析成功不足以证明视觉一致性，需要实际帧或截图回归。

## 4. 内嵌字幕

文件：`embedded_subtitle_loader.h/.cpp`。

主要能力包括：

- 枚举容器内字幕轨道及语言、forced、SDH 等元数据。
- 按 `EmbeddedSubtitleSelectionPolicy` 选择首选轨道。
- 手动指定 stream index 或按方向循环轨道。
- 解码文本及 PGS/DVD 等位图字幕。
- 对 live packet 或特定 codec 路径进行探测和结果汇总。

选择策略由语言偏好、forced policy、SDH policy 和显式 stream index 共同决定。CLI 可覆盖当前会话选择，但持久化语义由 main 中的设置装配决定。

## 5. 字幕时间线

文件：`subtitle_timeline.h/.cpp`。

SubtitleTimeline 保存排序后的字幕项，并根据播放时间查询活动项。PlayerCore 将主播放位置加上字幕延迟后查询时间线，再把活动项和字幕时钟提交给 `IRenderOverlaySink`。

seek、切轨、开关字幕或加载新外挂字幕时，必须重置相关活动状态，不能继续复用旧时间线的缓存结果。

## 6. 字体注册

文件：`subtitle_font_registry.h/.cpp`。

SubtitleFontRegistry 处理媒体 attachment font 的提取、临时注册、DirectWrite/fontconfig 集成和会话结束清理。字体生命周期应与播放会话绑定：open 注册，close 清理。

Windows 和 Linux 的字体发现机制不同，因此字体可见性必须通过平台诊断或实际渲染验证，不能只检查 attachment 已成功读取。

## 7. 渲染集成

PlayerCore 负责轨道选择和活动项计算，renderer 通过 `IRenderOverlaySink` 接收：

- 当前活动 `SubtitleItem` 列表。
- 字幕时钟。
- 当前轨道序号和轨道总数。
- 可展示的轨道标签目录。

renderer 负责最终绘制和后端资源管理。字幕逻辑应避免直接依赖 D3D11/OpenGL/Vulkan 类型，以保持选择与渲染解耦。

## 8. 验证重点

- SRT/ASS 基础时序、换行和编码。
- ASS 字体、描边、阴影、定位、karaoke、transform 和 vector drawing。
- 内嵌轨道语言/forced/SDH 策略和手动切换。
- PGS/DVD bitmap 的调色板、尺寸和定位。
- attachment font 注册和播放结束清理。
- seek、倍速、字幕延迟、暂停和逐帧下的时间线一致性。
- 不同 renderer 上的视觉结果和截图输出一致性。
