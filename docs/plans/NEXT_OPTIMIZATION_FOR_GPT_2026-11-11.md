# 下一轮优化执行文档（交给 GPT 编码）

## 0. 执行前必读

1. 严格遵守仓库根目录 `AGENTS.md`；每个任务先输出“需求转译”，再编码。
2. 每次只做一个任务（T 编号），完成构建与验证后再领取下一个；禁止一次性大补丁。
3. 修改前读取任务列出的“控制点”文件，核实与本文描述一致；不一致时停止并报告，不猜测补齐。
4. 每个任务在 `docs/ai-trace/2026-11-10-full-migration.md` 追加修改内容、验证记录和修改历史，并同步更新“当前最终逻辑”。
5. 不得修改 `AGENTS.md`；不得删除用户已有文件；不得改变已有 CLI 参数、报告字段名和退出码（0=PASS，2=FAIL），除非任务明确要求。
6. 新增流程使用中文日志，复用 `logger.h` 的 `LOG_*` 宏；高频帧路径不得逐帧打印。

### 构建与验证命令

```powershell
.\build.bat Debug            # 默认播放器
.\build.bat Release
.\build.bat Debug playlist   # 仅基础库（不依赖 FFmpeg/SDL）
```

最小回归（每个任务必跑）：

```powershell
$exe='.\build-vs2022-x64\Debug\modern-video-player.exe'
& 'C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe' `
  --test-dir build-vs2022-x64 -C Debug --output-on-failure -R 'player_|abr_'
& $exe --close-reopen-serial-check .\juren-30s.mp4 900
& $exe --windows-backend-check .\juren-30s.mp4
```

注意：CTest 必须用 `-R` 显式选择测试名（全量调用会出现“No tests were found”工具异常）。
构建若报 `FTK1013`（tlog 缺少 Unicode 标记），给 MSBuild 加 `/p:TrackFileAccess=false`，不要删除缓存。

### 当前已完成（不要重做）

- `mvp_core` 静态库；`MVP::playlist`、`MVP::abr` 独立静态库及安装导出、外部消费示例。
- 已迁出诊断：截图、libass、内嵌字幕列表/自动加载/指定轨道（`src/diagnostics/`）。
- 已迁出播放列表输入组装（`src/app/playlist_inputs.cpp`）。
- 已删除 `CommandQueue`、`TaskQueue`、`FramePool`；渲染器工厂已改为描述表。
- `PlaybackPreferences` 已有 `renderer_override`、`d3d11_driver_hint`（未被调用方赋值，见 T4）。
- 截图释放后访问已修复，截图诊断已校验 P6 头与载荷。

---

## 第一组：缺陷修复（优先执行）

### T1 修复探测报告的负数音视频流索引

- **现象（已复现）**：`--probe-file samples/source/base_h264_aac.mp4 --json` 输出 `"audio": {"stream": -1381258232, ...}`。
- **根因**：`src/main.cpp` 的 `detectProbeStreams()` 中，`av_find_best_stream` 找不到流时返回负的 FFmpeg 错误码（如 `AVERROR_STREAM_NOT_FOUND`），回退循环也找不到该类型流时，错误码原样作为流索引输出。
- **修改**：`av_find_best_stream` 返回值 `< 0` 时先归一为 `-1`，再进入回退循环。
- **不改**：`overall`/`status` 判定和退出码逻辑。
- **验收**：
  - 上述样本输出 `"audio": {"stream": -1, ...}`，`overall` 仍为 `PARTIAL`，退出码仍为 `2`。
  - `juren-30s.mp4` 输出与修改前一致（`video.stream=0`，`audio.stream=1`，`PASS/0`）。
  - 新增 CTest `player_probe_missing_audio`：用 `PASS_REGULAR_EXPRESSION` 匹配 `"stream": -1,`，并设置 `WILL_FAIL` 或改用 `FAIL_REGULAR_EXPRESSION` 匹配大负数，保证退出码 2 不导致误报。

### T2 修复字幕列表诊断重复打开媒体

- **控制点**：`src/diagnostics/subtitle_checks.cpp` 的 `runEmbeddedSubtitleListCheck()` 与 `main.cpp` 的 `runEmbeddedSubtitlePolicyCheck()`。
- **问题**：先用 `Demuxer::open` 打开一次，再由 `listEmbeddedSubtitleTracks(media_file)` 内部再次打开同一文件；`Demuxer` 只用于判断可打开。
- **修改**：只做核实与记录——如果 `listEmbeddedSubtitleTracks` 无法区分“打不开”与“没有字幕”，则保留现状并在回溯中说明原因；不要为此修改 `embedded_subtitle_loader` 的公开接口。
- **验收**：报告字段与退出码不变（无字幕媒体 PASS/0，不存在路径 FAIL/2，含字幕样本 track_count=1）。

---

## 第二组：继续入口拆分（P1b / P1c）

`src/main.cpp` 仍包含 40 余个 `run*Check` 函数、CLI 解析、配置读写和播放循环。

### T3 按领域迁出剩余诊断（每次一个领域，每领域一个任务）

建议顺序（依赖由少到多）：

| 子任务 | 函数 | 目标文件 |
| --- | --- | --- |
| T3a | `runSubtitleSyncCheck`、`runSubtitleStyleCheck`、`runEmbeddedSubtitlePolicyCheck`、`runSubtitleOwnershipCheck`、`runBitmapSubtitleCheck`、`runBitmapSubtitleStressCheck`、`runAttachmentFontCheck`、`runDirectWriteFontCollectionCheck` | `src/diagnostics/subtitle_checks.cpp` |
| T3b | `runStreamingBufferCheck`、`runAdaptiveBitrateCheck` 及其 HLS/DASH 辅助函数 | `src/diagnostics/streaming_checks.cpp` |
| T3c | `runD3D11Diagnostics`、`runD3D11HdrOutputCheck`、`runOpenGLDiagnostics`、`runOpenGLOutputColorCheck`、`runOpenGLOutputColorIccCheck`、`runVulkanDiagnostics` 及 `printD3D11*` | `src/diagnostics/backend_checks.cpp` |
| T3d | `run1080p60Check`、`run4kPlaybackCheck`、`runHighBitrateCheck`、`runLongPlaybackCheck`、`runPerformanceLogCheck` | `src/diagnostics/performance_checks.cpp` |
| T3e | seek/serial/failsession/chapter/ab-repeat/frame-step/delay/interaction 类检查 | `src/diagnostics/playback_checks.cpp` |

规则：
- 先把多处共享的辅助函数（`toLower`、`tryParseInt`、`tryParseDouble`、`ScopedEnvOverride`、`pumpPlayerForDuration`、`avErrorToString`、`jsonEscape` 等）迁到 `src/diagnostics/diagnostic_support.{h,cpp}`（命名空间 `vp::diagnostics`），作为 T3 的第 0 步单独提交验证。
- 函数体原样移动，只改命名空间与 include；`main` 中只保留一行分发调用。
- 新源文件加入 `CMakeLists.txt` 的 `add_executable(${PROJECT_NAME} ...)`，不得加入 `mvp_core`。
- 每个领域迁移后运行该领域全部现有检查，正反各一条，结果与迁移前逐字段一致。
- Linux 专用检查（`runLinux*`、`runCorePlaybackBehaviorCheck`）可一起迁出，但只能验证 Windows 下的 `platform_ok=false` 分支，回溯中标记“Linux 成功路径未验证”。

### T4 CLI 解析与配置应用拆分（P1c）

- **控制点**：`main.cpp` 中 `PlaybackCliArgs`、`parsePlaybackCliArgs`、`AppSettings`、`loadAppSettings`、`saveAppSettings`、`loadHotkeySettings`、`syncHotkeySettings`、字幕语言/forced/SDH 解析函数、`parseRendererTypeConfigValue`。
- **目标**：迁到 `src/app/cli_args.{h,cpp}` 与 `src/app/app_settings.{h,cpp}`；解析算法不变。
- **同时完成 P3 第一步接线**：`main` 中目前通过 `ScopedEnvOverride` 设置 `MVP_RENDERER_BACKEND` 的普通播放路径（非诊断）改为写入 `PlaybackPreferences::renderer_override`。需要在 `VideoPlayer`/`PlayerCore` 增加对应 setter，并在 `PlayerCore::open()` 构建 `PlaybackPreferences` 时传入。诊断函数中的 `ScopedEnvOverride` 保持不动。
- **验收**：
  - `--settings-persistence-check`（使用临时配置路径）PASS。
  - 非法参数（如 `--subtitle-track abc`、重复 `--subtitle`）的错误信息和退出码与修改前一致（先记录修改前输出再对比）。
  - 新增单元测试 `tests/cli_args_tests.cpp` 覆盖：重复参数、缺参数、非法数字、语言列表 `none`/去重/大小写、forced/SDH 四个取值；注册为 CTest `app_cli_args`。为此可把 `cli_args.cpp` 编成小静态库 `mvp_app`，测试与 exe 同时链接，避免重复编译。

### T5 播放循环拆分（P1c 收尾）

- **控制点**：`main()` 中从创建 `VideoPlayer` 到退出前 `saveAppSettings` 的播放列表循环。
- **目标**：迁到 `src/app/playback_session_loop.{h,cpp}`，对外函数形如 `int runPlaybackApplication(const PlaybackCliArgs&, AppSettings&, config::SettingsManager&)`；`main()` 只负责：版本/诊断分发 → 解析参数 → 加载配置 → 调用循环 → 返回退出码。
- **验收**：`main.cpp` 只剩入口、`printUsage` 与诊断分发；手动启动播放 `juren-30s.mp4` 能正常播放、快捷键 Space/Q 生效（这一项需人工确认，在回溯标记）；`--playlist-flow-check`、`--ui-interaction-check` PASS。

---

## 第三组：结构优化

### T6 PlayerCore 计数器与诊断收拢（P4 的实际可行版本）

- **问题**：`include/core/player_core.h` 中约 50 个 `std::atomic<uint64_t>` 计数器散列为成员，`getDiagnosticsSnapshot()` 逐个复制；新增计数器需改 3 处。
- **修改**：在 `player_core.h` 内新增私有结构 `RuntimeCounters`（成员仍为 `std::atomic`），并提供 `void fillSnapshot(DiagnosticsSnapshot&) const` 和 `void reset()`；`resetDiagnostics()` 与 `getDiagnosticsSnapshot()` 改为调用它。
- **不改**：`DiagnosticsSnapshot` 公开字段名与类型、日志行 `[diag:...]` 的字段与顺序。
- **验收**：`--performance-log-check`、`--close-reopen-serial-check`、`--forced-failsession-check` 报告逐字段与修改前一致（修改前先保存输出，修改后 diff，允许时间/计数类数值不同，键集合必须一致）。

### T7 渲染器后端诊断字段下沉（P4 第二步）

- **问题**：`render::RendererDiagnostics` 与 `core::DiagnosticsSnapshot` 中各有约 60 个 `opengl_*`/`d3d11_*` 字段，`PlayerCore` 一一复制。
- **修改**：把 `RendererDiagnostics` 拆成 `DisplayCopyStats`、`OpenGLRendererDiagnostics`、`D3D11RendererDiagnostics` 三个子结构并作为成员；`DiagnosticsSnapshot` 直接持有 `render::RendererDiagnostics renderer`，旧的扁平字段删除，所有读取方（`main.cpp`、`src/diagnostics/*`、`PlayerCore` 日志）改为 `snapshot.renderer.d3d11.xxx`。
- **约束**：所有 CLI 报告的输出键名必须保持不变（只改 C++ 访问路径，不改打印的字符串）。
- **验收**：`--d3d11-hdr-output-check`、`--opengl-output-color-check`（使用 `samples/lut/` 中的 LUT）、`--performance-log-check` 报告键集合与修改前一致；`tools/run_windows_ci_gate.ps1` 中依赖的字段仍存在（`grep` 核对）。

### T8 解码器工厂描述表（P5 第二步）

- **控制点**：`src/decoder/decoder_factory.cpp`、`src/platform/platform_capabilities.cpp`。
- **修改**：与渲染器工厂相同方式，把后端名称、是否硬件、编译开关集中到一张描述表；`selectBackendOrder` 的输出顺序与原实现完全一致。
- **验收**：新增 CTest `decoder_backend_order` 单元测试，覆盖 `prefer_hardware=true/false`、Windows/Linux 能力组合下的候选顺序（构造 `PlatformCapabilities` 输入，不依赖真实硬件）；`--windows-backend-check` PASS。

### T9 PlayerCore 拆出视频解码会话（P6 第一步）

- **控制点**：`PlayerCore` 中 `initDecoders`、`releaseDecoders`、`tryConfigureHardwareDecode`、`configureHardwareFramesContext`、`configureD3D11HardwareFramesContext`、`selectVideoPixelFormat`、`prepareVideoOutputFrame`、`ensureVideoScaler`、`convertVideoFrameToYuv420`、`releaseVideoScaler` 及对应成员 `video_codec_ctx_`、`video_hw_device_ctx_`、`video_sws_ctx_` 等。
- **目标**：新建 `core/video_decoder_session.{h,cpp}`，类 `VideoDecoderSession` 用 RAII 拥有上述 FFmpeg 资源（`std::unique_ptr` + 自定义 deleter）；`PlayerCore` 持有 `std::unique_ptr<VideoDecoderSession>` 并只做编排。
- **必须保持**：timeline serial 过滤、EAGAIN/drain/flush 行为、`video_codec_mutex_` 的加锁范围（先原样迁入会话类，不缩小锁范围）、硬件帧 copy-back 与滤镜强制软件帧的判断、所有计数器更新。
- **前置**：读取 `C:/Users/PVT01/Desktop/ai-agents/ai守则/CppQt_KnowledgeBase/90-AI上下文包/AI编码指令.md` 与 `10-所有权与生命周期/借用悬挂的三道防线.md`，完成后按 `50-反模式清单/50-反模式速查表.md` 逐条自检并写入回溯。
- **验收**：`run_all_checks.ps1`（17 格式样本）、`--seek-burst-serial-check`、`--paused-seek-serial-check`、`--frame-step-check`、`--screenshot-check`、`--forced-failsession-check`、`--close-reopen-serial-check` 全部 PASS；用 `MVP_RENDERER_BACKEND=software` 再跑一次 `--screenshot-check` 和 `--seek-burst-serial-check`。
- 音频解码会话（`AudioDecoderSession`）作为 T9b，按相同方式在 T9 验收后单独执行。

---

## 第四组：工程与质量

### T10 收敛 CMake 告警与目录级设置

- 在 `project()` 后加 `cmake_policy(SET CMP0144 NEW)`（或用 `if(POLICY CMP0144)` 保护），消除 `QUILL_ROOT` 告警，并确认 Quill 仍被找到（配置日志出现 `Quill: enabled`）。
- 把根 `CMakeLists.txt` 中的 `include_directories(...)`、`link_directories(...)`、`set(CMAKE_CXX_FLAGS ... /W4)` 改为对 `mvp_core` 的 `target_*` 设置；确认 `MVP::playlist`、`MVP::abr` 不会继承 FFmpeg/SDL 头路径（用 `.\build.bat Debug playlist` 在未安装依赖的条件下验证）。
- 不在本任务修复 C4702 / C4244 源码告警，只记录数量。

### T11 修复 C4244 与 C4702 告警

- `src/render/d3d11_video_renderer.cpp` 约 1226–1227 行 `unsigned int` → `UINT16` 赋值：显式 `static_cast<UINT16>` 并在赋值前 `std::min` 钳位到 `0xFFFF`，保持 HDR 元数据语义。
- `src/main.cpp` 中 Debug 构建出现的 C4702（不可达代码）：定位是否为 `#if` 平台分支中 `return` 后的代码；只调整预处理分支结构，不改诊断输出。若迁移 T3 后告警随文件移动，在新文件中处理。
- 验收：Debug/Release 构建无新增告警，这两类告警数量下降到 0；`--d3d11-hdr-output-check` PASS。

### T12 测试与 CI 收口

- 把 `tests/` 下新增单元测试统一注册，`ctest -R` 能一次选中全部单元测试；新增 `tools/run_ctest.ps1` 封装显式测试名列表，避免工具全量调用异常。
- 在 `examples/playlist_consumer/build.bat` 中补 `ctest` 调用（`-C <配置>`），确保 Debug/Release 的 CTest 都能执行（此前发现工具默认只跑 Debug）。
- `.vscode/settings.json` 中保留 `cmake.buildToolArgs=/p:TrackFileAccess=false`，并在回溯说明原因（FTK1013）。

---

## 第五组：高风险阶段（必须先交设计，经用户确认后编码）

以下任务只允许产出设计文档和最小原型，不得直接修改 `PlayerCore` 公共 API。设计依据 `docs/plans/HIGH_RISK_PROTOCOL_FREEZE_2026-11-10.md`。

### T13 P7 异步控制

- 用户已确认允许异步控制 API。设计需给出：命令类型、`CommandId`/`SessionId`、有界邮箱容量与满时拒绝、完成回执结构、取消语义、close 优先级、回调线程与重入策略、`pumpEvents()` 线程亲和性。
- 原型：独立 `core/control_mailbox.{h,cpp}` + 单元测试（队列满、关闭后拒绝、旧会话命令拒绝、关闭唤醒等待者），不接入 `PlayerCore`。
- 前置阅读：`LLFC-Concurrency/06`、`09`、`26`、`28` 号笔记，写明采用与未采用的内容。

### T14 P8 硬解互通类型化

- 替换 `IVideoRenderer::nativeDeviceHandle()` 返回 `void*` 的约定（调用点仅 `player_core.cpp` 约 5749 行）。设计 `NativeDeviceView`（D3D11 设备借用视图）的拥有者、有效期和线程；第一版只覆盖 D3D11VA + D3D11。
- 验收依据：`--windows-backend-check`、`--performance-log-check` 中 `video(path_native=...)` 计数不下降。

### T15 DLL SDK

- 方向已确认：自有窗口、宿主显式泵事件、窄 C ABI、opaque handle。
- 先交付头文件草案 `include/mvp_sdk/mvp_player.h`（仅声明）与独立 C 消费工程设计；DLL 实现依赖 T13 完成后再做。

---

## 附：每个任务的交付清单

- 修改文件列表；
- 修改前后行为对比（字段/退出码）；
- 构建结果（Debug/Release）；
- 执行的验证命令与实际输出摘要；
- 未验证项与原因（Linux、Vulkan、软件解码截图等）；
- `docs/ai-trace/2026-11-10-full-migration.md` 已更新。
