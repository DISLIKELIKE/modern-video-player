# PlayerCore::open 拆分（候选第 4 项）

状态：**构建与不弹窗测试通过；播放行为待用户统一播放测试**

## 需求转译
- 目标：把约 285 行的 `PlayerCore::open` 按步骤提炼为私有方法，外部可观察行为不变（纯重构）。
- 用户指示（2026-12-10）：先修改，播放测试稍后统一进行。
- 输入：`src/core/player_core.cpp` 的 `open()`（修改前第 32–316 行）。
- 输出：`open()` 只保留编排逻辑，以下 4 段原样移入私有方法：
  - `selectInitialSubtitleTrack()`：附件字体注册、内嵌字幕轨列举与初选；
  - `recordStartupPlan(caps, plan)`：15 个 `startup_*` 字段赋值和 3 条启动策略日志；
  - `initVideoRenderer(info, plan, caps)`：渲染器候选循环、降级原因、输入源/叠加层绑定；
  - `initAudioOutput(info, has_video, has_audio)`：音频输出初始化与纯视频降级。
- 验收标准：
  - 构建退出码为 0；
  - 日志文本、调用顺序、失败时的 `ErrorCode`/message/reason、`startup_*` 取值与修改前一致；
  - 磁盘头为明文。
- 不在范围内：
  - `fail_open` 的释放逻辑；
  - `PlayerCore` 类拆分（候选第 5 项后半部分）；
  - `startup_*` 合并为结构体（候选第 6 项）；
  - 解码器初始化、队列与状态迁移部分。

## 关键设计
- 提炼出的渲染器和音频步骤会在失败时提前返回。它们不直接调用 `fail_open` 这个 lambda，而是返回 `OpenStepFailure{failed, code, message, reason}`，由 `open()` 调用 `fail_open`。
  - 这样 `fail_open` 的调用位置和执行顺序不变，都在 `open()` 栈帧内，状态迁移顺序也不变。
- `message`/`reason` 是字符串字面量（`const char*`），生命周期为静态，不存在悬挂。
- 失败分支中先设置 `startup_renderer_fallback_reason_`，再返回，与原先“先设置再 `fail_open`”的顺序一致。
- 纯音频且音频初始化失败时，先 `audio_player_.reset()` 再返回，顺序与原先一致。

## 已查阅知识库
- `Refactoring/30-重构手法速查.md`：提炼方法（Extract Method）；以方法对象取代方法（不采用，局部变量较少）。
- `CppQt_KnowledgeBase/90-AI上下文包/AI编码指令.md`：
  - 返回值结构体只含字面量指针和枚举，不涉及所有权；
  - `video_renderer_`/`audio_player_` 仍为 `unique_ptr` 成员，所有权不变；
  - 两个 `dynamic_cast` 得到的裸指针 `playback_input_source_`/`render_overlay_sink_` 沿用原有借用语义（借自 `video_renderer_`），本次不改变。
- 并发：`open()` 在调用线程同步执行，提炼不改变加锁位置（`subtitle_mutex_` 两处加锁原样保留在 `selectInitialSubtitleTrack` 内），不新增跨线程访问。
- 架构库第 16 节：不引入新的抽象，不适用。

## 修改内容
- `include/core/player_core.h`：+19 行，新增私有结构 `OpenStepFailure` 与 4 个私有方法声明，无公开接口变化。
- `src/core/player_core.cpp`：+172/−137 行。
  - `open()` 缩短为编排逻辑，约 120 行；
  - 新增 4 个方法，方法体逐行搬移自原 `open()`。
  - 核对方法：比较修改前后文件（去除缩进），原文件中“消失”的行只有 5 行 `return fail_open(...)`，已等价替换为 `return {true, code, message, reason}`，再由 `open()` 统一调用 `fail_open`。
- 回滚备份：`tmp/refactor-open/player_core.{cpp,h}.orig.txt`。

## 当前最终逻辑（open 编排顺序，与修改前一致）
1. 执行 `close()`，清理请求状态，迁移到 Opening 状态；
2. 打开 demuxer，失败时走 `fail_open`；
3. 执行 `selectInitialSubtitleTrack()`；
4. 构造 `PlaybackOpenRequest`，调用 `buildOpenPlan`；
5. 执行 `recordStartupPlan()`；
6. 执行 `rebuildChapterPoints()`；
7. 有视频时调用 `initVideoRenderer()`，失败则走 `fail_open`；无视频时记录 `no-video-stream`；
8. 调用 `initAudioOutput()`，失败（仅纯音频）则走 `fail_open`；
9. 执行 `initDecoders`，然后配置帧队列、包队列，设置时钟，迁移到 Ready 状态（这些部分均未改动）。

## 日志设计
- 纯重构，日志文本、级别和输出顺序均不变。

## 验证记录
- 构建：
  - 执行 `build.bat Release`，退出码为 0；
  - 编译、链接错误为 0，无警告；
  - 日志：`tmp/refactor-open/build.log`。
- 不弹窗单元测试：6/6 通过，包括：
  - `core_playback_strategy`
  - `core_decoder_order`
  - `core_control_mailbox`
  - `core_frame_queue`
  - `core_logger_shutdown`
  - `plugin_lifecycle`
  - 这些测试不直接调用 `PlayerCore::open`。
- 磁盘头：两个文件均为明文。BOM 与 LF 换行保持原样。
- **待统一播放测试**：
  - `player_async_control`：会打开媒体，可能弹窗；
  - `player_probe_*`、`player_device_lost`；
  - 实际播放：检查渲染器选择、音频初始化、内嵌字幕初选，以及 `--probe-file --json` 中 `startup_*` 字段与修改前是否一致；
  - 不存在文件与纯音频文件的失败路径。

## 修改历史
| 日期 | 修改内容 | 原因 | 验证结果 |
| --- | --- | --- | --- |
| 2026-12-10 | 提炼 open() 的 4 个步骤 | 用户要求先改、后统一播放测试 | 构建成功；不弹窗测试 6/6 通过；播放待验证 |

## 遗留问题与风险
- 15 个 `startup_*` 字段在 `close` 路径中逐个重置（`player_core.cpp` 的 `applySessionReleaseSideEffects` 一带），属于数据泥团，本次不处理。
- `initVideoRenderer` 在原有逻辑中会重置 `event_thread_id_`，这是原行为，已原样保留。
