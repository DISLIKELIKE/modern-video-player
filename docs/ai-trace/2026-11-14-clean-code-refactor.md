# 代码精简与职责拆分（第一批）

## 需求转译
- 目标：按《代码简洁之道》与 AGENTS.md 第16节架构规则精简代码，降低单文件规模，提升复用与扩展；严格行为不变。
- 输入：当前工作区源码；用户确认的范围与约束（2026-11-14 问答）。
- 输出：机械空行清理；main.cpp 诊断/CLI/播放循环按职责拆分（细则 T7–T14）；PlayerCore 计数器收拢与门面去重（T17/T18）。
- 处理流程：保存基线 -> 空行清理 -> 逐任务拆分 -> 每步构建与基线对比 -> 回溯。
- 验收标准：CLI参数、报告键名与顺序、退出码、日志内容不变；Debug/Release构建通过；CTest与回归对比一致。
- 不在范围内：OpenGL/D3D11/Vulkan渲染器拆分、PlayerCore按职责拆多文件、P7/P8/SDK、行为修复。
- 待确认项：无（用户已确认：允许空行清理；按职责拆分，单个.cpp参考上限约1500行，超出说明理由；本轮第一批；行为不变）。

## 架构依据
- 已读：Architecture-Design/90-AI检索入口.md、10-架构设计与模式使用规则.md、20-按变化场景选择模式.md、30-反模式与审查清单.md。
- 采用：按职责与变化原因组织模块；组件组合+集中装配；不为每个类建接口；不以文件数/模式数为指标。
- 知识库明确反对“统一文件数阈值”；行数上限按用户要求作为参考上限，超出需说明理由，而非硬性指标。

## 修改前流程
- 当前行为：main.cpp 约13.9千行、player_core.cpp 约8.7千行（编辑器通道），诊断、CLI、配置、播放循环同处入口文件。
- 问题：大量文件每行代码后跟一个机械空行（编辑器读取可见），行数翻倍；诊断与应用逻辑混杂；PlayerCore 约41个计数器三处重复维护；VideoPlayer 门面缓存与核心状态分叉。
- 证据：编辑器 read_file 读取 src/core/player_core.cpp、src/main.cpp；Explore 子代理依赖地图（2026-11-11）；原始字节通道仅用于判定这些文件为 %TSD-Header- 封装形态（第12节），不据此判断内容。

## 修改内容
- 回归工具：新增 tools/run_refactor_regression.ps1（49项命令，含正反分支与CLI错误）、
  tools/compare_refactor_regression.ps1（对比命令、退出码、报告键/JSON键序列）。基线 logs/refactor-baseline.txt。
- S1 scheduler：include/core/scheduler.h、src/core/scheduler.cpp 用编辑器整文件重写，去除机械空行；
  WorkerRestartBudget 增加 reset() 消除三组12行重复；音视频解码循环合并为模板 runDecoderLoop（原两段逐行相同、仅成员不同）；
  抽出 notifyIdle()、elapsedMsSince()、isActiveRunState() 消除重复。日志文本与控制流不变。
  原文件以封装形态备份于 logs/preclean-scheduler.*.bak（未解密）。
- T7 diagnostic_support/probe_report：toLower、extensionFromPath、joinTopN、avErrorToString、策略/时钟名、
  startsWith/contains/equalsIgnoreCase、tryParseInt/Double、jsonEscape、计数汇总、pumpPlayerForDuration、
  ScopedAvLogLevel、ScopedEnvOverride 迁入 src/diagnostics/diagnostic_support.cpp；
  ProbeReport 及探测/打印迁入 src/diagnostics/probe_report.cpp。collectFormatBitrateBitsPerSecond 两分支等价合并。
- T8 字幕：字幕策略文本转换迁入 src/app/subtitle_policy_text.cpp（forced/SDH 解析合并为模板 parseFourWayPolicy）；
  sync/style/bitmap/stress 迁入 src/diagnostics/subtitle_timeline_checks.cpp（两个位图检查共用
  validateBitmapTimeline；合成位图用 makeSolidBitmap/makeSyntheticBitmapItem 去重）；
  policy/live-packet/ownership/attachment/directwrite 迁入 src/diagnostics/subtitle_checks.cpp。
- T10 后端诊断（2026-12-01 收口）：D3D11/HDR/Vulkan/OpenGL 诊断与 printD3D11RuntimeHdrState 由
  src/diagnostics/backend_checks.cpp 提供；OpenGL 输出色彩 LUT/ICC 检查由 src/diagnostics/output_color_checks.cpp 提供，
  公共声明在 include/diagnostics/backend_checks.h。两个新源加入 CMakeLists.txt 的可执行目标源列表。
  删除 main.cpp 中的重复实现：formatHexUint32、printD3D11FormatSupport、printD3D11HdrOutputSnapshot、
  printD3D11RuntimeHdrState（含前置声明及非 D3D11 空实现）、rendererCandidateChainToString（仅 Vulkan 诊断调用）、
  6 个 run* 函数，以及 main.cpp 中已无用的 D3D11/OpenGL 渲染器头文件与 MVP_VULKAN_DEPENDENCY_SOURCE 兜底宏。
  性能诊断继续调用 printD3D11RuntimeHdrState（经 backend_checks.h），保留非 D3D11 空实现。
  新实现与原实现的非逐字差异：三处局部 pump_for lambda 改用已有 pumpPlayerForDuration（循环条件、10ms 间隔一致）；
  两个 OpenGL 色彩检查共享 sampleOpenGLPlayback 与 printOutputColorFields；Vulkan 回退目标遍历改为 std::next 写法（等价）；
  布尔输出统一为 boolText。ScopedEnvOverride 的作用域与创建顺序均覆盖 VideoPlayer 的整个生命周期，与原实现一致。
  main.cpp 由约 8.4 千行（编辑器通道）减少约 590 行。
- T11 性能/子进程诊断（2026-12-01）：
  - src/diagnostics/backend_session.cpp + include/diagnostics/backend_session.h：BackendSessionResult、
    runBackendSessionSubprocess、runWindowsBackendSessionCheckAndExit、runWindowsBackendPlaybackCheck；
    trimWhitespace/stripWrappingQuotes/parseBoolText/quoteCommandArg/parseBackendSessionOutput 为文件内部函数。
    子进程启动、120s 超时、退出码 124、临时日志删除逻辑未改；非 Windows 分支的 command 字符串改为只在 #else 内构造。
    hard/soft 会话字段打印合并为 printSessionFields（顺序不变）；子进程 600ms 循环改用 pumpPlayerForDuration。
  - src/diagnostics/performance_checks.cpp + include/diagnostics/performance_checks.h：runPerformanceLogCheck、run1080p60Check、
    run4kPlaybackCheck、runHighBitrateCheck、runLongPlaybackCheck。四个播放窗口检查共用 samplePlaybackWindow、
    printPlaybackWindowFields（open_ok → demux_queue_drop_packets 的公共输出段）、printInvalidSample、probeDurationCovers；
    各自的阈值（1080p60:1.0/0.8、4K:0.8/0.75、高码率:1.0/0.8、长播放:2.0/0.85）与判定条件保持不变。
  - main.cpp 删除上述实现，减少约 1.5 千行（编辑器通道，含机械空行）；CMake 加入两个新源。
  - 计划中“先迁 probe_report”一步已在 T7 完成，本次未重做。
- T12a Linux 与软解诊断（2026-12-01）：
  - src/diagnostics/linux_checks.cpp + include/diagnostics/linux_checks.h：5 个 Linux 检查与 collectSdlAudioDrivers（文件内部）。
    保留各函数开头的 `#if !defined(__linux__) ... return false; #endif` 结构；非 Linux 报告、输入校验、播放采样、
    运行时转换判定合并为 printNonLinuxReport/rejectInvalidInput/sampleBackendPlayback/runtimeTransitionsClean。
    linux-software-audio-check 需在 close 前读取 SDL_GetCurrentAudioDriver，保留独立播放流程；音频后端 smoke 逻辑未改。
  - src/diagnostics/software_decode_checks.cpp + include/diagnostics/software_decode_checks.h：两个 [[noreturn]] 软解检查。
    两份 flush_and_exit lambda 合并为文件内 flushAndExit；envFlagEnabled 改为文件内函数；采样循环改用 pumpPlayerForDuration。
    send-probe 的线程结构未改：超时时 send_thread.detach()，该线程仍引用 codec_ctx/packet 及栈上原子量，
    依赖紧随其后的 TerminateProcess/_Exit 结束进程以避免悬挂访问（已加一行注释说明）。
    并发查阅：LLFC-Concurrency/90-AI检索入口.md、01-线程基础.md「分离与生命周期」「参数与寿命的失败交错」：
    detach 后线程访问已结束寿命的局部数据存在风险。本次仅迁移且进程立即终止，未改动；结构性整改不在本批范围，列入遗留风险。
  - main.cpp 删除上述实现；CMake 加入两个新源。
- T12b 播放行为诊断（2026-12-01，分三批）：
  - playback_checks：chapter-nav、ab-repeat、frame-step、delay-adjust、numeric-seek、playlist-flow（含 joinIndexList）。
  - serial_checks：seek-burst/paused-seek/close-reopen 串行检查、serial-failsession 组合检查、forced-failsession。
  - interaction_checks：interaction-freeze、core-playback-behavior、ui-interaction；SDL 事件注入 lambda（两处重复）合并为文件内函数，
    路径归一化与“无新增失败会话/非法转换”判定抽为 normalizeComparablePath/runtimeStable。
  - plugin_check：plugin-check。
  - 拆分理由：按变化原因（播放命令、时间线序列号、输入注入、插件）分文件，单文件均远低于 1500 行参考上限。
  - 共同做法：局部 pump_for lambda 改用 pumpPlayerForDuration；文件存在性校验合并；输出键名、顺序、判定条件与阈值不变。
  - main.cpp 仅剩 runSettingsPersistenceCheck（依赖 AppSettings，按计划在 T13 迁入 settings_checks）与
    runRendererFallbackCheck（计划未列入 T10–T12，留待 T13 一并评估）两个诊断。
- T13 CLI 与应用配置（2026-12-01）：
  - 新增静态库 mvp_app（app_settings、cli_args、playlist_inputs、subtitle_policy_text），链接 mvp_core；
    可执行文件改为链接 mvp_app。mvp_app 不依赖 diagnostics：小写转换与整数解析放在私有头 src/app/ascii_text.h
    （语义与 diagnostics::toLower/tryParseInt 一致），避免应用层反向依赖诊断层。
  - include/app/cli_args.h + src/app/cli_args.cpp：PlaybackCliArgs、parsePlaybackCliArgs。各选项“重复→缺值→非法值”
    的判定顺序与错误文本不变；重复/缺值文本由 reject_duplicate/take_value 统一生成，两组 HDR 模式与两组文件路径选项合并处理。
  - include/app/app_settings.h + src/app/app_settings.cpp：AppSettings、rendererTypeName/ConfigName、parseRendererTypeConfigValue、
    loadAppSettings、saveAppSettings（12 参数签名按计划不改）、detectAutoSubtitlePath；热键加载/同步为文件内部函数。
    字幕策略文本函数在 T8 已位于 app/subtitle_policy_text，未再迁移。
  - diagnostics/settings_checks：runSettingsPersistenceCheck（按计划选 settings_checks.cpp）。
  - runRendererFallbackCheck 迁入 diagnostics/backend_checks（职责为渲染后端选择）；原仅调用一次的 run_session lambda 展开，
    500ms 循环改用 pumpPlayerForDuration。
  - 新增 tests/cli_args_tests.cpp（CTest app_cli_args，链接 mvp_app）：计划表 9 例 + HDR 非法模式、--opengl-auto-icc 重复、
    --opengl-3dlut 缺值共 12 例；计划表中所有期望错误文本与源码一致，无差异需记录。
  - main.cpp 已无任何诊断实现，剩 idle 窗口/交互输入、能力矩阵打印、usage、main 分发与播放循环（T14 范围）。
  - 过程问题（T13）：首次编辑 CMakeLists.txt（UTF-8 BOM）时替换落在错误偏移、文件内容被串位，配置阶段报
    “Flow control statements are not properly nested”。已按原内容修复，并用 git diff 确认仅含预期改动；main.cpp 同时复核未受影响。
- T14 播放主循环拆分（2026-12-01）：
  - include/app/playback_application.h + src/app/playback_application.cpp（加入 mvp_app）：接口按计划固定为
    `int runPlaybackApplication(int argc, char* argv[], const PlaybackCliArgs& cli_args)`；argc/argv 当前未使用（[[maybe_unused]]）。
    迁入 tryResolveInteractiveMediaInput、createIdleRendererWindow、waitForIdlePlaylistSelection、g_player、signalHandler、
    signal(SIGINT/SIGTERM) 注册，以及原 main() 自 Logger::init 至返回的全部流程；执行顺序、日志文本、退出码分支逐字保留。
  - main() 现仅含：版本分发、诊断分发链、parsePlaybackCliArgs 与错误处理、`return vp::app::runPlaybackApplication(...)`。
    main.cpp 磁盘大小约 61KB → 45KB。
  - 依赖方向：播放流程需要 ScopedEnvOverride（CLI 色彩覆盖通过进程环境变量传给渲染器）。为保持 mvp_app 不依赖
    diagnostics，将其唯一实现移至 include/platform/scoped_env_override.h + src/platform/scoped_env_override.cpp（加入 mvp_core），
    diagnostics/diagnostic_support.h 以 `using platform::ScopedEnvOverride;` 保持原名可用，删除 diagnostic_support.cpp 中的重复实现。
    实现逻辑逐行未改（仅命名空间变化）。未做 T16 的环境变量读取统一。
  - 复核：src/app 与 include/app 中无 diagnostics 包含（仅注释提及）。

## 当前最终逻辑
（逐步更新）

## 日志设计
- 纯结构重构，不新增或修改运行日志；迁移代码中的日志语句逐字保留。

## 边界控制
- 已覆盖：CLI参数/报告键/退出码不变；Linux专用检查在Windows仅验证不支持分支。
- 不适用：ROI/PLC/MES等工业视觉条目。
- 未覆盖：Linux/macOS构建；Vulkan后端（本机缺SDK）。

## 验证记录
（逐步追加）
- T10（2026-12-01）：
  - 执行方式：CMake Tools 构建（VS2022 x64 Debug），日志确认编译 backend_checks.cpp、output_color_checks.cpp 并链接
    build-vs2022-x64/Debug/modern-video-player.exe（11:55:31）；0 错误。C4702 告警位于 main.cpp 约 4977–5553 行既有代码，非本次改动。
  - 回归：tools/run_refactor_regression.ps1 -> logs/refactor-after-T10.txt，49 条命令退出码与基线一致；
    compare_refactor_regression.ps1 对 refactor-baseline.txt 输出 SIGNATURE IDENTICAL。
  - 值级对比：与 logs/refactor-after-T9.txt 逐行比较 d3d11-diagnostics、d3d11-hdr-output-check、opengl-diagnostics、
    vulkan-diagnostics、opengl-output-color-check、opengl-output-color-icc-check、performance-log-check.renderer_d3d11 共 255 行，
    仅 present_time_ms/present_avg_ms/present_time_us_max 计时值不同（运行时可变），其余键、值、顺序完全一致。
  - 未覆盖：Release 构建；非 D3D11/OpenGL 编译配置（空实现分支）；Vulkan 可用路径（本机 vulkan-diagnostics 预期 EXIT=2）；
    d3d11-hdr-output-check 的非法路径/sample_ms<500 分支；HDR 显示器激活分支。
  - 结论：T10 在本机 Debug 范围通过；上述未覆盖项未验证。
- T11（2026-12-01）：
  - 构建：CMake Tools Debug，编译 backend_session.cpp、performance_checks.cpp，0 错误；C4702 仍为 141 条（与 T10 相同）。
  - 回归：logs/refactor-after-T11.txt，49 条退出码一致，SIGNATURE IDENTICAL。performance-log-check、windows-backend-check
    共 183 行与 after-T10 键序一致，值差异仅为帧数/队列/等待/计时/CPU 等运行时计数。
  - 补充对照（回归脚本未含）：迁移前 build-vs2022-x64/Release（2026-11-14 构建）与新 Debug 分别运行
    --1080p60-check 3000/100、--high-bitrate-check 3000、--long-playback-check 5000/10、--4k-playback-check（samples/mkv/demo__hevc_ac3_*）2000、
    --windows-backend-session-check 非法模式：退出码、行数、键序全部一致，排除位置/帧数/计时/退出码等运行时字段后值一致。
    （注：对照为 Release vs Debug，性能类 PASS/FAIL 可能受配置影响，本次两者结果一致。）
  - 未覆盖：子进程超时/CreateProcess 失败分支；非 Windows 的 std::system 分支。
  - 结论：T11 在本机 Debug 范围通过。
- T10+T11 Release（2026-12-01 21:29）：
  - 构建：cmake --build build-vs2022-x64 --config Release -- /p:TrackFileAccess=false，退出码 0，0 错误、0 条 C4702；
    日志 logs/build-release-T11.txt；main/backend_checks/output_color_checks/performance_checks.obj 于 21:29:31 重新编译。
  - 回归：run_refactor_regression.ps1 -Configuration Release -> logs/refactor-after-T11-release-rebuild.txt，49 条退出码一致，SIGNATURE IDENTICAL。
  - 同配置对照：tmp/pre-T10-release（2026-11-14 Release）与新 Release 运行 11 个用例（1080p60 正常/过短、高码率、长播放正常/过短、4K、
    会话非法模式、windows-backend-check 缺文件、d3d11-hdr-output-check 缺文件/过短、performance-log-check 过短）：
    退出码、行数、键序全部一致，排除运行时计数/计时字段后值一致。
  - 发现（待验证）：src/main.cpp、CMakeLists.txt、backend_checks.* 修改时间为 21:28:17，晚于本会话 T11 编辑；logs/ 下存在
    refactor-after-T12a/T12b 日志与 linux_checks.obj、software_decode_checks.obj，但工作区无对应源文件、CMake 未列入、本回溯无记录。
    内容核对：main.cpp 仍为 T11 后状态（含 Linux/软解/播放行为诊断，不含已迁出函数），CMake 源列表与 T11 一致。
    用户确认：为用户撤回的一次 T12 尝试，无需处理；本回溯的 T12a 为重新实施。
- T12a（2026-12-01）：
  - 构建：Debug/Release 退出码 0、0 错误（logs/build-Debug-T12a.txt、build-Release-T12a.txt）。
    Debug C4702 由 141 变为 79，全部位于 linux_checks.cpp（即原 main.cpp 中 `#if !defined(__linux__)` 提前返回后的既有代码），
    main.cpp 已无 C4702。按计划在 T24 处理，本次未改。
  - 回归：Debug 与 Release 各 49 条，均 SIGNATURE IDENTICAL（logs/refactor-after-T12a-Debug.txt、-Release.txt）。
  - 同配置对照（tmp/pre-T10-release vs 新 Release）：5 个 Linux 检查（Windows 非 Linux 分支）、
    software-video-decode-check 正常/过短/缺文件、software-video-send-probe 正常/过短/缺文件，共 11 例：
    退出码、行数、键序一致，排除运行时字段后值一致。
  - 未覆盖：Linux 实际运行路径；send-probe 超时分支。
- T12b（2026-12-01）：
  - 构建：三批各自 Debug/Release 退出码 0、0 错误；Debug C4702 保持 79（全在 linux_checks.cpp），Release 0。
  - 回归：三批各自 Debug/Release 49 条 SIGNATURE IDENTICAL（logs/refactor-after-T12b1|b2|b3-*.txt）。
  - 同配置对照（tmp/pre-T10-release vs 新 Release）：
    批次 1：5 个检查正常+缺文件 10 例，退出码/行数/键序一致。chapter-nav 首次对照 moved_forward 不同，
      新旧各连跑 21 次：after_next 在 0.917333/0.938667 间波动且旧版同样出现 0.917333，判定为既有计时不确定性，
      两者退出码始终为 2（样本无章节）。
    批次 2：serial-failsession 组合检查（101 行）与 5 个参数边界/缺文件分支一致。
    批次 3：interaction/core/ui/playlist-flow 9 例一致（含 playlist-flow 条目不足的 stderr 分支）。
      plugin-check 默认目录依赖 exe 所在目录（旧 exe 副本目录无 plugins/），改为两者传入同一插件目录与同一 DLL 后：
      退出码一致，报告 16 行完全一致，插件日志去时间戳/PID 后内容一致（仅 stderr 交错顺序不同）。
  - 未覆盖：Linux 平台下 core-playback-behavior/ui-interaction 的 PASS 路径；含章节样本的 chapter-nav PASS 路径。
- T13（2026-12-01）：
  - 构建：Debug/Release 退出码 0、0 错误（logs/build-Debug|Release-T13.txt）；Debug C4702 79（linux_checks.cpp），Release 0。
  - CTest（CMake Tools 专用工具，先 ListTests 后显式列名）：app_cli_args、player_version、player_probe_baseline、
    player_playlist_flow、player_probe_missing_audio、abr_boundaries 共 6 项全部通过。Release 版 mvp_cli_args_tests.exe 直接运行退出 0（12 例）。
  - 回归：Debug/Release 各 49 条 SIGNATURE IDENTICAL（logs/refactor-after-T13-*.txt）。
  - CLI 错误路径对照：旧 Release 与新 Release 分别捕获 stdout/stderr、将可执行路径归一为 <EXE> 后逐行比较
    27 个分支（每个选项的重复/缺值/非法值及未知选项）：退出码均为 1，stdout 与 stderr 全部一致，MISMATCH=0。
    首次合并流比较出现的差异均来自 usage 文本含 exe 路径及 stdout/stderr 交错顺序，非行为差异。
  - settings-persistence-check（指定路径 %TEMP%\mvp_t13.ini 与默认路径）、renderer-fallback-check（正常与缺文件）
    新旧输出逐行一致、退出码一致。
  - 未覆盖：真实播放模式下设置文件写回（T14 人工项）；热键冲突/非法 token 加载分支。
- T14（2026-12-01）：
  - 构建：Debug/Release 退出码 0、0 错误（logs/build-Debug|Release-T14.txt）；Debug C4702 79（linux_checks.cpp），Release 0。
  - CTest（专用工具，显式 6 项）全部通过；回归 Debug/Release 各 49 条 SIGNATURE IDENTICAL（logs/refactor-after-T14-*.txt），
    其中含 --subtitle-track abc / --subtitle / --unknown-flag 三条播放模式参数错误（退出码 1）。
  - 播放模式对照（旧 Release vs 新 Release，各自在 %TEMP% 独立工作目录运行，不触碰仓库 config/）：
    不存在文件 → 两者退出码 1、均未写出设置文件（与旧版一致；注：此分支 saveAppSettings 仍被调用，写入失败待验证原因）。
    juren-30s.mp4 正常播放 → 两者在 90 秒后仍未自行退出（片长 30 秒，终止时两者均停在 audio-idle、
    audio play_pts=24.7467、ended=None），即旧版同样存在“播放末尾不结束”现象，不是本次引入。
    终止前 stdout 均 138 行，去时间戳/PID/计时后 36 种日志内容仅日志文件路径（工作目录不同）不同。
    按“不顺带修复新发现问题”约束未处理，列入遗留问题。测试后已终止进程并删除临时目录。
  - 待用户人工验证：无参数启动进入 idle 窗口；拖入 juren-30s.mp4 可播放；Q 退出；退出后 config/player_settings.ini 音量更新；
    Ctrl+C（SIGINT）退出码 0。

## 修改历史
| 日期 | 修改内容 | 原因 | 验证结果 |
| --- | --- | --- | --- |
| 2026-12-08 | T41 版本号升级为 1.1.0（去掉 rc 后缀）；新增 1.1.0 发布说明并接入打包 | 发布新版本 | 构建 0 警告；CTest 18/18；回归 IDENTICAL；17 样本 PASS；发布包独立运行验证通过 |
| 2026-12-08 | T37~T40 统一验证 | 提交前验证 | CTest 两配置 18/18；回归 IDENTICAL；17 样本 PASS；OpenGL 套件 25/25；三后端字幕与播放 PASS；4K/高码率 late_drops FAIL 经对照为既有现象 |
| 2026-12-08 | T40 OpenGL/D3D11 渲染器按职责拆为私有头与多个 .cpp（gl_detail / d3d11_detail） | 用户要求文件不超过 2000 行 | 构建 0 警告；非播放 CTest 11/11；最大文件 1953 行 |
| 2026-12-08 | T40b 两个渲染器的字幕绘制合并为 d2d_subtitle_painter 并拆成小函数；补 d2d_subtitle_geometry.h 缺失的 <array> | 两函数各约 910 行、嵌套约 20 层且逻辑重复 | 构建 0 警告；非播放 CTest 11/11；字幕画面待人工确认 |
| 2026-12-08 | T39 OpenGL/D3D11 渲染器共用代码抽到 renderer_common.h / d2d_subtitle_geometry.h / dxgi_helpers.h；10 个实现不同的同名函数统一为一份 | 两个渲染器约 1100 行重复 | 构建 0 警告；非播放 CTest 11/11；弹窗测试待统一执行 |
| 2026-12-08 | T38 player_core.cpp 去除代码行间单个空行；按职责拆为 6 个 .cpp 与内部头 player_core_internal.h | 用户要求便于阅读（约 2000 行） | 构建 0 警告；非播放 CTest 11/11；主文件 1073 行；弹窗测试待统一执行 |
| 2026-12-08 | T37 视频/音频解码分别拆为 VideoDecoderSession / AudioDecoderSession；RuntimeCounters、解码共享类型移到内部头 | 计划 T22 后续（方案 A；音频部分并入 T37） | 构建 0 警告；非播放 CTest 11/11；弹窗测试待统一执行 |
| 2026-12-07 | T29~T36 统一验证 | 提交前验证 | 全量 CTest 两配置 18/18；回归两配置 SIGNATURE IDENTICAL；17 样本 PASS |
| 2026-12-07 | T36 公开头文件隔离 FFmpeg：拆出 player_types/renderer_types/timeline_serial/scheduler_policies，video_player.h 前置声明 PlayerCore，新增 mvp_public_header_check | 第 9 项（方案 A） | 构建 0 警告；变异检查有效；非播放 CTest 11/11 |
| 2026-12-07 | T35 Logger：shared_mutex 隔离写日志与 shutdown，标志改原子；新增 CTest core_logger_shutdown | 第 4 项（方案 A） | 旧 Logger 基线 20/20；修改后两配置各 50/50 |
| 2026-12-07 | T34 插件纯 C ABI（版本 2）、库租约延迟卸载、同名拒绝；示例插件改 C；新增 CTest plugin_lifecycle | 第 3 项（方案 B） | 构建 0 警告；非播放 CTest 10/10；--plugin-check 与基线一致 |
| 2026-12-07 | T33 codec 锁改 std::mutex，解码失败移到锁外处理 | 第 2 项（方案 B） | 构建 0 警告；非播放 CTest 9/9 |
| 2026-12-07 | T32 删除 FrameQueue::flushed_；ThreadSafeQueue stop/setEof 持锁修丢失唤醒；新增 CTest core_frame_queue | 第 1 项（方案 A+a） | 基线 20 次、修改后 50 次全通过 |
| 2026-12-07 | T31 display/audio_player 日志化；saveAppSettings 改收 AppSettings；解析器 catch 收窄；新增 CTest core_parser_fallbacks；解密 settings_checks.cpp | 第 5、10、7 项 | 构建 0 警告；解析回退基线与修改后均 6/6 |
| 2026-12-07 | T30 删除 VideoFilterChain/AudioFilterChain 及文档引用 | 第 8 项 | 构建 0 警告；无残留引用 |
| 2026-12-07 | T29 SettingsManager 支持 [section]，保存分节，仓库 INI 转分节；新增 CTest config_settings_manager | 第 6 项 | 构建 0 警告；persistence PASS；键值与 HEAD 一致 |
| 2026-12-07 | T28 第一档：D3D11 Present 设备丢失检测→fail-session；新增 deviceLost()、MVP_FORCE_RENDER_DEVICE_LOST 注入、--device-lost-check 与 CTest player_device_lost；解密 3 个封装态文件 | 用户选择第一档并确认方案 | 构建 0 警告；CTest 13/13；回归一致；17 样本 PASS；真实 TDR 用户验证通过（停播不崩溃，removed_reason=0x887A0007） |
| 2026-12-07 | T27 实现 mvp_player.dll（C ABI）；VideoPlayer 新增 hasEnded/hasFailed/lastErrorMessage；新增纯 C CTest sdk_c_api | 用户确认实现方案 | 构建 0 警告；CTest 12/12；12 个导出；回归一致；17 样本 PASS |
| 2026-12-07 | T27 新增纯 C SDK 头文件草案 include/mvp_sdk/mvp_player.h（未实现、未改 CMake） | 按计划（交付后停止） | C11/C++17/导出模式 /W4 /WX 编译通过 |
| 2026-12-04 | T26 接入：nativeDeviceHandle 替换为 nativeDeviceView；HwDeviceFactory 按 kind 校验；登记 T28 设备丢失任务 | 用户确认设计 | 构建 0 警告；CTest 11/11；三渲染器设备共享新旧一致；回归一致；17 样本 PASS |
| 2026-12-04 | T26 新增 include/render/native_device_view.h 声明与设备借用视图设计说明（未改调用点） | 按计划（交付后停止） | 头文件 /W4 /WX 独立编译通过；设计为文档审查 |
| 2026-12-04 | T25 VideoPlayer 接入控制邮箱：submit* 异步接口、pumpEvents 线程执行、轮询回执；新增 CTest player_async_control | 用户审核通过接入方案 | 构建 0 警告；CTest 11/11；回归一致；17 样本 PASS |
| 2026-12-04 | T25 修订：Close 在队列满时使用 1 个保留位；新增 2 个用例；提交 VideoPlayer 接入方案待审 | 用户确认 3 项 | 构建 0 警告；CTest 10/10；邮箱测试重复 50 次通过 |
| 2026-12-04 | T25 新增独立 ControlMailbox 原型与 CTest core_control_mailbox（未接入播放流程） | 按计划（交付后停止） | 构建 0 警告；CTest 10/10；邮箱测试重复 50 次通过；回归一致 |
| 2026-12-04 | T22 PlayerCore 5 个 FFmpeg 资源成员改为 unique_ptr+自定义删除器（新增 video_decoder_resources） | 按计划 | 构建 0 警告；CTest 9/9；回归一致；5 项专项检查与 17 样本 PASS |
| 2026-12-04 | T23 Demuxer 新增加锁的 videoCodecName/codecParameters；player_core 中 open/initDecoders 改用新接口 | 按计划 | 构建 0 警告；CTest 9/9；回归一致；17 样本格式回归 PASS 且新旧版解码路径一致 |
| 2026-12-04 | T21 新增 SdlSubsystemGuard（SDL 引用计数）；渲染器/Display/AudioPlayer 各自持有子系统引用，删除无条件 SDL_Quit | 按计划（守卫语义经用户确认） | 构建 0 警告；CTest 9/9；回归一致；渲染器回退与三种后端关闭重开 PASS |
| 2026-12-04 | T20 解码器工厂改为描述表；新增 CTest core_decoder_order | 按计划 | 测试先在旧代码上通过；构建 0 警告；CTest 9/9；回归一致；解码器输出与旧版一致 |
| 2026-12-04 | T24 剩余：CMP0144、C4244 饱和转换、/W4 与外部路径改为目标级 | 按计划 | 全量重建 0 警告；build.bat 两模式通过；CTest 8/8；回归一致；目标设置与改前一致 |
| 2026-12-04 | T19 RendererDiagnostics 分组为 display_copy/opengl/d3d11；DiagnosticsSnapshot 改为单个 renderer 成员 | 按计划 | 构建通过；CTest 8/8；回归一致；4 项检查键与稳定值与旧版一致；工具脚本引用键不受影响 |
| 2026-12-04 | 倍速经 atempo 实际生效（音频变速、音频时钟按媒体速率推进） | 用户反馈倍速不生效，选择方案 A | 构建通过；CTest 8/8；回归一致；0.5/1.0/1.5/2.0 推进比与设定一致；听感待用户验证 |
| 2026-12-04 | T18 PlayerCore 37 个诊断计数器收拢为 RuntimeCounters | 按计划 | Debug/Release 构建通过；CTest 8/8；回归一致；3 项检查报告键与 [diag:] 键序列与旧版一致 |
| 2026-12-04 | 中文路径拖放/打开修复；单文件展开为同目录播放列表；首末项 PageUp/PageDown 停留 | 用户反馈（T17 人工验证时发现） | Debug/Release 构建通过；CTest 8/8；回归一致；端到端按键驱动通过 |
| 2026-12-03 | T17 VideoPlayer 去除重复状态、core_player_ 改 const；PlayerCore::open() 重新应用音量/倍速 | 按计划（用户确认行为变化与计划修正） | Debug/Release 构建通过；CTest 7/7；回归一致；专项对照一致；临时探针 PASS；人工项待用户验证 |
| 2026-12-03 | compare_refactor_regression.ps1 取签名前拼回被日志拆开的报告行 | 用户选择插行处理方案 1 | 4 份历史插行输出转为一致；正常输出不受影响；反例仍报不一致 |
| 2026-12-03 | T24 linux_checks.cpp 非 Linux 提前返回后的代码移入 #else；仅 Linux 辅助函数加 __linux__ 条件 | 按计划清理 C4702 | C4702 79→0；Debug/Release 构建通过；CTest 7/7；回归一致；5 个 Linux 检查新旧输出逐字节一致 |
| 2026-12-03 | 回归插行频率调查（仅调查，未改代码） | 用户要求 | 见「回归日志插行调查」节 |
| 2026-12-03 | T16 新增 platform/env，9 个文件改用 platform::readEnvVar/envFlagEnabled（logger.cpp 除外） | 按计划统一环境变量读取 | Debug/Release 构建通过；CTest 7/7；回归 Debug 一致、Release 修复日志插行后一致；5 项专项对照一致 |
| 2026-12-03 | T15 PlayerCore/VideoPlayer 新增 setRendererOverride 并接入 open；新增 CTest core_playback_strategy | 按计划接线显式渲染偏好 | Debug/Release 构建通过；CTest 7/7（两配置）；回归签名一致 |
| 2026-12-03 | saveIni 写入前创建父目录；send-probe 线程改按值持有 shared_ptr 状态 | 用户要求处理已知问题 2、3 | Debug/Release 构建通过；CTest 6/6；回归签名一致；新旧对照一致 |
| 2026-12-02 | Ctrl+C 改为信号置标记+主循环检查；四种渲染窗口关闭文本输入（IME） | 用户确认的两项行为修复 | 编辑器诊断无错；构建/CTest/人工验证待用户执行 |
| 2026-12-01 | T14 播放主循环迁至 app/playback_application；ScopedEnvOverride 单一实现移至 platform | main() 只保留分发；保持 mvp_app 不依赖 diagnostics | Debug/Release 构建通过；CTest 6/6；回归签名一致；播放模式新旧对照一致；人工项待用户验证 |
| 2026-12-01 | T13 新增 mvp_app（CLI/设置）、settings_checks、renderer-fallback 迁入 backend_checks、CLI 单元测试 | 按计划拆分应用层 | Debug/Release 构建通过；CTest 6/6；回归签名一致；27 个 CLI 错误分支与 4 个检查新旧一致 |
| 2026-12-01 | T12b 播放行为诊断迁至 playback/serial/interaction/plugin 四个模块 | 按职责拆分 main.cpp | 三批均 Debug/Release 构建通过、回归签名一致；26 例新旧 Release 对照一致 |
| 2026-12-01 | T12a Linux/软解诊断迁至 linux_checks/software_decode_checks | 按职责拆分 main.cpp | Debug/Release 构建通过；两配置回归签名一致；11 例新旧 Release 对照一致 |
| 2026-12-01 | T11 Release 构建与回归 | 用户要求测试 Release | 构建通过；回归签名一致；11 例同配置对照一致 |
| 2026-12-01 | T11 性能与子进程诊断迁至 performance_checks/backend_session | 按职责拆分 main.cpp | Debug 构建通过；回归签名一致；未纳入回归的 7 个用例新旧对照一致 |
| 2026-12-01 | T10 后端诊断收口：main.cpp 删除重复实现，CMake 加入 backend_checks/output_color_checks | 交接时新模块已提交但未接入，存在两套实现 | Debug 构建通过；回归签名一致；T10 输出值级一致（除计时） |

## 遗留问题与风险
（逐步追加）
- 播放模式下 juren-30s.mp4 播放到末尾后进程不自行退出（停在 audio-idle，ended=None）；迁移前旧版同样存在，待单独立项排查。
- （已修复 2026-12-03）播放模式“不存在文件”分支未生成 config/player_settings.ini：根因为工作目录下无 config 目录。
- （已修复 2026-12-03）software-video-send-probe 超时分支 detach 的线程引用栈对象。
- 用户决定不处理：播放结束后进程不自行退出；播放窗口内 Ctrl+C 不退出。
- （已处理 2026-12-07，T31）saveAppSettings 原 12 个参数签名，已改为接收 `const AppSettings&`。
- （已核实 2026-12-07，不修改）`--core-playback-behavior-check`、`--ui-interaction-check` 在 Windows 上 FAIL/2 属预期：两者为 Linux 播放门禁（CP-405/CP-406，见 `docs/design/CROSS_PLATFORM_LINUX_MVP_PLAYBACK_GATE_DESIGN_2026-03-26.md`），`src/diagnostics/interaction_checks.cpp` 的总结果要求 `startup_platform == "Linux"`。最近一次 Release 回归中其余功能项全部为 true，仅 `platform_ok=false`。计划文档 T14 把 `--ui-interaction-check` 列为 Windows 验收项属计划笔误；用户决定维持现状。
- （用户决定不做 2026-12-08）OpenGL/Vulkan 渲染器未接入设备丢失检测（T28 只覆盖 D3D11）。影响范围：仅在手动选择这两个渲染器（配置或 `MVP_RENDERER_BACKEND`）且遇到 TDR 时，预期表现为画面停住并有错误日志，而非会话失败停播（由代码推断，未实测）。SDL 渲染器收到 `SDL_RENDER_DEVICE_RESET`/`SDL_RENDER_TARGETS_RESET` 已自动重建渲染器与纹理（`src/display.cpp`）。重新立项条件：OpenGL 或 Vulkan 成为默认渲染器。
- （用户决定不做 2026-12-08）T28 第二档：设备丢失后自动重建渲染器并续播。当前行为保持 T28 第一档：D3D11 `Present` 报设备移除/重置时会话失败、停止播放、不崩溃，错误经 `lastErrorMessage()` 可见（已用真实 TDR 验证）；用户可重新打开媒体恢复播放。
- 用户反馈（2026-12-01，T14 人工验证）：
  1. 播放中 Ctrl+C 无反应。复现（控制台附加后 GenerateConsoleCtrlEvent，%TEMP% 工作目录）：旧 Release 3/3 次进程崩溃退出
     （0xC0000005 / 0xC0000409，未写设置文件）；新 Release 1 次 0xC0000409、2 次挂起。两版均未达到“退出码 0”。
     根因（代码证据）：signalHandler 在 Windows 控制台控制线程中直接调用 g_player->stop()、Logger::shutdown()、exit(0)，
     与主线程并发操作同一 VideoPlayer，且 exit() 析构静态对象时主线程仍在使用 → 数据竞争/析构后使用，结果不确定（崩溃或死锁）。
     属迁移前既有缺陷；T14 将 g_player 移入 mvp_app 后静态析构顺序改变，使表现由“多为崩溃”变为“多为挂起”。
  2. 中文输入法下按 Q 不退出，需切英文。热键按 SDL_KEYDOWN 的 keysym.sym 查表，输入法激活时按键被 IME 接管，
     sym 不是 'q'。渲染器输入代码本批未修改（git diff 为空），属既有行为。
  两项均为行为修复，超出“行为不变”范围，待用户确认方案后实施。
  2026-12-02 用户确认：Ctrl+C 按“信号置标记 + 主循环检查后走正常退出（保存设置）”实施；输入法问题采用方案 A（关闭窗口文本输入）。
  本批尚未实施，细则见桌面交接文档 HANDOFF-modern-video-player-2026-12-02.md 第 5 节。
  2026-12-02 已实施，详见下节「Ctrl+C 退出与输入法快捷键修复」。

## Ctrl+C 退出与输入法快捷键修复（2026-12-02）

任务级别：标准任务（改变运行行为，涉及并发）。方案已由用户于 2026-12-02 确认。

### 需求转译
- 目标：播放/空闲窗口状态下 Ctrl+C（SIGINT/SIGTERM）与按 Q 一样正常退出；中文输入法下按 Q 等快捷键有效。
- 输入：控制台信号；播放窗口键盘事件。
- 输出：退出码 0、保存 `config/player_settings.ini`、日志正常刷新；窗口不触发 IME。
- 验收标准：控制台附加发送 Ctrl+C 连跑 3 次均退出码 0 且写出设置；中文输入法下 Q 退出、其它快捷键正常。
- 不在范围内：播放结束不自动退出、设置文件目录未创建等既有问题；热键映射逻辑；诊断子命令。

### 修改内容
- `src/app/playback_application.cpp`：`signalHandler` 只写 `std::atomic<int> g_quit_signal`；删除其中的
  `g_player->stop()`、`Logger::shutdown()`、`exit(0)`（替代旧逻辑，无兼容分支）。新增 `quitSignalReceived(stage)`，
  在空闲等待循环、播放循环（每 10ms）和每次打开媒体前检查，命中即置 `quit_requested`，走与按 Q 相同的退出路径。
- `src/render/d3d11_video_renderer.cpp`、`opengl_video_renderer.cpp`、`vulkan_video_renderer.cpp`、`src/display.cpp`（SDL 渲染器）：
  `SDL_CreateWindow` 成功后调用 `SDL_StopTextInput()`，并在 `SDL_WINDOWEVENT_FOCUS_GAINED` 时再次调用。
  `display.cpp` 新增 `#include "logger.h"`。未加 `SDL_HINT_IME_SHOW_UI`（停用文本输入已足够，待人工验证确认）。
  SDL 版本 2.30.11（`external/SDL2/include/SDL2/SDL_version.h`）。
- 读取通道：编辑器通道读取源码；编辑在 `tmp/edit-2026-12-02/**.txt` 副本上进行，校验明文/BOM/换行风格与原文件一致
  后删除原文件并 `Move-Item` 落位；落位后 5 个文件头均非 `%TSD-Header-###%`，哈希与副本一致。
  原文件在改前即为明文，密文备份已在上一轮存于 `encrypted-originals/`，本次未新增备份。

### 当前最终逻辑
1. 触发：SIGINT/SIGTERM → 控制台控制线程中 `g_quit_signal.store(signal)` 后立即返回。
2. 主线程在空闲等待、播放循环、打开媒体前检查标记；命中后 `quit_requested=true`，退出循环 → `stop()/close()` →
   `saveAppSettings` → `Logger::shutdown()` → 返回 0（已打开过媒体或空闲模式）。
3. 已知限制：`g_player->open()` 等长时间阻塞调用期间不会中断，待其返回后在下一个检查点生效（参考知识库「中断线程」：
   标记只在检查点被观察）。Windows 下 CRT 的 SIGINT 处理返回后进程继续运行，待验证（待用户运行确认）。
4. 播放窗口创建后及获得焦点时关闭 SDL 文本输入；快捷键仍走 `SDL_KEYDOWN` 查表，逻辑未变。

### 日志设计
- `[播放应用][退出信号] 收到退出信号，转入正常退出流程；signal=…；阶段=空闲等待/播放循环/打开媒体前`（Info，仅主线程输出，
  信号处理函数内不记日志）。
- `[D3D11渲染|OpenGL渲染|Vulkan渲染|SDL渲染][窗口创建] 已关闭文本输入…；TextInputActive=0|1`（Info，每次窗口创建一条）。
  焦点事件中不记日志，避免频繁切换时刷屏。

### 边界控制
- 已覆盖：空闲窗口状态 Ctrl+C；播放中/暂停中 Ctrl+C；播放列表切换间隙 Ctrl+C；重复信号（标记幂等）；窗口重建与重新获得焦点。
- 不适用：ROI、工位、PLC、剔除信号等工业视觉条目（本项目为桌面播放器）。
- 未覆盖：`open()` 阻塞期间的即时响应；诊断子命令模式（不安装信号处理，未变）。
- 并发查阅：`LLFC-Concurrency/90-AI检索入口.md`、`28-中断线程.md`（「中断请求与共享状态」「失败背景与边界」）。
  采用：只设置标记、由工作线程在检查点观察并自行结束，不从外部强杀；主循环为 10ms 轮询，无条件变量等待，故无需通知。
  标记用 `std::atomic<int>`（无锁，可在信号上下文安全写入，属本人推断，未单独验证）。

### 验证记录
- AI 执行：编辑器诊断 `playback_application.cpp`、`display.cpp` 无错；`git diff --stat` 仅 5 个源文件、+52/-8 行；
  落位文件头与哈希校验通过。
- 待用户验证：Debug/Release 构建（`build.bat`）；CTest 6/6；回归签名对比；Ctrl+C 连续 3 次退出码 0 且写出设置；
  中文输入法下 Q 退出、空格/方向键/F 等快捷键正常；日志中可见 `TextInputActive=0`。
- 结论：未验证（待用户构建验证）。
- 2026-12-03 验证结果：
  - 用户：Debug/Release 构建完成（exe 09:11/09:22，晚于源码 12-02 22:58）；中文输入法下快捷键正常，日志 `TextInputActive=0`。
  - AI：CTest 6/6 通过；Release 回归 `logs/after-ctrlc-ime-Release.txt` 对比基线 `SIGNATURE IDENTICAL`。
  - AI：Ctrl+C 自动测试（`tmp/ctrlc-test/send_ctrlc.ps1`：附加播放器控制台后 `GenerateConsoleCtrlEvent(CTRL_C)`，
    仓库根为工作目录）：播放中 3 次、空闲窗口 1 次，均退出码 0，日志含 `signal=2` 及对应阶段，
    `config/player_settings.ini` 每次更新。修复前同法为崩溃或挂起。
  - 用户反馈“播放中按 Ctrl+C 没有反应”：对应运行的 Release 日志（`build-vs2022-x64/Release/logs`，09:18–09:21）
    中无 `signal=` 记录，说明进程未收到控制台 Ctrl+C。推断（待验证）：按键时键盘焦点在播放窗口而非控制台窗口；
    播放窗口中的 Ctrl+C 是普通按键事件，不产生 SIGINT。等待用户在控制台窗口获得焦点后复测。
  - 2026-12-03 用户复测（控制台窗口获得焦点后按 Ctrl+C）：确认可以退出。结论：通过。已提交 `0cee127`（未推送）。

## 已知问题修复：设置目录与 send-probe 线程寿命（2026-12-03）

任务级别：标准任务。用户选定方案：问题 2 在 `saveIni` 中创建父目录；问题 3 共享状态改 `shared_ptr` 按值捕获。

### 修改前流程与根因
- 问题 2：`SettingsManager::saveIni` 直接打开 `<目标>.tmp`，父目录不存在时失败（日志“无法打开临时文件”）。
  复现（`%TEMP%` 空目录、旧 Release）：无 `config/` → 未生成；先建 `config/` → 生成。仓库根因已有 `config/` 未触发。
- 问题 3：`runSoftwareVideoSendProbeAndExit` 的 send 线程 `[&]` 引用栈上的 atomic、`codec_ctx`、`packet`；
  超时后 `detach`，正确性依赖 `flushAndExit` 在函数返回前终止进程。

### 修改内容
- `src/config/settings_manager.cpp`：`saveIni` 写临时文件前 `create_directories(parent)`；失败记
  `[配置][保存] 失败；路径=…；原因=创建目录失败；目录=…；错误=…`（Warning）并返回 false。其余流程不变。
- `src/diagnostics/software_decode_checks.cpp`：新增 `SendProbeState`（atomic 状态 + `codec_ctx`/`packet`，析构释放）；
  send 线程按值捕获 `shared_ptr`；主线程通过引用别名读取，报告代码未改。启动 send 线程后两个 FFmpeg 对象归状态所有，
  主线程末尾 `send_state.reset()`；超时时由分离线程持有最后引用，进程终止前不会被释放。未启动线程时仍由主线程释放。
  `read_ahead_thread` 仍为 `[&]` 但总被 join，不在本次范围。
- 加密处理：`software_decode_checks.cpp` 改前磁盘为封装态（先前被编辑器保存重新封装），经 `git hash-object -w --no-filters`
  取明文 blob（换行规范化后与 HEAD `4959c5c` 一致），密文备份覆盖写入 `encrypted-originals/src/diagnostics/`。
  两文件均在 `tmp/edit-2026-12-03/*.txt` 编辑后 Move-Item 落位，文件头非 `%TSD-Header-###%`。

### 边界与查阅
- 已覆盖：目录不存在/已存在；无父目录的相对文件名（`has_parent_path` 为假时跳过）；send 正常完成、未启动、超时三条路径的释放归属。
- 未覆盖：超时分支未实际触发（无会挂起 send 的样本）；目录权限不足未实测。
- 并发查阅：`LLFC-Concurrency/01-线程基础.md`「分离与生命周期」「参数与寿命的失败交错」：分离线程引用局部变量的风险，
  处理方向之一为智能指针传参；本次采用该方向。

### 验证记录
- Debug/Release 构建退出码 0；CTest 6/6；Release 回归 `logs/after-known-issues-Release.txt` `SIGNATURE IDENTICAL`。
- 问题 2：`%TEMP%` 空目录运行新 Release 打开不存在文件 → 退出码 1（不变），`config/player_settings.ini` 已生成。
- 问题 3：`--software-video-send-probe` 新旧 Release（`tmp/pre-T10-release`）对照：`juren-30s.mp4` 38 行、键名一致、退出码 0；
  `base_h264_aac.mp4` 各 3 次，报告行 36、退出码 2，一致（首次对照一次 40 行为已知异步日志插行抖动）。
- 结论：通过（超时分支仅代码审查，未运行验证）。已提交 `b18d02c`（未推送）。

## T15 普通播放路径显式渲染偏好接线（2026-12-03）

任务级别：标准任务（新增接口与构建目标）。依据 `docs/plans/NEXT_OPTIMIZATION_FOR_GPT_2026-11-11_DETAILED.md` T15 节，用户指示“T15 开始”。

### 修改前流程
- `PlaybackPreferences::renderer_override` 已存在，但 `PlayerCore::open` 未赋值；`PlaybackStrategy` 在其为空时读 `MVP_RENDERER_BACKEND`。
- 核实：`src/app/playback_application.cpp` 未设置 `MVP_RENDERER_BACKEND`（grep 无命中），故应用层无需改为调用新接口。

### 修改内容
- `include/core/player_core.h`/`src/core/player_core.cpp`：新增 `setRendererOverride(std::optional<VideoRendererType>)`、
  `rendererOverride()`，成员 `renderer_override_` 由新锁 `preference_mutex_` 保护；`open()` 中在 `preferred_renderer` 之后赋值
  `preferences.renderer_override`，有值时记 `[播放核心][渲染偏好] 使用显式渲染器覆盖；renderer=…`（Info）。
- `include/video_player.h`/`src/video_player.cpp`：同名转发；门面保存值并在 `open()` 时与其他偏好一起下发（与 `preferred_renderer_` 同模式）。
- 新增 `tests/playback_strategy_tests.cpp`（链接 `mvp_core`）与 CTest `core_playback_strategy`：3 例——显式 OpenGL 覆盖
  （首项 OpenGL，reason `renderer-override-env`）、无覆盖默认顺序（D3D11, SoftwareSDL, OpenGL；`platform-default-order`）、
  驱动提示 software（首项 SoftwareSDL；`d3d11-driver-hint-software`）。测试前清空两个环境变量，结束时恢复。
- 未改：诊断函数中的 `ScopedEnvOverride("MVP_RENDERER_BACKEND", …)`；应用层流程。运行行为不变（无调用方设置覆盖）。
- 加密处理：6 个文件在 `tmp/edit-T15/*.txt` 编辑后 Move-Item 落位，文件头均非 `%TSD-Header-###%`。

### 边界与查阅
- 并发：`renderer_override_` 可能由应用线程设置、`open()` 读取，`std::optional` 非原子，故用互斥锁；锁内仅拷贝，不调外部函数。
  查阅 `LLFC-Concurrency/03-互斥和死锁.md`「锁的使用」「数据与操作边界」「失败交错」：采用 `lock_guard` 作用域管理；
  读写各自是完整操作（整体赋值/整体拷贝），不存在“检查后再操作”的复合调用；单锁且锁内不获取其他锁，无死锁顺序问题。
- 不适用：工业视觉条目。

### 验证记录
- 重新配置 CMake 退出码 0；Debug/Release 构建 0 错误。Debug 新出现 2 条 C4244（`d3d11_video_renderer.cpp:1226-1227`），
  为既有代码因本轮重新编译而显示，与本次改动无关（改动位于 2607/4933 行）；Release 0 警告。
- CTest（ctest -C Debug/Release）：7/7 通过，含 `core_playback_strategy`（3 例）。
- 回归：`logs/after-T15-Debug.txt`、`logs/after-T15-Release.txt` 均 `SIGNATURE IDENTICAL`。
- 结论：通过。已提交 `64b9692`（未推送）。

## T16 统一环境变量读取（2026-12-03）

任务级别：标准任务（行为不变重构，涉及构建配置）。依据计划文档 T16 节，用户指示“提交并继续”。

### 修改前流程
- 核实（grep `getenv|_dupenv_s`）共 9 处本地实现，语义一致（空键返回未设置；Windows `_dupenv_s`，其他 `std::getenv`）：
  `audio_player.cpp`（`getEnvironmentValueCopy`，返回空串）、`playback_strategy.cpp`、`d3d11/opengl/vulkan_video_renderer.cpp`（`readEnvVar`）、
  `player_core.cpp`（`envFlagEnabled` 及 VAAPI 处裸 `std::getenv`）、`software_decode_checks.cpp`（`envFlagEnabled` 副本）、
  `backend_checks.cpp`（`read_env` lambda）、`scoped_env_override.cpp`（`get`）。计划所列 `diagnostic_support` 已在 T14 移走，实际在 `scoped_env_override.cpp`。

### 修改内容
- 新增 `include/platform/env.h`、`src/platform/env.cpp`（加入 `MVP_PLAYER_SOURCES`）：`readEnvVar` 返回 `std::optional<std::string>`；
  `envFlagEnabled` 判定规则与 `player_core.cpp` 原实现一致（小写、去空白后匹配 1/true/yes/on）。
- 9 个文件删除本地实现并改用公共函数；三个渲染器在匿名命名空间内 `using platform::readEnvVar;`，调用点不变。
  原返回空串的两处用 `.value_or(std::string{})` 保持语义。
- VAAPI（仅 Linux 编译）：原来保存 `getenv` 返回的指针；现在用函数局部 `std::optional<std::string> env_device` 保存副本，
  `requested_device_name` 指向其 `c_str()`，生存期覆盖同函数内的后续使用。Windows 下不编译，未在 Linux 验证。
- `logger.cpp` 不替换：日志初始化早于其他模块，保持独立（按计划）。
- 加密处理：`backend_checks.cpp`、`scoped_env_override.cpp` 改前磁盘为封装态（2026-12-02 10:16 重新封装），经
  `git hash-object -w --no-filters` 取明文（规范化后与 HEAD 一致），密文备份覆盖写入 `encrypted-originals/`。
  另发现 `include/platform/scoped_env_override.h` 磁盘同为封装态，本次未改动、未解密（git 内容为明文，不影响提交）。
  12 个文件均在 `tmp/edit-T16/*.txt` 编辑后 Move-Item 落位，文件头非 `%TSD-Header-###%`。

### 验证记录
- 重新配置 CMake 退出码 0；Debug/Release 构建 0 错误，仅既有 C4244（`d3d11_video_renderer.cpp` 行号上移 18 至 1208-1209）。
- CTest 两配置 7/7。回归 Debug `SIGNATURE IDENTICAL`。
- 回归 Release 连续 3 次报签名不一致，均为异步日志行插入报告行中间把一行拆为两行（位置各不相同：
  `paused-seek-serial-check.result`、`performance-log-check.video_frame_queue_push_timeouts`、
  `performance-log-check.renderer_opengl_native_interop_active`）。把被拆开的行拼回后三次签名均与基线一致。
  属交接文档已知问题 5；本轮未修改日志或输出代码。此前 T15 等回归 0 次插行，本次频率升高原因待验证。
- 专项新旧（`tmp/pre-T10-release`）Release 对照，退出码与报告键全部一致：`--opengl-output-color-check`（LUT，26 键，
  `output_lut_configured=true` 说明 `MVP_OPENGL_3DLUT_FILE` 仍被读取）、`--d3d11-hdr-output-check`（32 键）、
  `--forced-failsession-check`（19 键，PASS）、`--vulkan-diagnostics`（11 键，退出码 2 不变）。
- 结论：通过（Linux VAAPI 分支未验证）。已提交 `543dc03`（未推送）。

## 回归日志插行调查（2026-12-03）

- 机制（代码证据）：诊断报告由主线程经 `std::cout` 写 stdout；Quill 后端线程经 `ConsoleSink("stdout")`
  （`src/logger.cpp` `startQuill`）异步写同一 stdout，两者无共享锁。报告行由多次 `operator<<` 拼成，后端线程可在其间写入整行日志，
  把报告行拆成「前缀+日志」和「后缀」两行。签名对比脚本按位置比较（`-SyncWindow 0`），缺一个键即整体错位。
- 触发点：历次插入的日志均为 `PlayerCore ... reason=close completed`（及 forced fail-session 注入的会话释放），
  即 `player.close()` 后后端线程尚未刷完、主线程已开始打印报告。日志级别 `config/logging.conf` 为 debug。
- 频率统计（logs/ 下 34 份回归输出）：11-14–12-03 共 4 份出现插行：`refactor-after-decrypt-Release`（1），
  `after-T16-Release`/`-2`/`-3`（2/1/1，12:34–12:37 连续三次）。均为 Release。
- 复测：同一 T16 Release exe，将出现过插行的 4 个检查各运行 8 次（32 次）插行 0；稍后完整 Release 回归
  `after-T16-Release-4` `SIGNATURE IDENTICAL`；T24 后 Debug/Release 回归插行 0。
- 结论：未发现代码变更导致频率升高的证据（T16 未改日志、输出或关闭流程；`logger.cpp`/`logging.conf`/回归脚本本轮未改）。
  12:34–12:37 的连续发生更符合当时的调度时序波动；当时系统负载未记录，具体诱因待验证。
  该竞争是既有结构性问题，只影响合并的 stdout，不影响报告内容或退出码。
- 可选处理（未实施，需用户确认）：① 对比脚本在取签名前把「前缀+时间戳日志」与下一行拼回（只改测试工具）；
  ② 回归脚本运行时设 `MVP_LOG_DIR` 之外的控制台日志关闭开关（当前无此开关，需改 logger）；
  ③ 诊断命令在打印报告前等待日志后端刷新（改诊断代码，影响面最大）。
- 处理（2026-12-03，用户选择①）：`tools/compare_refactor_regression.ps1` 新增 `Get-RepairedLines`，取签名前把匹配
  `^<报告前缀><yyyy-MM-dd HH:mm:ss.fff> [` 的行去掉日志部分并与下一行拼接，每次拼接输出一行 `[compare][rejoin]` 提示。
  脚本保持 ASCII、无 BOM、CRLF（与 tools 下其他脚本一致，避免 PowerShell 5.1 以 ANSI 读取中文乱码）。
  验证：`after-T16-Release`/`-2`/`-3`、`refactor-after-decrypt-Release` 均由不一致变为 `SIGNATURE IDENTICAL`（分别提示 2/1/1/1 处拼接）；
  `after-T24-Debug`/`-Release` 无提示且一致；反例（删除 `screenshot-check.captured` 行）仍报差异并非 0 退出。

## T24 清理 linux_checks.cpp 的 C4702（2026-12-03）

任务级别：标准任务（行为不变重构）。依据交接文档第 7 节与计划文档：把 `#if !defined(__linux__) ... return false; #endif` 之后的代码包进 `#else`，不得用 pragma。

- 修改前：Debug 构建 C4702（无法访问的代码）共 79 条，全部在 `src/diagnostics/linux_checks.cpp`，来自 5 个 Linux 检查函数。
- 修改：5 个函数均改为 `#if !defined(__linux__) … return false; #else … #endif`；仅被 Linux 分支使用的匿名命名空间辅助
  （`rejectInvalidInput`、`BackendPlaybackSample`、`sampleBackendPlayback`、`runtimeTransitionsClean`、`collectSdlAudioDrivers`）加
  `#if defined(__linux__)`，避免 Windows 下产生未使用函数警告。`printNonLinuxReport`、`boolText` 两平台均用，保持不变。
  仅新增预处理指令，函数体内容未改；保持 CRLF。在 `tmp/edit-T24/*.txt` 编辑后 Move-Item 落位，文件头非 `%TSD-Header-###%`。
- 验证：Debug/Release 构建退出码 0；`linux_checks.cpp` 警告 0（C4702 79→0），无新增警告（仅既有 C4244 两条）。
  5 个 `--linux-*` 检查 × 2 种输入（正常文件/不存在文件）× Debug/Release，与 `tmp/pre-T10-release` 旧版输出逐行一致、
  退出码均为 2；CTest 两配置 7/7；回归 `logs/after-T24-Debug.txt`、`logs/after-T24-Release.txt` 均 `SIGNATURE IDENTICAL`。
- 未验证：Linux 下编译与运行（本机无 Linux 环境）；Linux 分支源码未改动，风险低。
- 结论：通过（Linux 平台待验证）。已提交 `e0bcc80`（含对比脚本，未推送）。

## T17 VideoPlayer 门面去除重复状态（2026-12-03）

任务级别：标准任务（改变运行行为）。实施前已向用户提交冲突说明并获确认。

### 修改前流程与问题
- `VideoPlayer` 缓存 `volume_`、`playback_speed_`、`prefer_hardware_decode_`、`preferred_renderer_`、`renderer_override_`、
  `subtitle_enabled_`；热键经 `PlayerCore::pumpEvents`（`player_core.cpp` 约 3231–3275 行）只改 PlayerCore，缓存不变。
- 后果（代码推导）：① `VideoPlayer::open()` 用旧缓存覆盖 PlayerCore，热键调过的音量/倍速/字幕开关在切换下一项时被还原；
  ② 应用退出保存设置读门面 `getVolume()/getPlaybackSpeed()`，热键调整从未写入 `player_settings.ini`。
- 计划修正：计划要求直接删除 `open()` 中的重新下发，但 `PlayerCore::open()` 新建 `AudioPlayer`（`volume_{1.0f}`）并调用
  `clock_.reset()`（`speed_=1.0`），只删不补会使实际音量/倍速与报告值不一致。用户选择在 PlayerCore::open() 内重新应用。

### 修改内容
- `include/video_player.h`：删除上述 6 个缓存成员（含 T15 加的 `renderer_override_`）；`core_player_` 改为
  `const std::unique_ptr<core::PlayerCore>`；内联字幕转发方法去掉判空。保留 `playing_/paused_/current_time_`（回调驱动，不在范围）和
  外部字幕 `subtitle_path_/subtitle_items_`。
- `src/video_player.cpp`：对应 setter/getter 直接转发 PlayerCore（裁剪由 PlayerCore 完成，范围相同）；`open()` 只保留
  `clearExternalSubtitles` 与外部字幕重新下发；删除永不执行的 `if (!core_player_) make_unique` 与全部 `core_player_ ? … :` 判空；
  `hotkeyManager()` 删除不再需要的静态兆底对象。
- `src/core/player_core.cpp` `open()`：`clock_.reset()` 后调用 `setVolume(volume_.load())`、`setPlaybackSpeed(speed_.load())`，
  新增 Info 日志 `[播放核心][打开媒体] 已重新应用播放偏好；volume=…；speed=…；subtitle_enabled=…`。
  字幕开关 `subtitle_enabled_` 在 PlayerCore 内跨 open 保留（open/close 未重置，已核实），无需重新应用。
- 前提核实：`PlayerCore::setVolume/setPlaybackSpeed/setSubtitleEnabled/setPreferHardwareDecode/setPreferredRenderer` 在未 open 时
  只写成员（`audio_player_`、`render_overlay_sink_` 均有判空），不访问空指针；全仓无 VideoPlayer 赋值/移动，`const` 成员不影响编译。
- 加密处理：3 个文件在 `tmp/edit-T17/*.txt` 编辑后 Move-Item 落位，文件头非 `%TSD-Header-###%`。

### 当前最终逻辑
1. 音量、倍速、字幕开关、硬解偏好、渲染偏好/覆盖只保存在 PlayerCore 一处；门面读写均直达 PlayerCore。
2. 每次 `PlayerCore::open()` 成功前，把已保存的音量、倍速应用到新音频设备与重置后的时钟。
3. 热键调整跨播放列表项保持；退出时保存的是实际生效值。

### 边界与查阅
- 已覆盖：未 open 时设置；连续两次 open/close；超范围值裁剪（音量 5.0→1.0、倍速 0.1→0.5，与原门面裁剪范围一致）。
- 并发：`volume_`/`speed_` 为 atomic；`subtitle_enabled_` 由 `subtitle_mutex_` 保护，门面改为通过加锁接口读取，比原门面非原子 bool 更安全。
- C++/Qt 知识库（AGENTS 第 17 节）：读取 `CppQt_KnowledgeBase/90-AI上下文包/AI编码指令.md`（八条禁令、六个模式、自检顺序）
  与 `50-反模式清单/50-反模式速查表.md`。逐项自查：①无 bool 关键语义参数新增；②无多同类型裸标量参数新增；③④⑤⑨不适用（无 Qt、
  无借用对象）；⑥`VideoPlayer` 非 Pimpl，析构已在 .cpp 定义；⑦未引入 `shared_ptr`；⑧可能无值仍用 `std::optional`（`rendererOverride`）；
  ⑩无 volatile。所有权：`core_player_` 为唯一所有者 `unique_ptr`，改为 `const` 后构造即确定、生命周期与门面一致，符合“默认 unique_ptr、RAII”。
- 未发现既有问题（记录不修）：临时探针测得倍速 1.5 时音频时钟下媒体推进仍约 1.0x（每 2s 推进 2.01/2.03s），
  `Clock::setSpeed` 只影响 System 时钟源，音频无变速（atempo）处理。与 T17 无关，旧版同样存在（推断，未用旧 exe 实测）。

### 验证记录
- Debug/Release 构建退出码 0，无新增警告。CTest 两配置 7/7；回归 `logs/after-T17-Debug.txt`、`-Release.txt` 均 `SIGNATURE IDENTICAL`。
- 专项（新旧 Release 对照）：`--settings-persistence-check`、`--interaction-freeze-check` PASS/0 键一致；`--delay-adjust-check` PASS/0，
  逐行对比无差异（首次键序列不等为日志插行，复测一致）；`--ui-interaction-check`、`--core-playback-behavior-check` FAIL/2，
  与基线和旧版一致（既有结果）。
- 临时探针（`tmp/t17-probe/probe.cpp`，链接已构建的 Release `mvp_core`，未加入仓库构建）：未 open 时设音量 0.3、倍速 1.5、
  字幕关 → 连续两轮 open/play/close，两轮读取均为 0.30/1.50/0；裁剪正确；`result=PASS`。
- 待用户验证（人工）：播放中按 `+`/`-` 改音量后 PageDown 切下一项，音量保持；退出后 `config/player_settings.ini` 的
  `player.volume_percent` 为调整后的值。
- 结论：自动验证通过；用户 2026-12-03 确认人工项通过。已提交 `2225254`（未推送）。

## 中文路径与同目录播放列表（2026-12-04）

任务级别：标准任务（改变运行行为）。用户确认方案：单个本地文件（命令行与拖放）自动加入同目录媒体、从当前文件开始；
文件名自然排序；只收 mp4/mkv/avi/mov/webm/flv/ts/m2ts/wmv/m4v，不递归；最后一项 PageDown 停在当前项并记日志。

### 修改前流程与根因（证据）
- 中文路径：用户日志 `build-vs2022-x64/Release/logs/modern-video-player.log` 22:32:17 为
  `Ignoring dropped input: …\juren-30s - \xE5\x89\xAF\xE6\x9C\xAC.mp4 reason=path does not exist`，字节为 UTF-8 的“副本”。
  路径来源均为 UTF-8：SDL 拖放事件、SDL2main 提供的 argv（实测：命令行中文路径的 `is_regular_file` 返回 ec=3，而
  `--probe-file` 经 FFmpeg（UTF-8）打开正常）。代码用 `std::filesystem::path(std::string)` 按系统 ANSI（ACP=936）解释，导致中文路径存在性
  检查失败；外部字幕的 `std::ifstream(std::string)` 同理。
- PageDown：单个文件时播放列表只有 1 项，用户日志 22:32:50 显示 PageDown 后回到空闲窗口。另核实：`PlayerCore::pumpEvents`
  收到下一项/上一项请求时自行 `stop()`，使应用层无法实现“末项停留”（首次端到端测试中末项 PageDown 后列表结束）。

### 修改内容
- `include/app/playlist_inputs.h`、`src/app/playlist_inputs.cpp`：新增 `pathFromUtf8`（`u8path`）与 `buildFolderPlaylist`（同目录列举、
  扩展名白名单、自然排序、返回起始序号与失败原因）；`buildPlaylistFromInputs` 的扩展名/标题改用 UTF-8 解释。播放列表项 uri/title 均为 UTF-8。
- `src/app/playback_application.cpp`：拖放路径保持 UTF-8，存在性检查与规范化经 `pathFromUtf8`/`u8string`；新增 `expandSingleFileToFolder`（命令行与拖放
  均调用）；单文件输入时不再使用设置中保存的 `last_playlist_index`（属于旧列表）；PageDown 在末项、记录
  `[播放列表][下一项] 已是最后一项，继续播放当前项` 后不切换。日志 `[播放列表][同目录展开] 完成/跳过；来源…；原因…`。
- `src/core/player_core.cpp`：`pumpEvents` 收到下一项/上一项请求时只置标记，不再 `stop()`；切换时应用层原有的
  `stop()/close()` 负责停止。其他调用方已核实无（诊断代码不使用该请求）。上一项在第一项时保持原行为（重播当前项）。
- `src/app/app_settings.cpp` `detectAutoSubtitlePath`、`src/video_player.cpp` `loadExternalSubtitle`、`src/subtitle/srt_parser.cpp`、
  `src/subtitle/ass_parser.cpp`：外部字幕路径按 UTF-8 解释（`u8path`），支持中文路径的同名字幕。
- 新增 `tests/playlist_inputs_tests.cpp` 与 CTest `app_playlist_inputs`（6 例：中文目录自然排序/扩展名过滤/不递归、中文文件名起始项、
  单项标题 UTF-8、不存在文件带原因、非视频扩展名、URL）。
- 加密处理：`src/app/app_settings.cpp` 改前磁盘为封装态，经 git 通道取明文（与 HEAD 一致），密文备份写入 `encrypted-originals/`。
  其余文件均在 `tmp/edit-folder/*.txt` 编辑后 Move-Item 落位。过程中一次先 Move 到 `.h/.cpp` 名的临时文件被加密驱动封装、
  后经文本转码损坏，已删除重建（未落位）；最终入库文件均校验非 `%TSD-Header-###%`。

### 边界
- 已覆盖：中文目录/文件名（含空格）、大小写扩展名、子目录不递归、非视频文件、URL、不存在文件、末项 PageDown。
- 不变：多个文件或 m3u8 输入；诊断命令（`--playlist-flow-check` 不走展开）；设置文件格式。
- 未覆盖：大目录（数千文件）的列举耗时；网络共享目录；非 Windows 平台（`u8path` 在 POSIX 为原样字节，未实测）。

### 验证记录
- Debug/Release 构建退出码 0，无新增警告；CTest 两配置 8/8；回归 `logs/after-folder-Debug.txt`/`-Release.txt` `SIGNATURE IDENTICAL`；
  `--delay-adjust-check`、`--subtitle-ownership-check` 新旧退出码与报告键一致。
- 端到端（`tmp/folder-e2e/drive3.ps1`：启动 Release、置前 SDL 窗口并发送真实按键）：`%TEMP%\mvp-folder-e2e\中文目录` 下
  `a10.mp4`、`a2.mp4`、`巨人 - 副本.mp4`，命令行打开 `a2.mp4` → 展开 3 项起始 0；PageDown×3 依次打开 a10、巨人 - 副本、
  第 3 次记录“已是最后一项”且继续播放；按 Q 退出码 0。直接打开中文文件名 → 起始序号 2、打开成功。
- 待用户验证：窗口拖入中文文件名（拖放路径来自 SDL 事件，未自动化）。
- 结论：自动验证通过；拖放中文文件待用户确认。已提交 `0ed02fc`（未推送）。

## T18 PlayerCore 诊断计数器收拢（2026-12-04）

任务级别：标准任务（行为不变重构）。依据计划文档 T18 节。

- 修改前：`include/core/player_core.h` 中 `demux_video_packets_` 至 `illegal_pipeline_transitions_` 共 37 个 `std::atomic` 成员；
  `resetDiagnostics` 逐个 `store`，`getDiagnosticsSnapshot` 逐个 `load`，全文件引用 157 处；其他文件无直接访问（已检索）。
- 修改（脚本化机械替换，脚本 `tmp/t18/apply.ps1` 执行后已删除）：
  1. 新增私有 `struct RuntimeCounters`，37 个成员原样移入（类型、初值不变，去掉尾部下划线；`video_send_packet_last_ret` 初值仍为
     `std::numeric_limits<int>::min()`）；成员 `counters_`。
  2. `RuntimeCounters::reset()`（`video_send_packet_last_ret` 置 `kVideoSendPacketRetNotSet`）与 `fillSnapshot()`；
     `resetDiagnostics` 中 37 条 store 改为一次 `counters_.reset()`，其余语句（渲染器/队列 reset、时间戳）不变。
  3. `getDiagnosticsSnapshot` 中第一条计数器赋值处改为 `counters_.fillSnapshot(snapshot)`；原先分在后段的失败计数与耗时
     total/max 赋值一并由其完成（均为独立 load，提前读取不影响数值语义）；`runtime_drop_total` 等派生字段仍在其后计算。
  4. 其余 `xxx_.fetch_add/load/store` 改为 `counters_.xxx`；`maybeLogDiagnostics` 的 `[diag:` 输出格式与字段顺序未改。
- 加密处理：两文件在 `tmp/t18/*.txt` 改写后 Move-Item 落位，文件头非 `%TSD-Header-###%`。
- 验证：Debug/Release 构建退出码 0，无新增警告；CTest 两配置 8/8；回归 `logs/after-T18-Debug.txt`/`-Release.txt` 一致；
  与 `tmp/pre-T10-release` 旧版对照：`--performance-log-check`（169 键）、`--forced-failsession-check`（19 键）、
  `--close-reopen-serial-check`（26 键）退出码、报告键集合一致，输出中 `[diag:` 行的键名序列一致。
- 并发：计数器仍为各自独立的 atomic，读写方式与内存序未变，未引入锁。
- 结论：通过。

## 倍速播放实际生效（2026-12-04）

任务级别：标准任务（改变运行行为，新增依赖链接）。用户选择方案 A：音频经 FFmpeg atempo 变速（保持音调）。

- 根因（代码证据）：有音轨时主时钟取自音频设备实际播放进度（`AudioPlayer::audioCallback` 写 `playback_pts_`，音频消费线程
  `clock_.setAudioClock`）；`Clock::setSpeed` 只影响 System 时钟源；音频始终按 1.0x 送入设备，故画面随音频 1.0x 推进。
  T17 临时探针实测：设 1.5x 时每 2s 媒体推进 2.01/2.03s。
- 修改：
  1. 新增 `include/core/audio_tempo.h`、`src/core/audio_tempo.cpp`（加入 `MVP_PLAYER_SOURCES`）：`abuffer → atempo → aformat → abuffersink`
     滤镜图，输入输出均为设备输出格式（交错 PCM）；按输出样本数换算媒体 pts（`base_pts + 输出样本/采样率 × 倍速`）；
     建立失败记 `[音频变速][建立滤镜] 结果=失败…处理=按原速输出音频`（Warning，同一倍速只报一次），成功记 Info。
  2. `PlayerCore::startAudioConsumer`：线程内持有 `AudioTempo`；倍速≠1.0 时变速后提交，并以 `media_rate=倍速` 提交给
     `AudioPlayer`；时间线 serial 变化（seek/flush）时重置滤镜；回到 1.0 时释放滤镜并记 `[音频变速][恢复原速]`。
  3. `AudioPlayer::play` 新增 `media_rate` 参数（默认 1.0），回调中播放 pts 按 `偏移/字节率 × media_rate` 推进，使音频主时钟按媒体时间前进。
  4. `CMakeLists.txt`：三条 FFmpeg 查找路径均加入 avfilter（`external/ffmpeg/lib/avfilter.lib` 已存在，`avfilter-11.dll` 已由既有 GLOB 部署）。
- 并发：`AudioTempo` 只在音频消费线程创建和使用，不跨线程共享；`speed_` 为 atomic 读取。
- 加密处理：新文件以 `.txt` 写入后改名落位；现有文件在 `tmp/edit-speed/*.txt` 编辑后 Move-Item；均校验非 `%TSD-Header-###%`。
  过程中发现：在 `tmp/` 下直接新建 `.cpp`（编辑器写入）会被封装或写成 0 字节，已改为 txt 改名方式，未影响仓库文件。
- 验证：
  - 重新配置 CMake 退出码 0；Debug/Release 构建 0 错误、无新增警告；CTest 两配置 8/8；回归 `logs/after-speed-Debug.txt`/`-Release.txt` 一致。
  - 测速探针（`tmp/t17-probe/speed.cpp`，链接 Release `mvp_core`，3 秒窗口）：1.0x 推进比 1.02、0.5x 0.50、1.5x 1.53、2.0x 2.03；
    四档 `late_drops=0`，渲染帧数随倍速成比例（96/49/144/192）。
  - `--delay-adjust-check`、`--seek-burst-serial-check`、`--performance-log-check` 均 PASS/0。
- 未覆盖 / 待用户验证（人工）：变速后的听感（音调保持、无爆音）；播放中按快捷键调倍速、暂停恢复、seek 后的连续性。
- 已知限制：atempo 存在少量缓冲延迟，换算 pts 时未扣除，可能带来数十毫秒级的固定偏移（未测量，待验证）。
- 结论：自动验证通过；用户 2026-12-04 人工确认听感与中文拖放正常。已提交并推送 `2affa6a`。

## T19 渲染器诊断字段分组（2026-12-04）

任务级别：标准任务（行为不变重构）。依据计划文档 T19 节；前置 T10、T18 已完成。

- 修改前：`RendererDiagnostics` 为 52 个扁平字段（4 个 `display_copy_*`、27 个 `opengl_*`、21 个 `d3d11_*`）；
  `DiagnosticsSnapshot` 有同样 52 个扁平副本（`display_copy_*` 同名，其余加 `renderer_` 前缀），
  `PlayerCore::getDiagnosticsSnapshot` 逐字段复制 52 条。核对：两边一一对应，复制均为原样赋值，无换算。
- 修改（脚本化机械替换，脚本 `tmp/t19/apply.ps1` 执行后删除；字段对应关系由头文件自动推导并断言数量为 52）：
  1. `include/render/video_renderer.h`：新增 `DisplayCopyStats`、`OpenGLRendererDiagnostics`、`D3D11RendererDiagnostics`，字段去掉
     `display_copy_`/`opengl_`/`d3d11_` 前缀，类型与默认值不变；`RendererDiagnostics` 只含 `display_copy`、`opengl`、`d3d11` 三个成员。
  2. `include/core/player_core.h`：`DiagnosticsSnapshot` 删除 52 个扁平字段，原位置新增 `render::RendererDiagnostics renderer;`。
  3. `src/core/player_core.cpp`：52 条逐字段复制改为 `snapshot.renderer = renderer_diagnostics;`；`[diag:` 日志中 3 处
     `display_copy_*` 改为嵌套访问，输出文本不变。
  4. 三个渲染器 `getDiagnostics()` 改写嵌套字段；`backend_checks`、`output_color_checks`、`performance_checks` 读取路径改为
     `diag.renderer.<组>.<字段>`。三个诊断文件的全部字符串字面量（248/65/262 个）改前改后逐个相同，报告键文本未改。
- 加密处理：9 个文件改前均为明文，在 `tmp/t19/*.txt` 改写、按原文件 BOM 与换行风格写回后 Move-Item 落位，文件头非 `%TSD-Header-###%`。
- 验证：
  - Debug/Release 构建退出码 0，无新增警告；CTest 两配置 8/8；回归 `logs/after-T19-Debug.txt`/`-Release.txt` 一致。
  - 与 `tmp/pre-T10-release` 旧版对照：`--d3d11-hdr-output-check`（32 键）、`--opengl-output-color-check`（LUT，26 键）、
    `--opengl-output-color-icc-check`（21 键）、`--performance-log-check`（169 键）退出码、报告键序列一致，模式/决策/LUT/ICC/后端/结果等稳定值一致。
  - `tools/*.ps1` 引用的 83 个报告键：新版与旧版输出中缺失的集合完全相同（47 个，均为脚本自行汇总生成的
    `windows-vulkan-check.*` 键或前缀匹配，如 `d3d11-diagnostics.hdr_output`），T19 未影响工具脚本依赖的键。
- 结论：通过。

## T24 剩余部分：构建告警与目录级设置收敛（2026-12-04）

任务级别：标准任务（构建配置，行为不变）。依据计划文档 T24 节；C4702 已于 2026-12-03 完成（`e0bcc80`）。

- 修改前（`logs/T24b-*-before.txt`）：配置输出 1 条 `CMP0144` 开发警告（`find_package(quill)`）；Debug/Release 全量重建各 2 条
  C4244（`d3d11_video_renderer.cpp` HDR10 元数据 `MaxCLL/MaxFALL` 赋给 `UINT16`）；全局 `set(CMAKE_CXX_FLAGS ... /W4)`、
  `include_directories(SDL2/FFmpeg/Quill/生成目录)`、`link_directories(SDL2)` 作用于全部目标。
- 修改：
  1. `CMakeLists.txt`：`project()` 后设置 `CMP0144 NEW`。核实 `external/quill` 无 CMake 包配置，`find_package(quill)` 前后均失败并走
     头文件回退路径，策略不改变结果（配置仍输出 `Quill: enabled`）。
  2. SDL2/FFmpeg/Quill 的外部路径不再用目录级命令：SDL 头文件与库目录放入 `PLATFORM_EXTRA_INCLUDE_DIRS`/新变量 `PLATFORM_EXTRA_LINK_DIRS`，
     Quill 设置 `QUILL_INCLUDE_DIRS`，均经 `mvp_core` 的 `target_include_directories`/`target_link_directories(PUBLIC)` 传递；
     删除顶层 `include_directories(...)` 块。`sample_logger_plugin` 不链接 `mvp_core`，其 PRIVATE 包含目录补齐原先经全局获得的
     生成目录与 FFmpeg/平台头文件目录（首次构建缺 FFmpeg 头报 C1083，补齐后通过）。
  3. 全局 `/W4` 改为在 `mvp_core`、`mvp_app`、`modern-video-player`、`sample_logger_plugin` 及 3 个测试目标上 `target_compile_options(... /W4)`。
  4. `src/render/d3d11_video_renderer.cpp`：`MaxCLL/MaxFALL` 按计划改为 `static_cast<UINT16>(std::min<unsigned int>(…, 0xFFFFu))`
     （超出 `UINT16` 时饱和而非截断；`<algorithm>` 已包含）。
- 目标设置对比（解析 22 个目标×配置的 vcxproj，`logs/T24b-targets-before/after.txt`）：包含目录、警告级别、编译选项全部一致；
  唯一差异是 `sample_logger_plugin` 不再带 SDL2 库目录（其本身不链接 SDL2，属去除多余项）。
- 加密处理：两文件在 `tmp/t24b/*.txt` 编辑后 Move-Item 落位，文件头非 `%TSD-Header-###%`。
- 验证：配置日志 `CMP0144` 0 次、`Quill: enabled`；Debug/Release 全量重建 0 错误、0 警告（C4244/C4702/CMP0144 均为 0）；
  `build.bat Debug` 退出码 0、0 警告；`build.bat Debug playlist` 成功且 `build-playlist-sdk/cmake/playlist/mvp_playlist.vcxproj`
  中 `ffmpeg/SDL2/quill` 0 处；CTest 两配置 8/8；回归 `logs/after-T24b-Debug.txt`/`-Release.txt` 一致。
- 未验证：Linux（`pkg_check_modules` 分支未改动，其 `PLATFORM_EXTRA_*` 仍经 `mvp_core` 传递）。
- 结论：通过。

## T20 解码器工厂描述表（2026-12-04）

任务级别：标准任务（行为不变重构，新增单元测试）。依据计划文档 T20 节。

- 修改前：`src/decoder/decoder_factory.cpp` 中 `probeCapabilities` 以 `switch (support.backend)` 填写各后端支持的编码，`backendName` 以另一个 `switch` 返回名称，两处各自维护后端清单。
- 先记录行为：新增 `tests/decoder_factory_tests.cpp`（CTest `core_decoder_order`，6 组断言），在**未修改**的工厂代码上编译运行，退出码 0，确认测试期望即现有行为：
  - Windows 能力 D3D11VA(硬解,100)+Software(10)：`h264` 偏好硬解 → `{D3D11VA, Software}`；不偏好 → `{Software}`；
  - `mpeg2video`（不在任何表中）→ `{Software}`（软件解码强制兜底）；`H264` 与 `h264` 结果相同；
  - 6 个后端名称与未知值 `Unknown`；6 个后端的编码表（含 CUDA 为空）。
- 修改：匿名命名空间新增 `DecoderBackendDescriptor{backend, name, codecs}` 与表 `kDecoderDescriptors`（内容与原 switch 逐项相同），`findDescriptor` 查表；`probeCapabilities` 用表填充 `supported_codecs`，`backendName` 查表、未找到返回 `Unknown`；`selectBackendOrder` 未改。
- 加密处理：源文件、测试与 CMakeLists 均在 `tmp/t20/*.txt` 编辑后 Move-Item 落位，文件头非 `%TSD-Header-###%`。
- 验证：Debug/Release 构建 0 错误 0 警告；CTest 两配置 9/9（含 `core_decoder_order`）；回归 `logs/after-T20-Debug.txt`/`-Release.txt` 一致；`--windows-backend-check` PASS/0；`--windows-backend-check`、`--capabilities`、`--renderer-fallback-check` 中与解码器相关的输出行，与 `tmp/pre-T10-release` 旧版逐行比对，除日志时间戳与线程号外内容一致。
- 结论：通过。

## T21 SDL 子系统初始化归属统一（2026-12-04）

任务级别：标准任务（资源生命周期调整，行为不变）。依据计划文档 T21 节；用户确认守卫按 SDL 引用计数实现。

- 修改前（代码证据）：`display.cpp`、`d3d11_video_renderer.cpp`、`opengl_video_renderer.cpp` 各自 `SDL_Init(VIDEO|AUDIO)`，关闭时无条件 `SDL_Quit()`（会连带关闭其他组件仍在使用的子系统）；`opengl` 诊断探测手工判断是否已初始化；只有 `vulkan_video_renderer.cpp` 记录并释放自己初始化的位；`AudioPlayer` 从不初始化音频子系统，依赖渲染器顺带初始化（`PlayerCore::open` 先建渲染器再建 `AudioPlayer`）。
- 与计划的偏差（用户确认）：计划要求按 vulkan 的“只初始化缺失位”逻辑逐字迁移。按该逻辑，`AudioPlayer` 在渲染器之后创建时什么也不拥有，“依赖渲染器顺带初始化”的问题仍在。SDL2 头文件 `SDL.h` 说明子系统初始化是引用计数的，故改为每个守卫调用一次 `SDL_InitSubSystem`、析构时调用一次 `SDL_QuitSubSystem`，各持有者互不影响。
- 修改：
  1. 新增 `include/platform/sdl_subsystem.h`、`src/platform/sdl_subsystem.cpp`（加入 `MVP_PLAYER_SOURCES`）：`SdlSubsystemGuard`，只可移动；`ok()`、`lastError()`；移动赋值先释放自身引用。
  2. `vulkan_video_renderer.cpp`：删除 `ensureSdlSubsystems/releaseSdlSubsystems`，`VulkanState` 改持有 `sdl_guard`（本机 Vulkan 未编译，未构建验证）。
  3. `display.cpp`、`d3d11_video_renderer.cpp`、`opengl_video_renderer.cpp`：`SDL_Init` 改为成员守卫；窗口创建失败与 `close()` 中的 `SDL_Quit()` 改为 `sdl_guard_ = {}`，位置均在 `SDL_DestroyWindow` 之后。
  4. `opengl` 诊断探测改为局部 `SdlSubsystemGuard probe_guard(SDL_INIT_VIDEO)`，探测窗口销毁后随作用域释放；原先“已初始化则不动 SDL”的分支变为临时多持一份引用、结束时归还（净计数不变）。
  5. `AudioPlayer`：新增 `sdl_audio_guard_`，打开设备前取得 `SDL_INIT_AUDIO` 引用；失败记 `[音频输出][初始化] SDL 音频子系统初始化失败…处理=继续纯视频播放`（Warning，策略名 `sdl-audio-subsystem-failed`）并返回未初始化报告，走原纯视频路径；打开设备失败、格式不支持与 `close()` 时释放。
  6. 全局检索：`src/` 中除 `sdl_subsystem.cpp` 外已无 `SDL_Init/SDL_Quit/SDL_InitSubSystem/SDL_QuitSubSystem/SDL_WasInit` 调用（仅剩一处错误信息字符串）；`main.cpp`/诊断/应用层原本即无此类调用。
- 未处理（计划第 5 章提到可顺带）：`display.cpp`、`audio_player.cpp` 中 `std::cerr/std::cout` 直出，未改，避免扩大范围。
- 加密处理：10 个文件在 `tmp/t21/*.txt` 编辑或以 txt 新建后 Move-Item 落位，文件头非 `%TSD-Header-###%`。
- 查阅：`CppQt_KnowledgeBase/10-所有权与生命周期/10-所有权与生命周期-MOC.md`、`智能指针的适用边界.md`——“我是最终清理者 → 自己写 RAII 类”，守卫为唯一所有者、禁止拷贝、可移动；无 Qt、无借用对象，相关条目不适用。
- 验证：
  - 重新配置 CMake；Debug/Release 构建 0 错误 0 警告；CTest 两配置 9/9；回归 `logs/after-T21-Debug.txt`/`-Release.txt` 一致。
  - 与 `tmp/pre-T10-release` 旧版对照（退出码与报告键序列）：`--renderer-fallback-check`（依次创建/销毁多个渲染器）PASS/0；`--close-reopen-serial-check` 默认、`MVP_RENDERER_BACKEND=software`、`=opengl` 均 PASS/0；`--opengl-diagnostics`、`--opengl-output-color-check` PASS/0；`--ui-interaction-check` FAIL/2，与基线及旧版一致（既有结果）。
  - `--performance-log-check` 在 D3D11 与 SoftwareSDL 下均 `audio_output_initialized=true`、`audio_init_strategy=sdl-open-ok`。
- 未验证：Vulkan 渲染器（本机未启用）；Linux。
- 结论：通过。

## T23 Demuxer 封装 AVFormatContext 访问（2026-12-04）

任务级别：标准任务（行为不变重构）。依据计划文档 T23 节：只做调用点盘点与最小封装，不删除 `getFormatContext()`。

- 调用点盘点（`getFormatContext()`，改前共 6 处）：
  - `src/core/player_core.cpp` `open()`：取 `fmt_ctx` 仅用于 `probeVideoCodecName(fmt_ctx, info)` → **已替换**为 `demuxer_->videoCodecName()`。
  - `src/core/player_core.cpp` `initDecoders()`：读取 `fmt_ctx->streams[...]` 的 `codecpar` 与 `time_base` → **已替换**：`codecpar` 改用 `demuxer_->codecParameters(index)`，`time_base` 改用 Demuxer 在 `detectStreams()` 中已从同一流复制的 `MediaInfo::video_time_base/audio_time_base`（核对 `src/demuxer.cpp` 赋值来源一致）。
  - `src/core/player_core.cpp` `open()` 中 `subtitle::ensureMediaAttachmentFontsRegistered(path, demuxer_->getFormatContext())`：**未替换**——需要整个 `AVFormatContext` 遍历附件流，两个新查询无法覆盖。
  - `src/diagnostics/software_decode_checks.cpp`（1 处）、`src/diagnostics/subtitle_checks.cpp`（2 处）：**未替换**——计划第 2 步只要求替换 `player_core.cpp`；诊断代码直接遍历流与附件。
- 修改：
  1. `include/demuxer.h`/`src/demuxer.cpp`：新增 `std::string videoCodecName() const`（逐字复制原 `probeVideoCodecName` 逻辑）与 `const AVCodecParameters* codecParameters(int stream_index) const`（越界返回 nullptr；头文件一行注释写明仅在 Demuxer 打开期间有效），两者均在 `mutex_` 内读取；`mutex_` 改为 `mutable`。
  2. `src/core/player_core.cpp`：删除匿名命名空间中的 `probeVideoCodecName`；`open()`、`initDecoders()` 按上表改用新接口；`initDecoders` 中查不到参数时与原“找不到解码器”同样返回 false。
- 说明：`codecParameters` 返回的指针离开锁后仍被读取，安全前提与原代码相同（`initDecoders` 在 `open()` 中、demux 线程启动前执行，且 Demuxer 在 PlayerCore 打开期间不关闭）；本任务只收拢读取入口，不改变该前提。
- 加密处理：三个文件在 `tmp/t23/*.txt` 编辑后 Move-Item 落位，文件头非 `%TSD-Header-###%`。
- 验证：
  - Debug/Release 构建 0 错误 0 警告；CTest 两配置 9/9；回归 `logs/after-T23-Debug.txt`/`-Release.txt` 一致。
  - 17 样本格式回归：`tools/run_all_checks.ps1 -ExecutablePath build-vs2022-x64/Release/...` 退出码 0，报告 `logs/T23-format-regression.txt` 17/17 PASS。
  - 17 个样本逐个以 `--performance-log-check`（1.5 秒播放）新旧版对照：打开、解码后端（D3D11VA 14 个、Software 3 个：mpeg2video 与两个 AV1）、渲染后端、音频初始化、结果全部一致。
- 结论：通过。

## T22 视频解码会话拆分第一步：FFmpeg 资源 RAII（2026-12-04）

任务级别：标准任务（行为不变重构）。依据计划文档 `docs/plans/NEXT_OPTIMIZATION_FOR_GPT_2026-11-11_DETAILED.md` 第 543 行起；按计划不建 `VideoDecoderSession` 类。

- 前置查阅（编辑器读文件通道）：`C:/Users/PVT01/Desktop/ai-agents/ai守则/CppQt_KnowledgeBase/90-AI上下文包/AI编码指令.md`、`10-所有权与生命周期/借用悬挂的三道防线.md`、`10-所有权与生命周期/智能指针的适用边界.md`。采用：唯一所有者用 `unique_ptr`+自定义删除器（比手写 RAII 更简洁且自带移动语义）；借用指针（`.get()`）只在调用期间使用，不得逃逸作用域。
- 修改：
  1. 新增 `include/core/video_decoder_resources.h`（仅前置声明 FFmpeg 类型，定义 4 个删除器及 `CodecContextPtr/BufferRefPtr/SwsContextPtr/SwrContextPtr`）与 `src/core/video_decoder_resources.cpp`（删除器分别调用 `avcodec_free_context`、`av_buffer_unref`、`sws_freeContext`、`swr_free`）；`CMakeLists.txt` 的 `MVP_PLAYER_SOURCES` 加入该 cpp。
  2. `include/core/player_core.h`：`video_codec_ctx_`/`audio_codec_ctx_` → `CodecContextPtr`，`video_hw_device_ctx_` → `BufferRefPtr`，`video_sws_ctx_` → `SwsContextPtr`，`audio_swr_ctx_` → `SwrContextPtr`。
  3. `src/core/player_core.cpp`：手写释放（`avcodec_free_context`+置空、`av_buffer_unref(&成员)`、`sws_freeContext`+置空、`swr_free`+置空）改为 `.reset()`；`avcodec_alloc_context3`、`sws_getContext`、`create_result.device_context`、旧 API `swr_alloc_set_opts` 的结果改为 `.reset(...)` 接管；传给 FFmpeg/内部函数处改 `.get()`；`swr_alloc_set_opts2` 需要二级指针，改为局部 `SwrContext* swr_raw` 调用后立即 `audio_swr_ctx_.reset(swr_raw)`（失败分支仍由 `releaseAudioResampler()` 释放，与原逻辑一致）。
  4. 未改：`->` 访问与判空；`av_buffer_unref(&video_codec_ctx_->hw_device_ctx)`（codec 上下文自身字段）；`selectVideoPixelFormat` 中的 `!self->video_hw_device_ctx_`。
- 锁与释放顺序：`releaseDecoders()` 仍在 `scoped_lock(video_codec_mutex_, audio_codec_mutex_)` 内按原顺序 scaler → resampler → hw device → video codec → audio codec 逐个 `.reset()`；seek 处 `avcodec_flush_buffers` 仍在原锁内。`~PlayerCore()` 调用 `close()` → `releaseDecoders()` 显式释放，成员析构时已为空，析构顺序不影响行为。
- 反模式速查表自检（`50-反模式清单/50-反模式速查表.md`）：1 布尔陷阱——未新增 bool 参数；2 标量参数爆炸——未新增接口；3 继承 QThread——不适用（无 Qt）；4 借用逃逸——`.get()` 仅作调用实参，`hw_device_ctx` 通过 `av_buffer_ref` 新建引用而非借用，通过；5 对象树+智能指针双管——不适用（无 QObject）；FFmpeg 对象只由 unique_ptr 一处管理，原手写释放已全部删除，通过；6 Pimpl 析构——不适用（删除器在 .cpp 定义，头文件仅需不完整类型）；7 shared_ptr 滥用——未使用；8 指针表示无值——未新增；9 deleteLater——不适用；10 volatile——未使用。
- 日志：行为不变重构，未新增或修改日志（原有解码器打开/回退日志保留）。
- 边界：硬解设备创建失败、`av_buffer_ref` 失败、`swr_alloc_set_opts2`/`swr_init` 失败、重复打开解码器（先 reset 再分配）、关闭时成员已空均保持原处理；Linux/旧 FFmpeg 的 `swr_alloc_set_opts` 分支本机未编译（FFmpeg 8 走新 API），标注待验证。
- 加密处理：5 个文件在 `tmp/t22/*.txt` 编辑（BOM+LF 与原文件一致）后 Move-Item 落位，落位后文件头均非 `%TSD-Header-###%`，哈希与副本一致。
- 验证：
  - Debug/Release 构建退出码 0，`warning (C|LNK)` 0、` error ` 0（`logs/t22-build-*.txt`）；CTest 两配置 9/9。
  - 回归 `logs/after-T22-Debug.txt`/`-Release.txt` 与基线比对均 `SIGNATURE IDENTICAL`。
  - Release：`--frame-step-check`、`--screenshot-check`、`--forced-failsession-check ... 2200` 退出 0 且 PASS；`MVP_RENDERER_BACKEND=software` 下 `--screenshot-check`、`--seek-burst-serial-check ... 6` 退出 0 且 PASS（`logs/t22-accept-*.txt`）。
  - 17 样本：`tools/run_all_checks.ps1` 退出 0，`logs/t22-all-checks.txt` 17 行全部 PASS。
- 结论：通过。

## T25 异步控制邮箱原型（2026-12-04）

任务级别：标准任务（独立原型，不接入播放流程）。依据计划文档第 4 章 T25；未修改 `PlayerCore`/`VideoPlayer`/`IVideoRenderer` 任何声明。**交付后停止，等待用户确认接入方案。**

- 前置查阅（编辑器读文件通道，`C:/Users/PVT01/Desktop/ai-agents/ai守则/LLFC-Concurrency/`）：`90-AI检索入口.md`、`06-条件变量与线程安全队列.md`、`09-Actor与CSP.md`、`26-线程池原理和实现.md`、`28-中断线程.md`。采用条款：
  - 06：等待必须带谓词（`wait_for(lock, timeout, [closed_ || !queue_.empty()])`），不得“收到通知就取队头”；等待、读取、出队在同一接口内完成，避免“先判空再取”的组合竞争。笔记指出原示例无关闭/超时/容量，本原型按计划接口自行补齐，不属于知识库结论。
  - 09：有界通道由队列+锁+条件变量+容量+关闭状态组成；关闭是在状态保护下记录并唤醒等待方，不等于销毁对象。本原型发送侧不阻塞（满即拒绝），故只有一个 `not_empty_` 条件变量。
  - 26：停止请求与“已提交任务全部完成”是两件事——`close()` 返回未执行命令，由调用方回执 `Cancelled`，不静默丢弃。
  - 28：只设标志不唤醒会让挂起线程无法重新检查；`close()` 先在锁内置 `closed_`，再 `notify_all()`。请求中断不等于线程已退出，测试中等待线程用 `join()` 回收，未使用 detach。
  - 知识库为参考资料，以上不代表并发正确性已被形式化证明；证据见下方测试。
- 新增文件：
  1. `include/core/control_mailbox.h`：计划固定的枚举、`ControlCommand`/`ControlResult` 与 `ControlMailbox` 接口；另加 `controlCommandTypeName()` 供日志使用；`ControlMailbox` 禁止复制。
  2. `src/core/control_mailbox.cpp`：
     - `submit`：锁内依次判断已关闭 → `RejectedClosed`；`session_id < current` → `RejectedStaleSession`；`size >= capacity` → `RejectedFull`；`Close` 类型 `push_front`，其余 `push_back`；解锁后 `notify_one`。容量为 0 时按 1 处理。
     - `waitPop`：谓词超时等待；超时返回 false；关闭且空返回 false；否则取队首。
     - `close`：锁内置关闭，按队列顺序收集非 `Close` 命令并清空队列，解锁后 `notify_all`。重复调用返回空列表。
  3. `tests/control_mailbox_tests.cpp`：6 个必测用例（容量满拒绝、关闭后拒绝、旧会话拒绝、Close 插队、close 唤醒阻塞中的 waitPop（等待 10 秒上限、独立线程、`join` 回收、断言被唤醒且耗时 < 5 秒）、close 返回剩余命令按入队顺序且不含 Close）。
  4. `CMakeLists.txt`：`MVP_PLAYER_SOURCES` 加入 `src/core/control_mailbox.cpp`；新增 `mvp_control_mailbox_tests` 与 CTest `core_control_mailbox`（TIMEOUT 30）。
- 日志：拒绝提交记 Warning（含 CommandId、类型、会话/容量、原因），关闭记 Info（未执行命令数）；接受与取出属高频路径不记日志；全部在解锁后输出。
- 边界：已覆盖——容量满、关闭后提交/取出、旧会话、Close 优先、阻塞等待中关闭、剩余命令顺序。未覆盖（待接入设计确认）——多个 Close 之间的顺序（后提交的在前）、队列已满时 Close 同样被拒绝、`ControlResult` 回执通道、多消费者。工业视觉相关边界（图像/ROI/设备）不适用。
- 加密处理：3 个新文件在 `tmp/t25/*.txt` 编写，经二次中转统一为 `include/src` BOM+LF、`tests` 无 BOM+LF 后 Move-Item 落位，文件头均非 `%TSD-Header-###%`。
- 验证：
  - CMake 重新配置退出 0；Debug/Release 构建退出 0、`warning (C|LNK)` 0、` error ` 0（`logs/t25-build-*.txt`）。
  - CTest 两配置 10/10（新增 `core_control_mailbox` 通过）；Release 下 `--repeat until-fail:50` 全部通过；直接运行输出“用例数=6”，退出 0。
  - 回归 `logs/after-T25-Release.txt` 与基线 `SIGNATURE IDENTICAL`；`git grep` 确认 `src/`、`include/` 中除自身外无引用，未接入播放流程。
- 结论：原型通过；接入方案待用户确认。

### T25 用户确认与修订（2026-12-04）

- 用户答复：① 队列满时 Close 要有保留位；② 多个 Close 后提交者在前可以接受；③ 邮箱接在 `VideoPlayer`。
- 修订（仅 `src/core/control_mailbox.cpp`、`tests/control_mailbox_tests.cpp`）：Close 的容量上限为 `capacity + 1`，普通命令仍为 `capacity`；保留位已被 Close 占用时再提交 Close 返回 `RejectedFull`。新增用例 `testCloseUsesReservedSlot`、`testMultipleCloseLastFirst`（共 8 个）。
- 验证：Debug/Release 构建 0 警告 0 错误（`logs/t25b-build-*.txt`）；CTest 两配置 10/10；`core_control_mailbox` 重复 50 次通过；直接运行退出 0。

### T25 接入 VideoPlayer 方案（待用户审核，未实施）

- 目标：`VideoPlayer` 提供异步控制入口，任意线程可提交命令；命令在调用 `pumpEvents()` 的线程上按序执行，并产生 `ControlResult` 回执。
- 输入：`submitOpen(path)`、`submitPlay()`、`submitPause()`、`submitSeek(seconds)`、`submitStop()`、`submitClose()`，返回 `ControlSubmitResult` 与分配的 `command_id`。
- 输出：`std::vector<ControlResult> consumeControlResults()`（轮询取回执，内部用独立互斥量保护）。
- 处理流程：
  1. `VideoPlayer` 持有 `ControlMailbox`（容量 32）、`std::atomic<uint64_t>` 命令号与会话号。
  2. 提交：`Open` 使用“当前会话+1”，其余命令使用当前会话；邮箱按既有规则拒绝时立即写入 `Rejected` 回执。
  3. 执行：`pumpEvents()` 先调用原 `core_player_->pumpEvents()`，再以 0 超时循环 `waitPop` 取完当前命令并调用现有同步 `open/play/pause/seek/stop/close`；`Open` 成功后 `setCurrentSession(新会话)`，失败回执 `Failed`。
  4. `~VideoPlayer()`：先 `mailbox.close()`，剩余命令记为 `Cancelled` 并写日志，再执行原 `close()`。`VideoPlayer::close()`（单个媒体关闭）不关闭邮箱。
- 选择在 `pumpEvents()` 线程执行的原因：SDL 窗口/渲染器创建在 `open()` 内，须与事件泵在同一线程；不新增工作线程，避免跨线程调用 `PlayerCore`。
- 验收：新增 CTest 或诊断检查覆盖“提交→pump→回执 Completed”“旧会话命令被拒”“析构时剩余命令 Cancelled”；既有 CTest、回归签名、17 样本保持不变。
- 不在范围内：不改 `PlayerCore`/`IVideoRenderer` 声明；不改现有同步 API 与 `playback_application.cpp` 播放循环；不删除同步 API。
- 待确认项：
  1. 同步 API 与异步 API 并存（诊断代码 100+ 处使用同步 API）是否认可？
  2. 回执用轮询 `consumeControlResults()` 还是注册回调？
  3. 命令在 `pumpEvents()` 线程执行是否认可？
  4. 本步是否只加 API 与测试，不改应用主循环？

### T25 接入 VideoPlayer 实施（2026-12-04）

- 用户确认：① 同步/异步 API 并存；② 回执用轮询；③ 命令在 `pumpEvents()` 线程执行；④ 只加 API 与测试，不改应用主循环。
- 修改：
  1. `include/video_player.h`：新增 `ControlSubmission{result, command_id}`；公开 `submitOpen/Play/Pause/Seek/Stop/Close`、`consumeControlResults()`、`controlSessionId()`、`shutdownControl()`；私有成员 `ControlMailbox control_mailbox_{32}`、命令号/已分配会话/活动会话三个原子量、回执列表及其互斥量。未改动任何既有声明。
  2. `src/video_player.cpp`：
     - `pumpEvents()`：在原 `core_player_->pumpEvents()` 后调用 `drainControlCommands()`，以 0 超时取完当前命令逐条执行。无命令时只多一次加锁判空。
     - 提交：`Open` 分配“已分配会话+1”，其余命令使用最近分配的会话；邮箱拒绝时立即写 `Rejected` 回执（`error_code` 为 `ControlSubmitResult` 数值）。
     - 执行：非 Open 命令在无活动会话（未打开、打开失败、已 Close）或会话与活动会话不一致时回执 `Rejected`；Open 先 `setCurrentSession`（使更早会话的命令在提交时即被拒），成功设为活动会话，失败回执 `Failed` 并清空活动会话；Close 执行 `close()` 后清空活动会话；其余命令调用原同步方法并回执 `Completed`。
     - `~VideoPlayer()`：先 `shutdownControl()`（剩余命令回执 `Cancelled`，Warning 日志记录数量），再原 `close()`。
  3. 新增 `tests/video_player_control_tests.cpp` 与 CTest `player_async_control`（参数 `juren-30s.mp4`，TIMEOUT 60），5 个用例：未打开时 Play 被拒；Open→Play→Seek(5s)→Pause 全部完成、位置到达 ≥4s、暂停态、Close 后同会话 Play 被拒；打开不存在文件回执 Failed 且后续 Play 被拒；`shutdownControl` 后剩余命令 Cancelled、新提交 RejectedClosed；另一线程提交（`join` 回收）、主线程 pump 执行。
- 日志：执行完成记 Info（CommandId、类型、会话、耗时），拒绝/失败记 Warning（含当前会话与原因），关闭取消记 Warning（数量）。
- 边界：已覆盖——未打开、打开失败、旧会话、关闭后提交、析构时剩余命令、跨线程提交。未覆盖——邮箱满（由 `core_control_mailbox` 覆盖）、同一 pump 中 Open 耗时长导致后续命令延迟（同步执行，属预期）。
- 过程记录：首次 Release 运行 `player_async_control` 失败——测试在 Seek 后立即 Pause，位置缓存尚未被播放回调刷新（实际=0.128）。属测试时序假设错误，改为 Seek 后继续 pump 直到位置 ≥4s（上限 3 秒）再 Pause；实现未改。
- 加密处理：3 个文件经 `tmp/t25c/*.txt` 编辑后 Move-Item 落位（`include`/`src` BOM+LF、`tests` 无 BOM+LF），文件头均非 `%TSD-Header-###%`。
- 验证：
  - Debug/Release 构建 0 警告 0 错误（`logs/t25c-build-*.txt`）；CTest 两配置 11/11；`player_async_control` Release 重复 10 次通过。
  - 回归 `logs/after-T25c-Debug.txt`/`-Release.txt` 均 `SIGNATURE IDENTICAL`；17 样本 `run_all_checks.ps1` 退出 0，17/17 PASS。
  - Release `--frame-step-check`、`--screenshot-check`、`--seek-burst-serial-check ... 6` 退出 0 且 PASS（`logs/t25c-accept-*.txt`）。`--playlist-flow-check` 以 3 项调用退出 2 为参数不足（需 ≥5 项，旧版同样退出 2），5 项版本由 CTest `player_playlist_flow` 覆盖并通过。
- 结论：通过。应用主循环未使用异步 API，现有播放行为不变。

## T26 硬解设备借用视图设计（2026-12-04）

任务级别：标准任务（只交声明与设计，不改调用点）。依据计划文档第 4 章 T26；未修改 `PlayerCore`/`VideoPlayer`/`IVideoRenderer` 任何声明。**交付后停止，等待用户确认接入。**

- 前置查阅（编辑器读文件通道，`C:/Users/PVT01/Desktop/ai-agents/ai守则/Architecture-Design/`）：`90-AI检索入口.md`、`10-架构设计与模式使用规则.md`（第 1–4 节、决策记录模板）、`20-按变化场景选择模式.md`（“外部接口存在差异：适配器”）、`30-反模式与审查清单.md`（“SDK 类型和厂商分支遍布核心”“接口一致但返回含义不同”、必答四项）。C++ 借用规则沿用 T22 已读 `CppQt_KnowledgeBase/10-所有权与生命周期/借用悬挂的三道防线.md`。
- 交付：`include/render/native_device_view.h`（按计划原文：`NativeDeviceKind { None, D3D11 }`、`NativeDeviceView { kind, handle }`，handle 注释写明借用期限）。当前无任何文件包含它。

### 代码事实（修改前）

| 位置 | 事实 |
| --- | --- |
| `include/render/video_renderer.h` `IVideoRenderer::nativeDeviceHandle()` | 虚函数，默认返回 `nullptr`，返回类型 `void*`，不携带设备类型 |
| `src/render/d3d11_video_renderer.cpp` `Impl::nativeDeviceHandle()` | 返回 `device_.Get()`（呈现用 `ID3D11Device`）；`Impl::close()` 中 `device_.Reset()` |
| `src/render/opengl_video_renderer.cpp` `Impl::nativeDeviceHandle()` | Windows 返回 `native_d3d_device_.Get()`，其余平台 `nullptr`。该设备由 `initializeNativeInterop()`（`init` 末尾调用）中的 `createNativeD3DDevice()` 单独创建，用于 `WGL_NV_DX_interop`；诊断不允许或 WGL 入口缺失时不创建，返回 `nullptr`；`destroyGlResources()` → `destroyNativeInterop()` 时 `Reset` |
| 其他渲染器（Software SDL、Vulkan、DisplayCopy） | 未覆盖，返回默认 `nullptr` |
| `src/core/player_core.cpp` `tryConfigureHardwareDecode()` | **唯一调用点**：仅 `backend == D3D11VA` 时取 `video_renderer_->nativeDeviceHandle()`，放入 `HardwareDeviceCreateRequest::native_device_handle` |
| `src/platform/hw_device_factory.cpp` `createHardwareDeviceContext()` | Windows 且 D3D11VA 且句柄非空时 `static_cast<ID3D11Device*>`、`AddRef()` 后写入 `AVD3D11VADeviceContext::device`，detail=`shared-renderer-device`；否则 `av_hwdevice_ctx_create` 自建设备，detail=`ffmpeg-managed-device`。**不校验句柄实际类型** |
| 调用顺序 | `PlayerCore::open()`：渲染器 `init` 成功 → 音频 → `initDecoders()` → `tryConfigureHardwareDecode()`；关闭：`applySessionReleaseSideEffects()` 先 `video_renderer_->close()`，再 `releaseDecoders()`，再 `video_renderer_.reset()` |
| 设备丢失 | `src/` 中无 `DXGI_ERROR_DEVICE_REMOVED`/`GetDeviceRemovedReason` 处理；仅 `display.cpp` 对 SDL 渲染器处理 `SDL_RENDER_DEVICE_RESET` |

### 设计说明（回答计划四问）

1. **调用点如何改为 `nativeDeviceView()`**：`IVideoRenderer` 新增 `virtual NativeDeviceView nativeDeviceView() const { return {}; }`；D3D11 渲染器返回 `{D3D11, device_.Get()}`，OpenGL 渲染器在 interop 设备存在时返回 `{D3D11, native_d3d_device_.Get()}`，否则 `{}`。`tryConfigureHardwareDecode()` 改为取 view，并把整个 view（而非 `void*`）放进 `HardwareDeviceCreateRequest`（字段 `native_device_handle` 改为 `render::NativeDeviceView native_device`）。删除 `nativeDeviceHandle()`，不保留双接口（AGENTS 第 6 节第 3–5 条）。依赖方向：`platform/hw_device_factory.h` 需包含 `render/native_device_view.h`——该头只含枚举与 POD，无 render 实现依赖，不形成环；若希望 platform 不依赖 render 命名空间，可把头放到 `platform/`，此项列为待确认。
2. **`HwDeviceFactory` 按 `kind` 校验**：`backend == D3D11VA` 时：`kind == D3D11 && handle` → 共享设备（现路径）；`kind == None` → 自建设备（现路径，detail 增加 `no-renderer-device`）；`kind` 为其他值 → 不 cast，返回 false，detail=`native-device-kind-mismatch`，由调用方回退软解并写 Warning。非 D3D11VA 后端忽略 view。这样 `static_cast` 前有类型证据，消除“`void*` 被当成错误类型”的风险。
3. **OpenGL 渲染器返回什么、是否与 D3D11VA 共享**：返回自建的 interop 用 `ID3D11Device`（非 GL 上下文本身）。interop 可用时该设备经 `AddRef` 与 D3D11VA 共享，解码输出的 `AV_PIX_FMT_D3D11` 纹理在同一设备上由 `WGL_NV_DX_interop` 转给 GL；interop 不可用时返回空，D3D11VA 走 FFmpeg 自建设备，帧经拷回走软件上传路径。新设计保持此行为，只是把“空/非空”显式化为 `kind`。
4. **设备丢失与关闭顺序**：
   - 生命周期：`HwDeviceFactory` 对共享设备 `AddRef`，FFmpeg 设备上下文持有独立引用，故渲染器 `close()` 先 `Reset` 自身引用不会使解码器持有的 COM 对象悬空；真正释放发生在 `releaseDecoders()` 释放 `video_hw_device_ctx_`/codec 上下文之后。现顺序（渲染器 close → 解码器释放）在引用计数上安全，但在语义上解码器可能在渲染器已关闭后仍向该设备提交工作——当前三条释放路径均先停线程：`close()` 先 `stop()` 再 `applySessionReleaseSideEffects`；延迟失败路径先 `applyStopCompletionSideEffects`（`stopDemuxThread`、`scheduler_.stop`、`stopAudioConsumer`）再释放；`open()` 失败路径中解码线程尚未启动。接入时需再次复核。
   - 借用期限：view 只在 `tryConfigureHardwareDecode()` 调用期间使用，不保存；长期持有依靠 `AddRef` 的所有权转移而非 view 本身，符合“借用指针不得逃逸作用域”。
   - 设备丢失：当前代码无处理，本设计不新增。建议后续任务：渲染器在 `Present`/`Draw` 返回 `DXGI_ERROR_DEVICE_REMOVED/RESET` 时置会话失败并记录 `GetDeviceRemovedReason`，由 PlayerCore 走现有 fail-session 路径整体重建（渲染器与解码器同时重建，因共享设备不可单独恢复）。列为“不在本任务范围”。

### 方案比较与选择

- 直接实现（保持 `void*`，在注释里约定类型）：零成本，但无法在 factory 校验，新增 Vulkan/D3D12 设备时错误 cast 不可见。
- 类型化视图（本方案）：多一个枚举与 POD，`HwDeviceFactory` 可做失败可见的校验；属“外部接口存在差异：适配器”场景的轻量做法，不引入新类层次。
- 强类型重载（`ID3D11Device*` 直接出现在接口）：会让 `IVideoRenderer` 公共头依赖 `d3d11.h`，违反“SDK 类型遍布核心”审查项，不采用。
- 结论：采用类型化视图；不引入设计模式类，只是带标签的借用值。

### 必答四项（文档审查层次）

| 检查项 | 状态 | 证据或理由 | 遗留风险 |
| --- | --- | --- | --- |
| 扩展局部性 | 通过（文档审查） | 新增 Vulkan 设备共享只需：枚举加值、对应渲染器返回 view、factory 加分支 | 未实施 |
| 测试隔离 | 未验证 | 接入后可为 factory 增加 `kind` 不匹配的单元测试（不需真实设备） | 共享成功路径仍需真实 D3D11 |
| 契约一致性 | 未验证 | `{}` 表示“无可共享设备”，两渲染器语义一致 | 接入时需对照现有 4 种渲染器回归 |
| 故障定位 | 通过（文档审查） | 新 detail `native-device-kind-mismatch`/`no-renderer-device` 进入现有 Warning/Info 日志 | — |

- 验证：`cl /std:c++17 /W4 /WX /utf-8` 单独编译仅包含该头的临时源文件并运行，退出 0（`tmp/t26/check.cpp`）；未改任何构建文件或调用点，故未重跑全量构建与回归。
- 加密处理：头文件经 `tmp/t26/native_device_view.h.txt`（无 BOM、LF，与 `include/render/` 一致）Move-Item 落位，文件头非 `%TSD-Header-###%`。
- 待确认项：① 是否按上述设计接入（删除 `nativeDeviceHandle()`、改 `HardwareDeviceCreateRequest` 字段）；② 头文件留在 `render/` 还是移到 `platform/`；③ 设备丢失处理是否另立任务。
- 结论：设计交付；接入待用户确认。

### T26 接入实施（2026-12-04）

- 用户确认：① 按设计接入；② 头文件留在 `render/`；③ 设备丢失处理另立任务（见下方“新增任务 T28”）；④ 网络恢复后推送。
- 修改：
  1. `include/render/video_renderer.h`：包含 `render/native_device_view.h`；`virtual void* nativeDeviceHandle() const` 替换为 `virtual NativeDeviceView nativeDeviceView() const { return {}; }`。
  2. `include/render/d3d11_video_renderer.h`、`src/render/d3d11_video_renderer.cpp`：`device_` 非空时返回 `{D3D11, device_.Get()}`，否则 `{}`。
  3. `include/render/opengl_video_renderer.h`、`src/render/opengl_video_renderer.cpp`：Windows 下 `native_d3d_device_` 非空时返回 `{D3D11, native_d3d_device_.Get()}`，否则（含非 Windows）`{}`。
  4. `include/platform/hw_device_factory.h`：`HardwareDeviceCreateRequest::native_device_handle` 替换为 `render::NativeDeviceView native_device{}`。
  5. `src/platform/hw_device_factory.cpp`：D3D11VA 且 `kind != None` 时，`kind != D3D11` 或句柄为空 → 返回 false，detail=`native-device-kind-mismatch`（平台无关，先于 `#if _WIN32`）；`kind == D3D11` → 原共享设备路径；`kind == None` → 原自建路径，D3D11VA 时 detail 改为 `ffmpeg-managed-device;no-renderer-device`，其余后端不变。`probeRuntimeAvailability` 传 `{}`。
  6. `src/core/player_core.cpp` `tryConfigureHardwareDecode()`：D3D11VA 且有渲染器时取 `nativeDeviceView()` 传入请求；失败分支沿用原 Warning（含 detail）并回退软解。
  7. `tests/decoder_factory_tests.cpp`：新增用例——D3D11 视图句柄为空、未知 `kind` 两种情况均返回 false 且 detail=`native-device-kind-mismatch`（不需要真实设备）。
- 删除的旧逻辑：`nativeDeviceHandle()`（接口与两处实现）及 `native_device_handle` 字段；不保留兼容。`git grep` 确认 `src/include/tests` 无残留。`docs/modern-video-player-analysis/render/*.md` 与旧计划文档中仍有旧名，属历史分析文档，本次不改。
- 日志：沿用 `PlayerCore` 原有 “Failed to create ... device context, fallback to software decode: <detail>” Warning 与 “hardware device context prepared: mode=<detail>” Info；新增 detail 值使失败原因可检索。`git grep` 确认 `tools/`、`tests/`、`src/diagnostics/` 不解析 `ffmpeg-managed-device` 字符串，detail 变化不影响检查脚本。
- 边界：已覆盖——渲染器无设备（软件渲染器、OpenGL interop 未启用）、视图句柄为空、未知设备类型、非 D3D11VA 后端忽略视图。不适用——工业视觉图像/ROI/设备信号。未覆盖——设备丢失（T28）。
- 加密处理：9 个文件经 `tmp/t26b/*.txt` 编辑，落位前校验 BOM 与原文件一致且无 CRLF，落位后文件头均非 `%TSD-Header-###%`。
- 验证：
  - Debug/Release 构建 0 警告 0 错误（`logs/t26b-build-*.txt`）；CTest 两配置 11/11（`core_decoder_order` 含新用例）。
  - 新旧对照（`--performance-log-check juren-30s.mp4`，`MVP_RENDERER_BACKEND` 分别设置）：D3D11 新/旧均 `shared-renderer-device`；OpenGL 新/旧均 `shared-renderer-device`；SoftwareSDL 旧 `ffmpeg-managed-device`、新 `ffmpeg-managed-device;no-renderer-device`（仅 detail 文本差异，路径一致）；全部退出 0。
  - 回归 `logs/after-T26b-Debug.txt`/`-Release.txt` 均 `SIGNATURE IDENTICAL`；17 样本退出 0，17/17 PASS；`--frame-step-check`、`--screenshot-check` PASS。
- 架构审查四项更新：扩展局部性——通过（新增设备类型只需枚举、渲染器实现、factory 分支）；测试隔离——通过（kind 不匹配由单元测试覆盖，无需设备）；契约一致性——通过（两渲染器“无设备返回 `{}`”一致，三渲染器新旧对照一致）；故障定位——通过（detail 进入现有日志）。
- 结论：通过。

### 新增任务 T28：渲染/硬解共享设备丢失处理（仅登记，未实施）

- 来源：T26 设计第 4 问，用户确认另立任务。
- 现状证据：`src/` 中无 `DXGI_ERROR_DEVICE_REMOVED`/`DXGI_ERROR_DEVICE_RESET`/`GetDeviceRemovedReason` 处理；`display.cpp` 仅对 SDL 渲染器处理 `SDL_RENDER_DEVICE_RESET`。
- 待定方向：D3D11 渲染器 `Present`/绘制返回设备移除时记录 `GetDeviceRemovedReason`，经现有 fail-session 路径让 PlayerCore 同时重建渲染器与解码器；OpenGL interop 设备同理。需先确定复现手段（如 `dxcap -forcetdr` 或驱动重置）后再提交方案审核。

### T28 第一档方案：设备丢失失败可见（2026-12-07，待用户审核，未实施）

- 用户选择：第一档——检测、记录原因、走现有 fail-session 关闭播放；不自动恢复。
- 代码事实：
  - 唯一 `Present` 调用：`src/render/d3d11_video_renderer.cpp` `Impl::renderLocked()`（约 4721 行），失败只 `present_failures_++` 并返回 false；`renderLocked()` 的 4 个调用者（`present()`、`clear()`、`redrawIfPaused()` 等）都丢弃返回值。
  - `PlayerCore::renderFrame()`（约 8123 行）调用 `video_renderer_->renderFrame(frame); video_renderer_->present();`，`present()` 为 `void`，无法得知失败。
  - 现有 fail-session：`handleRuntimeFailure(code, message, reason, FailureRecoveryPolicy::FailSession)` → 下一次 pump 的 `serviceDeferredStop` 释放会话、`SessionState::Failed`、`emitError`；`VideoPlayer::hasFailed()`/`lastErrorMessage()` 与 SDK `MVP_STATE_FAILED`/`last_error` 已接在 `emitError` 上（T27）。
  - 现有注入先例：`MVP_FORCE_FAIL_SESSION_ON_VIDEO_DECODE` 环境变量 + `--forced-failsession-check`。
- 方案：
  1. `IVideoRenderer` 新增 `virtual bool deviceLost(std::string* detail) const { return false; }`（默认不丢失；不改 `present()` 签名，避免改 5 个渲染器）。
  2. D3D11 渲染器：`renderLocked()` 中 `Present` 返回 `DXGI_ERROR_DEVICE_REMOVED`/`DXGI_ERROR_DEVICE_RESET`，或 `device_->GetDeviceRemovedReason()` 非 `S_OK` 时，置 `device_lost_` 原子标记并保存 `hr` 与 `GetDeviceRemovedReason()`；首次 Error 日志 `[D3D11渲染][设备丢失] Present失败；hr=0x...；removed_reason=0x...`；之后跳过绘制直接返回，避免对失效设备反复调用。`deviceLost()` 返回该标记与文本。`close()` 清除标记。
  3. OpenGL 渲染器：interop 路径已有 `disableNativeInterop` 降级为拷回，且 GL 呈现不经 DXGI，本档**不改**；其共享的 D3D11 设备丢失时，解码侧 `avcodec_send_packet/receive_frame` 会失败，走现有解码失败处理（停播或 fail-session）——记为已知限制。
  4. `PlayerCore::renderFrame()`：`present()` 之后查询 `video_renderer_->deviceLost(&detail)`，为真时调用 `handleRuntimeFailure(ErrorCode::DisplayInitFailed, "显卡设备丢失：" + detail, "render device lost", FailSession)` 并返回 false；只触发一次（`handleRuntimeFailure` 内 `armDeferredFailSession` 已去重）。
  5. 测试注入：D3D11 渲染器读取环境变量 `MVP_FORCE_RENDER_DEVICE_LOST=1`，在第 N（=30）次 Present 后把结果视为 `DXGI_ERROR_DEVICE_REMOVED`（不真正破坏设备）；新增诊断 `--device-lost-check <media>`，模式同 `--forced-failsession-check`：期望 `runtime_failure_fail_sessions>=1`、播放停止、`VideoPlayer::hasFailed()` 为真、`lastErrorMessage()` 含“设备丢失”、非法状态转换为 0。并加入 CTest `player_device_lost`。
- 验收：Debug/Release 0 警告；新 CTest 通过；既有 CTest、回归签名、17 样本不变；（可选、需用户同意）真实 TDR：`dxcap -forcetdr` 时播放器停播、日志含 `removed_reason`、进程不崩溃。
- 不在范围内：自动重建与续播（第二档）、OpenGL/Vulkan/SDL 渲染器的设备丢失检测、SDL `SDL_RENDER_DEVICE_RESET` 现有处理。
- 待确认项：
  1. 新增 `IVideoRenderer::deviceLost()` 虚函数（新增，不改既有声明）是否认可？
  2. 测试注入环境变量与 `--device-lost-check` 诊断命令是否认可？
  3. 真实 TDR 验证是否在本机执行（会导致全屏闪黑数秒）？

### T28 第一档实施（2026-12-07）

- 用户确认：三项待确认均“可以”。
- 修改：
  1. `include/render/video_renderer.h`：新增 `virtual bool deviceLost(std::string* detail) const { return false; }`（只新增）。
  2. `include/render/d3d11_video_renderer.h`、`src/render/d3d11_video_renderer.cpp`：
     - `renderLocked()` 中 `Present` 返回 `DXGI_ERROR_DEVICE_REMOVED`/`DXGI_ERROR_DEVICE_RESET` 时，记录 `hr` 与 `GetDeviceRemovedReason()`，置 `device_lost_`，Error 日志 `[D3D11渲染][设备丢失]`；之后 `renderLocked()` 入口直接返回，不再向失效设备提交。
     - `deviceLost()` 返回标记与详情（详情在 `render_mutex_` 下读写）。`close()` 清除标记；`init()` 成功后读 `MVP_FORCE_RENDER_DEVICE_LOST`，启用时第 30 次 Present 后将结果视为 `DXGI_ERROR_DEVICE_REMOVED`（Warning 日志标明测试注入，不破坏真实设备）。
  3. `src/core/player_core.cpp` `renderFrame()`：`present()` 后查询 `deviceLost()`；为真且尚无挂起的失败会话时，Error 日志 `[播放核心][设备丢失]` 并 `handleRuntimeFailure(DisplayInitFailed, "render device lost: <详情>", "render device lost", FailSession)`；已挂起则直接返回，避免重复计数。
  4. `include/diagnostics/serial_checks.h`、`src/diagnostics/serial_checks.cpp`：新增 `runDeviceLostCheck()`——强制 `MVP_RENDERER_BACKEND=d3d11` 与注入变量，播放并 pump，期望：渲染器为 D3D11、已进入播放、`hasFailed()`、播放停止、`lastErrorMessage()` 含 `render device lost`、`runtime_failure_fail_sessions == 1`、非法状态转换为 0。
  5. `src/main.cpp`：新增 `--device-lost-check <media_file> [sample_ms]` 分发与用法行。
  6. `CMakeLists.txt`：`if(WIN32)` 下新增 CTest `player_device_lost`（匹配 `device-lost-check.result=PASS`）。
- 加密处理（含解密）：`include/diagnostics/serial_checks.h`、`src/diagnostics/serial_checks.cpp`、`src/main.cpp` 开工时磁盘为 `%TSD-Header-###%` 封装态（最后修改提交 `817495a`；`git hash-object` 与 `HEAD` blob 一致，说明内容未变、仅磁盘被封装）。按 AGENTS 第 12.5 节：密文备份至 `encrypted-originals/<原路径>`（复查头为 `%TSD`，目录已忽略）；明文由 `git cat-file -p <HEAD blob>` 取到 `tmp/t28/*.txt`，`git hash-object --no-filters` 与 HEAD 一致；编辑后连同其余 4 个文件经校验（BOM 与原文件一致、无 CRLF）Move-Item 落位，7 个文件落位后头均非 `%TSD-Header-###%`。

| 文件 | 解密前 | 解密后 |
| --- | --- | --- |
| include/diagnostics/serial_checks.h | `%TSD`，8192 字节 | 明文，无 BOM，LF |
| src/diagnostics/serial_checks.cpp | `%TSD` | 明文，无 BOM，LF |
| src/main.cpp | `%TSD` | 明文，BOM，LF |

- 日志：渲染层 Error（hr、removed_reason、已提交帧数）；核心层 Error（渲染器、详情）；随后沿用现有 `deferred fail-session armed`、`session_state -> Failed`、`PlayerCore error` 日志；注入启用时 Warning。
- 边界：已覆盖——Present 返回设备移除；失败会话已挂起时重复检测；close 后重开清除标记；正常 D3D11 播放不误报（`--performance-log-check` 日志无 `removed_reason`）。未覆盖——OpenGL/Vulkan/SDL 渲染器（不在范围）、绘制调用中途设备失效（D3D11 绘制调用无返回值，失效将在随后的 Present 暴露）。
- 验证：
  - CMake 配置退出 0；Debug/Release 构建 0 警告 0 错误；CTest 两配置 13/13（新增 `player_device_lost` 通过）。
  - Release `--device-lost-check juren-30s.mp4`：退出 0，报告 renderer=D3D11、failed=true、stopped_after_failure=true、message_ok=true、fail_sessions=1、illegal_transition_total=0、result=PASS；日志可见 `Present hr=0x887A0005 removed_reason=0x887A0005 (forced ...)`、`deferred fail-session armed reason=render device lost`。
  - 回归 `logs/after-T28-Debug.txt`/`-Release.txt` 均 `SIGNATURE IDENTICAL`；17 样本 17/17 PASS；原有 `--forced-failsession-check ... 2200` 退出 0。
  - 真实 TDR（用户执行，2026-12-07 14:53）：`MVP_RENDERER_BACKEND=d3d11` 播放 `juren-30s.mp4`，管理员终端执行 `C:\Windows\System32\DXCap.exe -forcetdr`（首次在非管理员终端执行报 “Please run as administrator”）。用户观察：屏幕恢复后播放器停止播放、未崩溃。日志 `build-vs2022-x64/Release/logs/modern-video-player.log`（运行目录下的 `logs/`）：14:53:09.377 `[D3D11渲染][设备丢失] Present hr=0x887A0005 removed_reason=0x887A0007；已提交帧数=91`（`DXGI_ERROR_DEVICE_REMOVED`，原因 `DXGI_ERROR_DEVICE_RESET`，无 forced 标记）→ `[播放核心][设备丢失]` → `deferred fail-session armed reason=render device lost` → 14:53:09.953 `session_state: Ready -> Failed`、`PlayerCore error: render device lost: ...` → `Closing -> Closed`；随后 14:53:10.540 应用重新初始化空闲窗口的 D3D11 渲染器（在新设备上创建成功）。
- 结论：通过（模拟注入与真实 TDR 两个层次）。

## T27 DLL SDK 头文件草案（2026-12-07）

任务级别：标准任务（只交头文件，不实现、不改 CMake）。依据计划文档第 4 章 T27。**交付后停止，等待用户确认。**

- 前置查阅：沿用 T26 已读的 `Architecture-Design/10-架构设计与模式使用规则.md`（第 4 节“替换的是行为契约”：公共接口须定义输入、输出、状态变化、错误语义及调用顺序）与 `30-反模式与审查清单.md`（“SDK 类型和厂商分支遍布核心”）。
- 交付：`include/mvp_sdk/mvp_player.h`（纯 ASCII、无 BOM、LF）。
  - 只包含 `<stdint.h>`；不含任何 C++/FFmpeg/SDL 头；`extern "C"` 仅在 `__cplusplus` 下展开。
  - 顶部注释 4 行：线程要求（同一句柄的所有调用须在创建线程）、`destroy` 前须 `close`、UTF-8、错误码约定。
  - 句柄：`typedef struct mvp_player mvp_player;`（opaque）。
  - 计划要求的 12 个函数全部声明，均返回 `int`（`MVP_OK`=0，失败为负数 `MVP_ERR_*`），输出值经指针参数返回。
  - 导出宏 `MVP_SDK_API`（Windows 下按 `MVP_SDK_BUILD` 切换 dllexport/dllimport）与调用约定 `MVP_SDK_CALL`（`__cdecl`）。
- 计划原文之外的取舍（待确认）：
  1. `mvp_player_destroy(mvp_player**)`：成功后置空调用方指针，防止重复释放；仍在打开状态时返回 `MVP_ERR_INVALID_STATE`，与“destroy 前必须 close”一致，不隐式关闭。
  2. 错误码与状态值用 `#define` 而非 `enum`：C 中 enum 底层大小由编译器决定，跨编译器 ABI 不稳定。
  3. 状态值 7 个（IDLE/OPENED/PLAYING/PAUSED/STOPPED/ENDED/FAILED），对应 `PlayerCore` 的播放/会话状态；具体映射在实现阶段确定。
  4. `MVP_ERR_WRONG_THREAD`：实现可检测跨线程调用并失败可见，而非未定义行为。
  5. `mvp_player_last_error` 输出指针由 DLL 持有，有效期到同一句柄的下一次调用；成功时保证非 NULL（无错误为空串）。
  6. 未提供 `create` 参数（窗口尺寸、渲染器偏好等）与事件回调，留待实现方案。
- 验证：`cl /W4 /WX` 分别以 C11（`/TC /std:c11`）、C++17（`/TP`）、`MVP_SDK_BUILD` 导出模式编译仅包含该头的临时源文件（`tmp/t27/check.c(.cpp)`），全部通过；`Select-String` 确认头内唯一 `#include` 为 `<stdint.h>`。未改 CMake，未参与构建，因此未重跑全量构建与回归。
- 加密处理：经 `tmp/t27/mvp_player.h.txt` 落位，文件头非 `%TSD-Header-###%`。
- 结论：草案交付；实现方案待用户确认。

### T27 DLL 实现方案（2026-12-07，待用户审核，未实施）

- 目标：按 `include/mvp_sdk/mvp_player.h` 实现 `mvp_player.dll`（Windows），宿主只依赖该头与 DLL/导入库即可打开、播放、控制并泵事件。
- 代码事实：
  - `mvp_core` 为静态库（`CMakeLists.txt` 第 475 行），已有 SHARED 先例 `sample_logger_plugin`。
  - `VideoPlayer` 只公开 `isPlaying()/isPaused()`，无错误信息、无“播放结束/会话失败”查询；`PlayerCore` 有 `onError(ErrorCode, message)` 回调与内部 `SessionState`/`RunState::Ended`（私有）。
  - `PlayerCore::pumpEvents()` 已记录事件线程并在跨线程调用时打 Warning（`player_core.cpp` 约 3126 行）。
- 方案：
  1. 新增 `src/sdk/mvp_player_sdk.cpp`：`struct mvp_player { std::unique_ptr<VideoPlayer>; std::thread::id owner; std::string last_error; bool opened; }`；每个导出函数先校验参数与线程（不一致返回 `MVP_ERR_WRONG_THREAD`），再调用 `VideoPlayer` 同步 API；全部用 `try/catch(...)` 包住，异常转 `MVP_ERR_INTERNAL` 并写入 `last_error`，不让 C++ 异常穿过 C ABI。
  2. CMake 新增 `add_library(mvp_player SHARED src/sdk/mvp_player_sdk.cpp)`，链接 `mvp_core`，定义 `MVP_SDK_BUILD`，POST_BUILD 复制到主程序目录；不改现有目标。
  3. 状态映射：未打开→IDLE；打开且未播放→OPENED；`isPlaying`→PLAYING；`isPaused`→PAUSED；`stop` 后→STOPPED；ENDED/FAILED 需要第 4 项。
  4. 为提供 ENDED/FAILED 与错误信息，需给 `VideoPlayer` 增加只读查询（例如 `bool hasEnded() const`、`bool hasFailed() const`、`std::string lastErrorMessage() const`，内部通过 `core_player_->onError` 回调缓存）。这会修改 `VideoPlayer` 公开声明（第 4 章原约束禁止改现有声明，此处为新增，不改已有）。
  5. 新增 CTest `sdk_c_api`：纯 C 测试程序 `tests/sdk_c_api_tests.c` 只包含 SDK 头，通过导入库调用：版本号、空参数报错、未打开 play 报 NOT_OPEN、打开 `juren-30s.mp4`→play→pump→seek→pause→get_state→close→destroy、打开不存在文件得 OPEN_FAILED 且 last_error 非空、未 close 时 destroy 报 INVALID_STATE、另一线程调用报 WRONG_THREAD。
- 验收：Debug/Release 0 警告；新 CTest 通过；`dumpbin /exports mvp_player.dll` 恰为 12 个 `mvp_*` 符号；既有 CTest/回归/17 样本不变。
- 不在范围内：非 Windows 构建、宿主自有窗口嵌入（HWND 参数）、事件回调、安装包/CPack。
- 待确认项：
  1. 是否允许第 4 项给 `VideoPlayer` 新增 3 个只读查询？不允许则 ENDED/FAILED 暂不返回、`last_error` 只含 SDK 层参数/线程错误。
  2. DLL 静态链入 `mvp_core`（单个 DLL + FFmpeg/SDL2 DLL）是否可接受？
  3. 是否仅支持 Windows？

### T27 DLL 实施（2026-12-07）

- 用户确认：三项待确认全部同意（`VideoPlayer` 新增 3 个只读查询；静态链入 `mvp_core`；仅 Windows）。
- 修改：
  1. `include/video_player.h`、`src/video_player.cpp`（新增，不改已有声明）：`hasEnded()`（`DiagnosticsSnapshot::ended_reason == Eof`，open/stop 时由 PlayerCore 重置）、`hasFailed()`、`lastErrorMessage()`；构造时注册 `core_player_->onError` 回调，在独立互斥量下缓存最近一条错误并置失败标记；`open()` 开始时清空。
  2. 新增 `src/sdk/mvp_player_sdk.cpp`：`struct mvp_player { unique_ptr<VideoPlayer>; owner 线程; last_error; opened; stopped; }`。
     - 公共入口 `guarded()`：句柄为空 → `INVALID_ARGUMENT`；非创建线程 → `WRONG_THREAD`；通过后清空 `last_error`；`bad_alloc` → `OUT_OF_MEMORY`，其余异常 → `INTERNAL`，C++ 异常不穿越 C ABI。
     - `play/pause/seek/stop` 未打开 → `NOT_OPEN`；`seek` 负数或 NaN → `INVALID_ARGUMENT`；`open` 空路径 → `INVALID_ARGUMENT`，失败 → `OPEN_FAILED` 且 `last_error` 含 PlayerCore 错误文本。
     - `destroy` 打开中 → `INVALID_STATE` 且句柄保留；成功则 `shutdownControl()`、释放并置空调用方指针。
     - `get_state` 优先级：FAILED > IDLE（未打开）> ENDED > PLAYING > PAUSED > STOPPED > OPENED。
     - `last_error` 不经 `guarded()`（否则会清掉要返回的错误），只校验参数与线程。
  3. `CMakeLists.txt`（`if(WIN32)` 块，插在插件目标之后）：`add_library(mvp_player SHARED ...)`、`PRIVATE mvp_core`、`MVP_SDK_BUILD`；`BUILD_TESTING` 下新增纯 C 测试 `mvp_sdk_c_api_tests` 与 CTest `sdk_c_api`。所有目标输出到同一目录，FFmpeg/SDL2 DLL 已由主程序 POST_BUILD 复制，无需额外复制或 PATH。
  4. 新增 `tests/sdk_c_api_tests.c`（纯 C，只包含 SDK 头与 `windows.h`）：版本号与空参数；未打开 play 得 NOT_OPEN 且 last_error 非空；空路径；另一线程调用得 WRONG_THREAD（`CreateThread` + `WaitForSingleObject` 回收）；打开不存在文件得 OPEN_FAILED、state=FAILED；完整流程 open→OPENED→play→PLAYING→负 seek 拒绝→seek→pause→PAUSED→stop→STOPPED→打开中 destroy 被拒→close→IDLE→destroy 置空。
- 日志：SDK 层失败 Warning（错误码+原因），创建/打开/关闭/销毁 Info；底层错误沿用 PlayerCore 日志。
- 过程记录：编辑 `CMakeLists.txt` 时工具一次替换产生错位片段并误删 `if(NOT WIN32 AND MVP_ENABLE_OPENGL_RENDERER) find_package(OpenGL REQUIRED)`，CMake 配置报错后对照 `git show HEAD:CMakeLists.txt` 恢复；最终 `git diff` 仅为新增的 SDK 块。
- 边界：已覆盖——空参数、错误线程、未打开、空路径、打开失败、负 seek、打开中销毁、`destroy(NULL)`。未覆盖——置空后再次 `destroy(&p)`（代码路径同 `*player == NULL`，未单独断言）、播放到结尾的 ENDED（需 30 秒播放，未纳入 CTest，逻辑依赖已有 `ended_reason`）、非 Windows（不在范围）。
- 加密处理：4 个源文件经 `tmp/t27b/*.txt` 落位（`include/src` BOM+LF、`tests/*.c` 无 BOM+LF），文件头非 `%TSD-Header-###%`。
- 验证：
  - CMake 配置退出 0；Debug/Release 构建 0 警告 0 错误（`logs/t27b-build-*.txt`）；CTest 两配置 12/12（新增 `sdk_c_api` 通过）。
  - `dumpbin /exports mvp_player.dll`：恰为 12 个导出，名称与头文件一致且无 C++ 修饰。
  - 变异检查：把 C 测试中 PAUSED 期望临时改为 PLAYING 单独编译运行，报告 FAIL 并退出 1，证明断言生效（临时程序已删除）。
  - 回归 `logs/after-T27b-Debug.txt`/`-Release.txt` 均 `SIGNATURE IDENTICAL`；17 样本退出 0，17/17 PASS。
- 结论：通过。

## T29 SettingsManager 支持 [section]（2026-12-07，计划第 5 章第 6 项）

- 需求转译：
  - 目标：INI 按节分类；读取时 `[section]` 下的键存为 `section.key`，保存时按首个 `.` 分组写出 `[section]`。
  - 输入/输出：`config/player_settings.ini`；内存键值表；磁盘分节 INI。
  - 用户确认：节前缀拼接；保存改为分节写出；重复完整键后者覆盖并 Warning；异常节头跳过并 Warning，`[]` 回到无节状态；仓库内 INI 一并转换为分节格式（方案 A）。
  - 不在范围内：键名语义、`AppSettings` 字段。
- 修改前：`loadIni` 忽略 `[xxx]` 行（无 `=` 被跳过），同名键静默覆盖；`saveIni` 扁平排序写出。
- 修改：
  1. `src/config/settings_manager.cpp`：`loadIni` 识别节头、拼接前缀；异常节头/缺 `=`/空键名跳过并 Warning（含行号）；重复键 Warning（键名、上次行号、本次行号）；入口未加载 Info、完成 Info（键数、节数、跳过行数）。`saveIni` 无 `.` 的键写在最前，其余按节分组、节与节内键排序，临时文件 + 原子替换不变；完成 Info。
  2. 新增 `tests/settings_manager_tests.cpp` 与 CTest `config_settings_manager`（7 用例：节前缀、空节、异常节头、重复键、旧扁平 CRLF 兼容、分节保存并读回、文件不存在）。
  3. `config/player_settings.ini` 转为 5 个节（decoder/hotkey/player/renderer/subtitle），与 HEAD 逐项比对 45 个键值一致，节内顺序与 `saveIni` 字节序一致。
- 兼容性：旧扁平文件仍可读；旧版 exe 读分节文件会丢前缀（回到默认值），已告知用户。
- 验证：构建 0 警告；`config_settings_manager` Debug/Release 通过；`--settings-persistence-check` 12 项全 true、PASS；统一测试见“T29~T36 统一验证”。
- 过程记录：首次测试按字节比对失败，原因是 Windows 文本模式写出 CRLF（与修改前一致），测试读取时去掉 `\r` 后通过。

## T30 删除未使用的 VideoFilterChain / AudioFilterChain（2026-12-07，第 8 项）

- 依据：除自身 4 个文件与 CMake 外无任何引用；插件只经 `FilterRegistry`/`IVideoFilter` 接入；头文件不对外安装。用户确认删除并同步文档。
- 修改：删除 `include/filters/{video,audio}_filter_chain.h`、`src/filters/{video,audio}_filter_chain.cpp`；`CMakeLists.txt` 删 2 行源；更新 `doc/07-extensions-and-streaming.md`、`docs/design/FILTERS.md`、`docs/workflows/API_COMMENT_COVERAGE_AND_MAINTENANCE.md`、`docs/workflows/API_COMMENT_PROGRESS_SUMMARY.md`（`.monkeycode/`、`docs/plans/`、`docs/ai-trace/`、D3D11 设计文档为历史记录，不改）。
- 架构依据：已读 `Architecture-Design/90-AI检索入口.md`、`10-架构设计与模式使用规则.md`、`30-反模式与审查清单.md`；仅删除重复实现，不引入抽象。
- 验证：`git grep` 排除历史记录后无引用；构建 0 警告（含 `sample_logger_plugin`）。

## T31 日志化、saveAppSettings 收参、解析器异常收窄（2026-12-07，第 5、10、7 项合并）

- 第 5 项：`src/display.cpp` 10 处与 `src/audio_player.cpp` 4 处 `std::cout/std::cerr` 改为项目日志。
  - display：初始化类失败 Error、初始化完成 Info、全屏切换失败与非事件线程调用 Warning；纹理更新失败按用户选择 B：同一纹理连续失败只记首次，恢复时 Info 汇总失败次数（计数器 `texture_update_fail_count_` 仅渲染线程访问，`include/display.h`）。
  - audio_player：4 处与既有 `LOG_*` 重复，删除；请求采样率/声道并入既有 Info。两文件移除 `<iostream>`。
- 第 10 项：`saveAppSettings(manager, path, const AppSettings&)` 取代 12 个参数，限幅与写入不变；调用方 `src/app/playback_application.cpp`、`src/diagnostics/settings_checks.cpp` 改为构造 `AppSettings`。
- 第 7 项：`ass_parser.cpp` 2 处、`srt_parser.cpp`、`hls_manifest_parser.cpp`、`dash_manifest_parser.cpp`、`playlist_manager.cpp` 共 6 处 `catch (...)` 收窄为 `std::invalid_argument`/`std::out_of_range`，回退值不变（用户选择 A）。日志按选择 A：SRT/HLS/DASH Warning（来源、行号或字段、原始值），ASS 颜色/透明度 Debug，播放列表不加日志（`mvp_playlist` 只依赖标准库）。
  - 先补测试：新增 `tests/parser_fallback_tests.cpp` 与 CTest `core_parser_fallbacks`（6 用例：非法、溢出、有效值；含 `BANDWIDTH=12abc` 现有行为为 12）。修改前运行 6/6 通过作为基线，修改后 6/6 不变；运行时可见 6 条 Warning、26 条 Debug。
- 加密处理：`src/diagnostics/settings_checks.cpp` 开工时为 `%TSD-Header-###%` 封装态；`git hash-object` 与 HEAD blob 一致，密文备份至 `encrypted-originals/src/diagnostics/settings_checks.cpp`（复查头为 `%TSD`），明文由 `git cat-file -p` 取出且 `git hash-object --no-filters` 与 HEAD 一致，编辑后落位为明文（无 BOM、LF）。
- 验证：构建 0 警告；非播放 CTest 8/8；`--settings-persistence-check` PASS。
- 未覆盖：display 各初始化失败分支与纹理更新失败分支需真实设备异常才会触发。

## T32 帧队列与包队列（2026-12-07，第 1 项）

- 并发依据：已读 `LLFC-Concurrency/90-AI检索入口.md`、`06-条件变量与线程安全队列.md`、`15-基于锁的队列和栈.md`；知识库为教学示例，未提供关闭/超时协议，结论来自代码分析。
- 核实结论：
  1. `FrameQueue::flushed_` 无效：所有读取都在持 `mutex_` 时，而 `flush()` 在同一把锁内置 true、通知、置 false，被唤醒线程重新拿到锁时已是 false；真正使等待者退出的是 `generation_` 自增。
  2. `ThreadSafeQueue`（包队列：解封装 1 生产、解码 1 消费，及 1 处诊断）与 `FrameQueue`（帧队列）只共享“锁 + 条件变量 + 世代号”骨架，接口语义不同，不合并（用户确认方案 A）。
  3. `ThreadSafeQueue::stop()/setEof()` 无锁改标志再通知，存在丢失唤醒：等待者检查谓词后、入睡前收到的通知会丢失，最坏多等一个超时周期（包队列为 20ms）。用户选择本次修复。
- 修改：`include/core/frame_queue.h` 删除 `flushed_` 及 6 处读写；`include/thread_safe_queue.h` 的 `stop()/setEof()/start()` 持 `mutex_` 修改标志，通知在锁外；`src/main.cpp` 删除未使用的 `thread_safe_queue.h`。
- 测试：新增 `tests/frame_queue_tests.cpp` 与 CTest `core_frame_queue`（8 用例：flush 立即唤醒阻塞 push/pop、清空后可用、超时计数、stop/EOF 立即唤醒阻塞 pop/push、stop 后仍可取出已入队元素）。修改前 20 次全通过（丢失唤醒窗口窄，测试主要证明行为不变），修改后 50 次全通过。
- 验证：构建 0 警告；非播放 CTest 9/9。

## T33 编解码器锁去递归（2026-12-07，第 2 项）

- 分析：`video_codec_mutex_`/`audio_codec_mutex_` 只在 4 处加锁（`releaseDecoders`、seek 冲刷、`decodeVideoFrame`、`decodeAudioFrame`）。逐个检查持锁期间调用的辅助函数，均不再取 codec 锁；持锁期间会调用 `handleRuntimeFailure`，其回调目前只有 `VideoPlayer` 注册（写原子量与自身互斥量），无重入路径。风险在于公开回调接口：若回调调用 `seek/close`，递归锁会静默产生未定义行为，普通锁会死锁。
- 修改（用户选择 B）：
  1. 两把锁改为 `std::mutex`。
  2. `decodeVideoFrame/decodeAudioFrame` 拆为外层（持锁调用 `decodeVideoFrameLocked/decodeAudioFrameLocked`）+ 锁外处理失败：锁内 12 处失败分支（视频 4、音频 8）改为 `deferRuntimeFailure` 仅记录 `PendingRuntimeFailure`；外层释放锁后记 Warning `[视频解码]/[音频解码][失败处理] 已释放解码锁…` 再调用 `handleRuntimeFailure`，返回值语义不变。
  3. `include/core/player_core.h` 回调注册处注明：回调可能在工作线程运行，不得回调 PlayerCore 控制接口。
- 验证：构建 0 警告；非播放 CTest 9/9；统一测试中播放类 CTest、回归、17 样本通过（正常解码路径）。
- 未覆盖：12 个解码失败分支需解码真实出错才会进入。

## T34 插件改为纯 C ABI（2026-12-07，第 3 项）

- 依据：已读 `Architecture-Design/90`、`10`、`30`（`20` 无插件场景，按开放选型自行设计）；`CppQt_KnowledgeBase/90-AI上下文包/AI编码指令.md`（Qt 条款不适用）。
- 修改前问题：导出函数名为 `extern "C"`，但实际传 `std::string`、虚接口 `IPluginHost`、`std::function`、`unique_ptr<IVideoFilter>`，要求同工具链/同运行库；DLL 卸载后已创建的滤镜实例再调用或析构会崩溃；`FilterRegistry` 同名注册直接覆盖（可顶掉内建滤镜，卸载时连带删除）。
- 用户确认：方案 B（纯 C ABI）；同名拒绝 a；直接改写 `plugin_api.h`；示例插件改为 C 编译；增加版本 1 桩插件；首批只支持 YUV420P/NV12。
- 修改：
  1. `include/plugin/plugin_api.h` 改为纯 C（只含 `<stddef.h>/<stdint.h>`），`VP_PLUGIN_API_VERSION` 升为 2；新增 `vp_host_api`、`vp_video_filter_vtable`、`vp_audio_filter_vtable`、`vp_plugin_descriptor`、`vp_video_frame_view`，错误码、日志级别、像素格式、导出符号名用 C 宏；所有结构体首字段为 `struct_size`。
  2. `include/plugin/plugin_manager.h`、`src/plugin/plugin_manager.cpp`：`PluginDescriptor` 移入（`listPlugins` 签名不变，封装态的 `plugin_check.cpp` 无需修改），删除 `IPluginHost`；宿主生成 `IVideoFilter/IAudioFilter` 代理；库租约（`shared_ptr<void>`，删除器调用 FreeLibrary/dlclose）由记录、工厂与每个实例共同持有，代理析构先调用插件 `destroy` 再归还租约；`unloadAll` 若仍有实例存活则 Info“延迟释放”；注册只允许在 initialize 期间，同名/空名/函数表不完整拒绝并 Warning；加载、注册、停用、卸载均有中文日志。
  3. `include/filters/filter_registry.h/.cpp`：`register*` 返回 `bool`，同名不覆盖。PlayerCore 每次构造重复注册内建滤镜，后续注册被拒但工厂相同，结果不变。
  4. `src/plugin/sample_logger_plugin.c` 取代 `.cpp`（纯 C，id 与版本 `0.1.0` 不变）。
  5. 新增 `tests/plugin_v1_stub.c`（声明版本 1）与 `tests/plugin_lifecycle_tests.cpp`、CTest `plugin_lifecycle`（4 用例：加载/注册/处理/参数；卸载后工厂注销但存活实例仍可处理与析构；同名拒绝且内建 `brightness` 不受影响；版本 1 被拒；卸载后可再次加载）。
  6. 文档：`doc/07-extensions-and-streaming.md`、`doc/implementation-details/06`、`08`、`09`。
- 验证：构建 0 警告；非播放 CTest 10/10；日志可见“仍有滤镜实例持有动态库，延迟释放；其他持有者=1”随后“动态库已释放”；`--plugin-check` 输出与回归基线逐项一致。
- 未覆盖：插件音频滤镜代理（示例插件无音频滤镜）；异工具链构建的插件（以 C 编译示例插件证明接口无 C++ 依赖）。播放流程目前不加载插件。

## T35 Logger 关闭与并发写日志（2026-12-07，第 4 项）

- 并发依据：已读 `LLFC-Concurrency/04-锁管理与读写锁.md`（及前述 03、06）。
- 修改前问题：`LoggerState` 的 `shutdown_requested/quill_ready/quill_logger/initialized` 为普通字段，`shutdown()` 无同步改写后 `Backend::stop()`；`g_player` 销毁前其线程仍可能写日志，构成数据竞争，并存在“已判定可写、后端随即停止”窗口。
- 修改（用户选择 A，`src/logger.cpp`）：新增 `std::shared_mutex lifecycle_mutex`（写日志共享锁、`shutdown` 独占锁）；`initialized/shutdown_requested` 改为原子，`initialized` 在初始化全部完成后置位；关闭后不清空 `quill_logger`，写日志线程见已关闭即回退标准输出。
- 测试：新增 `tests/logger_shutdown_tests.cpp` 与 CTest `core_logger_shutdown`：8 线程各写 5000 条，累计约 400 条时调用 `shutdown`（输出 `overlapped=true` 证明边写边关），检查关闭后标记日志出现在标准输出且无 `result=FAIL`。
- 过程记录：首版测试无限写，每次输出约 900 万行，CTest 正则匹配失效导致误判 20/20 失败（程序本身退出 0 且 PASS），并非旧 Logger 卡死；改为限量后，旧 Logger 基线 20/20 通过（竞争不可观测），修改后 Debug/Release 各 50/50 通过。
- 未验证：MSVC 无 TSan，竞争消除仅有代码分析依据。

## T36 公开头文件隔离 FFmpeg（2026-12-07，第 9 项）

- 用户确认：方案 A（只隔离公开门面 `video_player.h`，不对 `PlayerCore` 做 Pimpl）；`VideoPlayer` 仅前置声明 `PlayerCore`，不另建 Impl。
- 修改前：`video_player.h` 经 `core/player_core.h`（自身含 avcodec/channel_layout，并经 `demuxer.h`、`core/frame.h` 引入 avformat、avutil）把 FFmpeg 带给 13 个包含者。
- 修改：
  1. 新增无 FFmpeg 的类型头（内容原样移出，命名空间不变）：`include/core/player_types.h`（PlaybackState…DiagnosticsSnapshot，自 `player_core.h`）、`include/render/renderer_types.h`（VideoRendererType…RendererDiagnostics，自 `video_renderer.h`）、`include/core/timeline_serial.h`（自 `frame.h`）、`include/core/scheduler_policies.h`（3 个调度策略枚举，自 `scheduler.h`）；原头文件改为包含它们。
  2. `include/video_player.h` 去掉 `core/player_core.h`，前置声明 `vp::core::PlayerCore`；10 个内联字幕方法移入 `src/video_player.cpp`，签名与行为不变。
  3. `include/core/player_core.h` 首行注明为内部头。`src/app/playback_application.cpp` 补包含 `core/playback_strategy.h`（原为间接获得）。
  4. 新增 `tests/public_header_check.cpp` 与构建目标 `mvp_public_header_check`：只给项目 `include` 目录、不链接 `mvp_core`。
- 验证：构建 0 警告；检查目标的 include 目录不含 FFmpeg；变异检查：临时向 `player_types.h` 加入 `libavutil/frame.h`，检查目标以 C1083 失败，随后从原样备份恢复并重新构建通过；非播放 CTest 11/11。

## T29~T36 统一验证（2026-12-07，用户授权 AI 执行会弹窗的测试）

- 全量 CTest：Debug、Release 均 18/18 通过（`logs/t36-ctest-full-*.txt`）。
- 回归：`logs/after-T36-Debug.txt`、`logs/after-T36-Release.txt` 与 `logs/refactor-baseline.txt` 比对均 `SIGNATURE IDENTICAL`。
- 17 样本：`tools\run_all_checks.ps1` 退出 0，17 行无 FAIL（`logs/t36-samples.txt`）。
- 运行后仓库 `config/player_settings.ini` 仍为 5 个节、45 个键。
- 待用户人工确认：交互播放中调音量后按 Q 退出，设置生效且写回后仍为分节格式；日志可见 `[配置][加载] 完成；…节数=5` 与 `[配置][保存] 完成`。

## T37 视频解码拆分为 VideoDecoderSession（2026-12-08，计划 T22 后续）

- 依据：已读 `Architecture-Design/20-按变化场景选择模式.md`（组件组合）、`10`、`30`；`CppQt_KnowledgeBase/10-所有权与生命周期/借用悬挂的三道防线.md`（防线一：作用域内借用，不让借用对象逃逸）。不涉及新的并发设计，锁范围不变。
- 用户确认：方案 A（新建会话类，由 PlayerCore 持有并编排）；`RuntimeCounters` 移到独立内部头；会弹窗的测试统一后跑；单独作为 T37 提交。
- 修改前：视频解码约 1100 行与 13 个成员都在 `PlayerCore`（`initDecoders` 视频部分、硬解配置、`get_format` 回调、帧准备与缩放、解码循环）；解码代码之外仅 4 处使用这些成员（帧率估算、后端查询、seek 冲刷、诊断计数重置）。
- 修改：
  1. 新增 `include/core/video_decoder_session.h`、`src/core/video_decoder_session.cpp`：`VideoDecoderSession` 持有解码器上下文、硬件设备上下文、硬件像素格式、当前后端、缩放上下文及源尺寸/格式、时间基、包序号、排空标记、3 个日志节流原子量。接口：`open(VideoDecoderOpenRequest, VideoDecoderOpenResult&)`、`decode(VideoFrame&, const VideoDecodeEnvironment&, PendingRuntimeFailure&)`、`flushForSeek()`、`release()`、`resetLogThrottle()`、`isOpen()`、`backend()`、`frameDurationFromFramerate()`。`get_format` 的 `opaque` 改为指向会话（会话为 PlayerCore 的直接成员，地址固定；解码器上下文由会话自身持有并随之释放）。
  2. 外部依赖经借用结构体在调用时传入，会话不保存：`VideoDecoderOpenRequest`（codec 参数、MediaInfo、后端候选、渲染器、首选硬解）；`VideoDecodeEnvironment`（包队列、计数器、渲染器、滤镜管线、时间线判断与诊断回调）。
  3. 新增 `include/core/decode_types.h`（`FailureRecoveryPolicy`、`PendingRuntimeFailure`、`deferRuntimeFailure`、`DemuxPacket`、`PacketQueue`，自 `player_core.h` 私有区移出）与 `include/core/runtime_counters.h`（`RuntimeCounters` 原样移出）。
  4. `PlayerCore`：以 `VideoDecoderSession video_decoder_` 取代 13 个成员与约 10 个私有方法；`initDecoders` 视频部分改为组装请求后调用 `open`，并按原逻辑写回 `startup_decoder_candidates_/selected/fallback_reason`；`decodeVideoFrame` 在原 `video_codec_mutex_` 锁内调用 `decode`，T33 的锁外失败处理不变；`releaseDecoders`、seek 冲刷、帧步长估算、诊断计数重置改为调用会话方法。
  5. `CMakeLists.txt`：`mvp_core` 新增 `src/core/video_decoder_session.cpp`。
  6. 函数体与日志文本均原样搬移，仅把对 PlayerCore 状态的访问替换为请求/环境字段；拆分由脚本完成，每条替换校验匹配次数，并校验 `player_core.cpp` 不再引用任何已移出的成员或方法。
- 规模：`player_core.cpp` 8488→7083 行，`player_core.h` 852→708 行，新会话 .cpp 1551 行。
- 反模式自检（`50-反模式速查表`）：1 无 bool 表达关键语义的新接口；2 无 3 个以上同类型参数并排（新接口用结构体）；3、5、9 Qt 条目不适用；4 借用环境不作为成员保存（检查 0 处）；6 未使用 Pimpl，不适用；7 新代码无 `shared_ptr`；8 无以指针表示可选返回的新接口；10 无 `volatile`。新文件无裸 new/delete、无 C 风格强转。
- 验证（AI 执行，不弹窗）：Debug/Release 构建 0 警告 0 错误；非播放 CTest 两配置 11/11。
- 音频部分（2026-12-08，用户确认并入 T37）：
  1. 新增 `include/core/audio_decoder_session.h`、`src/core/audio_decoder_session.cpp`：`AudioDecoderSession` 持有音频解码器上下文、重采样上下文与 8 个输入输出参数、时间基、包序号、排空标记；接口 `open(codec参数, 时间基)`、`decode(AudioFrame&, const AudioDecodeEnvironment&, PendingRuntimeFailure&)`、`flushForSeek()`（冲刷、清排空与序号、释放重采样器，与原 seek 行为一致）、`release()`、`isOpen()`。
  2. 会话不访问 `AudioPlayer`：输出采样格式、采样率、声道数由 PlayerCore 每次调用时从 `audio_player_` 读出填入 `AudioDecodeEnvironment`；`toAvSampleFormat` 留在 player_core.cpp（`startAudioConsumer` 仍使用）；格式为 NONE 时回退 S16 的逻辑保留在会话内；原重采样入口的 `audio_player_` 已初始化检查由外层 `decodeAudioFrame` 先行完成。
  3. PlayerCore 以 `AudioDecoderSession audio_decoder_` 取代 14 个成员与 3 个私有方法；`initDecoders` 音频部分、`releaseDecoders`、seek 冲刷及 4 处“是否有音频解码器”判断改为调用会话；锁仍为 `audio_codec_mutex_`，T33 锁外失败处理不变。
  4. 规模：`player_core.cpp` 7083→6551 行（非空行 3284），`player_core.h` 708→679 行，新会话 .cpp 588 行。脚本内不再使用仅大小写不同的变量名。
  5. 自检：无裸 new/delete、无 shared_ptr、借用环境未存为成员；`swr_convert` 调用处保留原有的 `(const uint8_t**)` C 风格强转（原样搬移，未顺带修改）。
  6. 验证：Debug/Release 构建 0 警告 0 错误；非播放 CTest 两配置 11/11。
- 待统一验证（会弹窗）：全量 CTest、回归签名、17 样本（含多声道/不同采样率，覆盖重采样）；有声播放、seek 后声音恢复、倍速播放；`--frame-step-check`、`--screenshot-check`、`--forced-failsession-check`；`MVP_RENDERER_BACKEND=software` 下 `--screenshot-check` 与 `--seek-burst-serial-check`；d3d11/opengl/software 各播放一次。

## T38 player_core.cpp 排版整理与按职责拆分（2026-12-08）

- 需求：`player_core.cpp`（T37 后 6551 行，非空 3284 行）阅读不便，用户要求整理到 2000 行左右。
- 用户确认：去掉代码行之间的单个空行；按职责拆成 6 个文件（含状态机）；提交方式 a：T37 先单独提交，T38 分“排版”与“拆分”两次提交；会弹窗的测试统一后跑。
- 修改：
  1. 排版：原文件几乎每行代码后都跟一行空行。规则为单个空行删除、连续多个空行压成一个；不改任何非空行。结果 6551→3544 行，非空行 3284 不变且逐行顺序一致（脚本校验）。原文件无原始字符串、续行符、块注释，空行删除不影响语义。
  2. 拆分：成员函数连同其前置 `///` 注释整块原样搬移，类定义与对外接口不变：
     - `src/core/player_core_state.cpp`：会话/运行/管线状态机、时间线序号、延迟停止与延迟失败、状态发布（21 个函数）。
     - `src/core/player_core_input.cpp`：`pumpEvents`、章节、AB 循环、逐帧、退出/切项/打开文件请求（21 个）。
     - `src/core/player_core_subtitle.cpp`：字幕加载、轨道选择、字幕叠加（23 个）。
     - `src/core/player_core_workers.cpp`：队列配置、解复用线程、音频消费线程、`decodeVideoFrame/decodeAudioFrame` 入口、`reapCompletedWorkers`（9 个）。
     - `src/core/player_core_diagnostics.cpp`：`getDiagnosticsSnapshot`、`resetDiagnostics`、`maybeLogDiagnostics`、`RuntimeCounters::reset/fillSnapshot`（5 个）。
     - `src/core/player_core_screenshot.cpp`：截图与最近渲染帧缓存（7 个）。
     - `player_core.cpp` 保留构造/析构、`open/close/play/pause/stop/seek`、解码器初始化与释放、各类副作用、失败处理、渲染、setter/getter、回调注册与分发。
  3. 新增内部头 `src/core/player_core_internal.h`（不在 `include/`）：原 `player_core.cpp` 的 include 列表与匿名命名空间中的常量和辅助函数移入 `vp::core::detail`，函数加 `inline`，并在 `vp::core` 内 `using namespace detail;`，使搬移后的函数体无需改动即可编译。
  4. `CMakeLists.txt`：`mvp_core` 新增上述 6 个 .cpp 与内部头。
- 校验（脚本）：分块后可逐字节重组为排版后的原文件；所有原非空行在输出中逐条计数齐全（仅匿名命名空间的开闭两行被替换为 `detail` 命名空间）；新增行只有每个文件的 include、命名空间包裹、一行文件说明注释与 `using namespace detail;`。
- 结果行数：`player_core.cpp` 1073；state 597、input 440、subtitle 367、workers 311、diagnostics 293、screenshot 224；内部头 285。
- 取舍：辅助函数从匿名命名空间改为头文件内 `inline`，名字对 `vp::core` 内其他翻译单元可见；仅 `player_core*.cpp` 包含该头，构建无重名冲突。头文件中的 `using namespace detail;` 限于 `vp::core` 命名空间，且该头不对外。
- 验证（AI 执行，不弹窗）：Debug/Release 构建 0 警告 0 错误；非播放 CTest 两配置 11/11。
- 待统一验证（会弹窗）：与 T37 合并执行，见 T37 节清单。
- 说明：排版提交会产生大量纯空白改动，查看历史时可用 `git diff -w`、`git blame -w`。
- 追加（用户确认）：同一规则整理 `src/main.cpp`（1855→970 行）与 `src/core/video_decoder_session.cpp`（1552→856 行），非空行逐行一致；构建 Debug/Release 0 警告 0 错误。并入 T38 排版提交。

## T39 OpenGL/D3D11 渲染器共用代码抽取（2026-12-08）

- 用户确认：按三个模块抽取；6 个同名但实现不同的函数选 B（统一为一份）；单独作为 T39 提交。
- 比对方法：只取两个渲染器匿名命名空间内第 0 列的函数、类型、constexpr 常量（排除着色器原始字符串内的 GLSL/HLSL 函数与函数内 lambda），按大括号匹配完整函数体，忽略空行比较。结果 86 个相同、17 个不同。
- 修改：
  1. 新增 `src/render/renderer_common.h`（36 项，平台无关）：窗口尺寸与渲染区域、数值限制、控件常量、色彩矩阵/传输/色域判断、字符串小工具、字幕对齐分组。
  2. 新增 `src/render/d2d_subtitle_geometry.h`（54 项，仅 `_WIN32`）：字幕位图哈希与预乘、动画/淡入淡出/样式过渡插值、仿射变换、ASS 矢量解析与几何构建、裁剪区域、卡拉 OK 高亮。
  3. 新增 `src/render/dxgi_helpers.h`（6 项，仅 `_WIN32`）：`utf8FromWide`、取窗口句柄、DXGI 色彩空间名称与 HDR/高级色彩判断、显卡匹配。
  4. 三个头文件均为 `src/render` 内部头，定义放在 `vp::render::detail`，函数加 `inline`；两个渲染器在 `vp::render` 内 `using namespace detail;`，原调用点无需改名。
  5. 方案 B 统一的 10 项：`ColorMatrixKind`、`ColorGamutMode`、`isLimitedRange`、`colorMatrixKind`、`useBt2020GamutMapping`、`stringContainsCaseInsensitive`、`utf8FromWide` 采用 OpenGL 版本；`clampSubtitleAlignment`、`subtitleHorizontalGroup`、`subtitleVerticalGroup` 采用 D3D11 版本（多行写法）。D3D11 的 3 处调用改为传入帧的色彩字段，帧为空时传 `UNSPECIFIED`，结果与原 D3D11 版本对空帧的处理一致（有限范围 / BT.709 / 不做色域映射）；`ColorGamutMode::None` 改为 `Disabled`（数值均为 0）。`ColorMatrixKind` 两边枚举值顺序不同，已确认两边都只用于 switch 分支、未转换为数值传给着色器。
  6. 其余 7 个不同项保留在各自文件：控件布局常量 5 个（两边取值不同）、`transferName`、`compileShader`。
  7. `CMakeLists.txt`：`mvp_core` 列出 3 个内部头。
- 规模：`opengl_video_renderer.cpp` 7717→6425 行，`d3d11_video_renderer.cpp` 5178→3863 行；共用头合计 1403 行。
- 校验（脚本）：OpenGL 删除的 1166 行非空代码，除被统一替换的 3 行单行写法外均在共用头中逐行存在；D3D11 删除的 1186 行中，未在共用头出现的 28 行全部属于方案 B 统一掉的 D3D11 旧实现。抽取后两个渲染器中不再有这些函数的定义，共用头中各只定义一次。
- 验证（AI 执行，不弹窗）：Debug/Release 构建 0 警告 0 错误；非播放 CTest 两配置 11/11。
- 未验证：Linux 构建（OpenGL 渲染器在 Linux 也会编译，`renderer_common.h` 对其可见；两个 Windows 专用头整体包在 `_WIN32` 内）。
- 待统一验证（会弹窗）：OpenGL 与 D3D11 下的普通字幕、ASS 特效、卡拉 OK、矢量绘图字幕，以及 HDR 样本（PQ/HLG）的色彩；17 样本与回归签名。
## T40b 两个渲染器的字幕绘制合并为共用绘制器并拆成小函数（2026-12-08）

- 需求：OpenGL `renderSubtitleItemsWithD2D`（918 行）与 D3D11 `drawSubtitleLocked`（911 行）过长、嵌套约 20 层；用户要求改进函数内部，且不做截图基准，直接修改。
- 修改前证据：两函数中遍历字幕条目的主循环（OpenGL 802 行、D3D11 795 行非空）在统一成员名、变量名（`text_wide`/`text`、`format_hr`/`hr`）、位图插值枚举和空白后逐字相同；各含 14 个同名、同序的 lambda。真正的差异只在循环之外：绘制目标的准备（OpenGL 绑定 GDI DC 并清屏，D3D11 设置目标位图）与 `EndDraw` 后的错误处理。`utf8ToWide` 与 `decodeSubtitleText` 逻辑相同。
- 修改：
  1. 新增 `src/render/d2d_subtitle_painter.h/.cpp`（仅 `_WIN32`）：入口 `paintD2DSubtitleItems(resources, items, area)`；`D2DSubtitleResources` 借用绘制目标（`ID2D1RenderTarget*`，D3D11 的 `ID2D1DeviceContext` 为其子类）、两个工厂、字体集、背景画刷与位图查找回调；`D2DSubtitleArea` 传入视频区域、上下边界与字幕时钟。绘制器不保存任何借用指针。
  2. 原主循环拆为私有方法：`paint`（按条目类型分派）、`paintVectorDrawing`、`paintBitmap`、`paintText`、`createTextLayout`（字体回退与逐段样式）、`buildRunPasses`（逐段画刷与卡拉 OK 裁剪）、`computeItemScale`、`placeItem`（`\pos` 或对齐堆叠）、`buildItemClip`（矩形与矢量裁剪）、`drawWithClip/drawInAllClipRegions`（统一的裁剪压栈/出栈）、`applyPassEffects`、`drawTextPass`。原 14 个 lambda 中重复的 6 组（两处 `push/pop_vector_clip`、两处 `create_color_brush`、`draw_geometry_region`、`draw_with_item_clip`、`draw_box_region`）合并为 `drawWithClip` 与 `createBrush`。最大函数 `paintText` 约 150 行，大括号嵌套最深 6 层（含 2 层命名空间）。
  3. 两个渲染器保留各自的准备与收尾，中间改为组装资源后调用绘制器；删除各自的 `utf8ToWide` / `decodeSubtitleText` 与只被主循环使用的局部变量。
  4. 行为取舍：位图字幕统一使用 `D2D1_BITMAP_INTERPOLATION_MODE_LINEAR`（D3D11 原为 `D2D1_INTERPOLATION_MODE_LINEAR`，同为线性插值）；字体格式创建改为“优先字体集、失败再用系统字体”的同一顺序，与两边原逻辑一致。
  5. 顺带修复：`d2d_subtitle_geometry.h`（T39）缺 `#include <array>`，原先依赖渲染器先包含，新绘制器独立包含时暴露；同时为 `renderer_common.h` 补 `<array>`。
  6. `CMakeLists.txt`：`mvp_core` 新增绘制器两个文件。
- 规模：`opengl_video_renderer.cpp` 6425→5562 行，`d3d11_video_renderer.cpp` 3863→2984 行，绘制器 .cpp 886 行。
- 验证（AI 执行，不弹窗）：Debug/Release 构建 0 警告 0 错误；非播放 CTest 两配置 11/11。
- 未验证（按用户决定不做截图基准）：字幕画面是否与修改前一致。自动测试（CTest、回归签名、17 样本）不检查字幕像素，需用户在 OpenGL 与 D3D11 下人工查看：普通字幕、多行与上/中/下对齐、`\pos` 定位、旋转与缩放、矩形与矢量裁剪（含反向）、矢量绘图字幕、位图字幕（PGS/DVB）、卡拉 OK 高亮、描边、阴影、背景框（BorderStyle=3）、淡入淡出与样式过渡。
- 改动前快照：`tmp/t40/snap`（两个渲染器与 CMakeLists.txt）。

## T40 OpenGL/D3D11 渲染器按职责拆分文件（2026-12-08）

- 需求：T40b 后 `opengl_video_renderer.cpp` 仍 5562 行、`d3d11_video_renderer.cpp` 2984 行，用户要求降到 2000 行以下。纯搬移，不改函数体。
- 修改：
  1. 两个渲染器原匿名命名空间中的辅助类型、函数、常量（含 GLSL 着色器源码）移入私有头，分别放在 `vp::render::gl_detail` 与 `vp::render::d3d11_detail`。两边有同名但内容不同的定义（控件布局常量、`transferName`、`compileShader` 等），使用各自的命名空间以免链接时被当成同一实体。移入头文件后，函数加 `inline`（`static` 改为 `inline`），OpenGL 的全局函数表 `GlFunctions g_gl;` 改为 `inline` 变量，保证多个 .cpp 共享同一份。
  2. `Impl` 类定义移入私有头，成员函数按职责分到多个 .cpp：
     - OpenGL：`opengl_renderer_internal.h`（GL 加载、色彩管线、着色器源码，727 行）、`opengl_platform_support.h`（`_WIN32` 下的原生 D3D 互操作、输出绑定、诊断、GDI 表面，以及非 Windows 的替代实现，1225 行）、`opengl_video_renderer_impl.h`（484 行）、`opengl_video_renderer.cpp`（初始化、渲染循环、纹理上传、输出色彩、对外转发，1152 行）、`opengl_overlay.cpp`（字幕纹理、OSD、控件，1092 行）、`opengl_input.cpp`（事件与控制请求，486 行）、`opengl_native_interop.cpp`（诊断与原生 D3D/WGL 互操作，440 行）。
     - D3D11：`d3d11_renderer_internal.h`（994 行）、`d3d11_video_renderer_impl.h`（250 行）、`d3d11_video_renderer.cpp`（设备、交换链、着色器、HDR、渲染、对外转发，1382 行）、`d3d11_input.cpp`（事件、控制请求、叠加层状态与诊断，382 行）。
  3. 切分点都在预处理深度 0 处，并连同函数前的 `///` 注释一起移动。
  4. `CMakeLists.txt`：在原有 `MVP_ENABLE_D3D11_RENDERER` / `MVP_ENABLE_OPENGL_RENDERER` 开关下登记新文件。
- 校验（脚本）：两个渲染器的所有原非空行均出现在输出中（`inline` 前缀与被移除的命名空间包裹行除外）；新增行只有文件头注释、include、命名空间包裹与 `using namespace` 声明。
- 结果：项目中不再有超过 2000 行的文件；超过 1500 行的只剩 `display.cpp`（1953）、`vulkan_video_renderer.cpp`（1807）、`ass_parser.cpp`（1772），均为单一职责，未拆。
- 验证（AI 执行，不弹窗）：Debug/Release 构建 0 警告 0 错误；非播放 CTest 两配置 11/11。
- 未验证：Linux 构建（`opengl_platform_support.h` 内保留了原文件的 `#if !defined(_WIN32)` 分支，未在 Linux 上编译）。
- 改动前快照：`tmp/t40/snap_t40b`（T40b 完成后的两个渲染器、两个共用头与 CMakeLists.txt）。

## T37~T40 统一验证（2026-12-08，用户授权 AI 执行会弹窗的测试）

- 全量 CTest：Debug、Release 均 18/18（`logs/t40-ctest-full-*.txt`）。
- 回归签名：`logs/after-T40-Debug.txt`、`logs/after-T40-Release.txt` 与 `logs/refactor-baseline.txt` 比对均 `SIGNATURE IDENTICAL`。
- 17 样本：`tools\run_all_checks.ps1` 退出 0，17 行无 FAIL（`logs/t40-samples.txt`）。
- T22 专项：`--frame-step-check`、`--screenshot-check`、`--forced-failsession-check 2200` PASS/0；`MVP_RENDERER_BACKEND=software` 下 `--screenshot-check`、`--seek-burst-serial-check` PASS/0。
- OpenGL 检查套件 `tools\run_opengl_checks.ps1`：25/25 PASS（OpenGL 原生与拷回播放、10-bit 拷回、立即呈现、交互压力、LUT 与 ICC 输出色彩、DirectWrite 自定义字体集、内嵌 ASS/文字/DVD/PGS 字幕 CLI 与播放、多矩形位图字幕压力、字幕延迟、字幕变换过渡、5 个 ASS 样式/卡拉 OK 裁剪/动画/矢量字体样本）（`logs/t40-opengl-checks.txt`）。
- 三后端：`--windows-backend-check` PASS（硬解/软解均 D3D11）；分别以 d3d11/opengl/software 运行 `--delay-adjust-check`（卡拉 OK 裁剪、矢量字体变换两个 ASS 样本）与 `--performance-log-check`，9 项全部 PASS，渲染器分别为 D3D11/OpenGL/SoftwareSDL。
- 音频/seek/HDR：`--d3d11-hdr-output-check`（HEVC 4K 6 声道）、`--numeric-seek-check`、`--paused-seek-serial-check`、`--close-reopen-serial-check`（VP9/Opus）PASS。
- `--4k-playback-check`（AV1 4K 8 声道 FLAC）与 `--high-bitrate-check`（100 Mbps H.264）FAIL：唯一不满足项为 `late_drops_ok`（判定要求迟到丢帧为 0，实际 1~5 帧），播放推进、音频初始化（8 声道经重采样为 2 声道输出）等其余项均通过。对照：在临时 worktree 构建 HEAD（`0ed7e81`，T37 之前）Release，各跑 3 次：HEAD 4K 丢帧 5/4/4、高码率 2/2/1；当前 4K 4/4/4、高码率 1/1/2，结果同为 FAIL。结论：既有现象（本机性能相关），非 T37~T40 引入；两项不在常规回归与 17 样本套件中。对照 worktree 与目录联接已删除。
- 待用户人工确认：OpenGL 与 D3D11 下字幕画面（T40b 改了字幕绘制结构，自动检查只验证流程与字段，不比较像素）。

## T41 版本号升级到 1.1.0 并重新打包（2026-12-08）

- 需求：T37~T40 重构完成后发布新版本。
- 修改：
  1. `CMakeLists.txt`：`project(... VERSION 1.1.0 ...)`；`MVP_VERSION_PRERELEASE` 默认值由 `rc2` 改为空（正式版），缓存中残留的旧值需显式 `-DMVP_VERSION_PRERELEASE=` 清除；`player_version` CTest 的期望版本正则由 `1\.0\.0` 改为 `1\.1\.0`。
  2. 新增 `docs/reports/V1_1_0_RELEASE_NOTES.md`（重构说明、已验证能力、已知问题）；`CMakeLists.txt` 的打包安装改为优先使用该文件，不存在时回退到 `V1_0_0_RC1_RELEASE_NOTES.md`。
  3. `README.md`、`README_ZH.md` 的版本描述同步为 `1.1.0`、无预发布后缀。
- 验证：
  - 配置输出 `Version: 1.1.0`；`--version` 输出 `Modern Video Player 1.1.0`；exe 资源 `FileVersion=1.1.0.0`、`ProductVersion=1.1.0`。
  - Debug/Release 构建 0 警告 0 错误；与版本相关的 CTest（`player_version`、`sdk_c_api`、`plugin_lifecycle`）两配置通过；全量 CTest 两配置 18/18。
  - 回归签名 Debug/Release 均 `SIGNATURE IDENTICAL`；17 样本退出 0、无 FAIL。
  - 发布包 `modern-video-player-1.1.0-windows-x64.zip`（86.8 MB，SHA256 `A379D204…7ACE72`）：文件清单含主程序、示例插件、SDL2 与 7 个 FFmpeg 运行库、`RELEASE_NOTES.md`（首行为 `# Modern Video Player 1.1.0`）；解压到独立目录、PATH 仅含系统目录时 `--version`、`--plugin-check`、`--probe-file` 均正常。

## 解密与提交记录（2026-12-02）

- 扫描范围：`git diff --name-only` + 未跟踪文件，共 38 项；其中 `doc.7z`、`SESSION_HANDOFF.txt` 按约定不提交，
  实际待提交 36 项（33 个源文件/头文件 + .gitignore + CMakeLists.txt + 本回溯文档）。
- 加密判定：仅按磁盘头 `%TSD-Header-###%`。加密文件 33 个；`.gitignore`、`CMakeLists.txt`、
  本回溯文档 3 个原为明文。
- 解密通道（验证逐字节往返一致，保留 CRLF）：`git hash-object -w --no-filters <file>` 取明文 blob →
  `git cat-file -p <hash>` 重定向到 `tmp/decrypt/<扁平名>.txt` → `git hash-object --no-filters <txt>` 校验哈希相等 →
  复制密文到 `encrypted-originals/<原路径>/<原文件名>` 并确认备份头仍为封装态 → 删除原文件 → `Move-Item` 落位 →
  复查落盘头非封装且哈希不变。
- 结果：33/33 成功，失败 0。逐目录：`include/app` 3、`include/diagnostics` 12、`include/platform` 1、`src/app` 4、
  `src/diagnostics` 10、`src/main.cpp` 1、`src/platform` 1、`tests` 1。
- 提交前复查：暂存 blob 共 36 个，首行均非 `%TSD-Header-###%`，无封装态进入提交；
  `git diff --stat` 解密前后一致，说明内容未被改写。
- 解密后验证：Debug/Release 构建 0 错误（Debug C4702 仍 79、Release 0）；回归 Debug `SIGNATURE IDENTICAL`；
  Release 首次出现 `forced-failsession-check` 报告行被异步日志插入中间的抖动（1141 行伪差异），重跑即
  `SIGNATURE IDENTICAL`，判定为既有日志并发抖动，非代码差异。
- 提交：`817495a 精简诊断与应用入口：拆分诊断模块、新增应用层库和播放流程模块`，已推送 `origin/main`
  （`01d4d6d..817495a`）。未提交：`doc.7z`、`SESSION_HANDOFF.txt`、`encrypted-originals/`、构建产物与日志。
- 追加（同日，用户要求“解密项目文件”）：复查发现另有 20 个未修改的已跟踪文件仍为封装态
  （`examples/playlist_consumer/main.cpp`、`include/app/playlist_inputs.h`、`include/core/playback_strategy.h`、
  `include/core/player_core.h`、`include/core/scheduler.h`、`include/diagnostics/screenshot_check.h`、
  `src/app/playlist_inputs.cpp`、`src/audio_player.cpp`、`src/config/settings_manager.cpp`、`src/core/playback_strategy.cpp`、
  `src/core/player_core.cpp`、`src/core/scheduler.cpp`、`src/diagnostics/output_color_checks.cpp`、
  `src/diagnostics/probe_report.cpp`、`src/diagnostics/screenshot_check.cpp`、`src/diagnostics/streaming_checks.cpp`、
  `src/diagnostics/subtitle_checks.cpp`、`src/diagnostics/subtitle_timeline_checks.cpp`、`src/render/renderer_factory.cpp`、
  `tests/abr_tests.cpp`），已用同一通道全部解密（20/20 成功），备份覆盖写入 `encrypted-originals/`（与既有备份同路径）。
  解密后 `git status` 无内容差异；全仓复查 764 个已跟踪文件、0 个封装残留；Debug 构建 0 错误。
  至此全仓工作区源码均为明文，但编辑器保存 `.h/.cpp` 仍会重新封装。
- 追加（2026-12-02，克隆目录解密）：用户从 GitHub 克隆到 `C:\Users\PVT01\Desktop\a\modern-video-player` 后发现 `.h/.cpp`
  均为封装态，要求解密。核查结论：
  1. 远端内容为明文。`origin/main = 5ad9b07`，树中 766 个文件、153 个代码文件中，`git grep -F '%TSD-Header-###%'`
     （不加 `-I`）命中 0 个；逐文件检查 153 个代码文件首行均符合源码特征；整页大小（8192 整数倍）代码文件 0 个；
     `raw.githubusercontent.com` 抓取 `src/main.cpp` 为 39204 字节、首行 `#include "video_player.h"`，与 blob `0a4da211` 一致。
     全树仅 3 个文档（`AGENTS.md` 等）含该字面量，属规则原文引用。
  2. 克隆目录密文为本机透明加密驱动在 git checkout 写入时的行为。实测（克隆目录内，测试文件已删除）：PowerShell 新建
     `.h/.cpp/.hpp/.c/.inl`（含 19KB）均为明文；`probe.txt` 重命名为 `.h` 仍为明文；复制已加密文件保持密文；
     git checkout 写出的 `.h/.cpp` 为密文。克隆后 `git status` 干净，说明 git 层内容未变。
  3. 历史审计：全历史 1086 个代码文件版本中，仅 `tests/core_clock_tests.cpp`、`tests/core_frame_queue_tests.cpp`
     两个版本（各 8192 字节）为封装态，由 `c309c82` 引入、`9560b11` 删除，当前树中已不存在；除这两个外无其他封装内容。
     这两个 blob 仍留在历史中，是否重写历史待用户决定（未执行）。
  4. 处理：按 12.5 同一通道解密克隆目录 153 个代码文件（77 个 `.h` + 76 个 `.cpp`），153/153 成功、失败 0；
     密文备份在克隆目录的 `encrypted-originals/`（153 项，已忽略）。解密后 `git status` 仍干净，全仓 764 个已跟踪文件
     0 个封装残留，文件大小与远端 blob 一致（`src/main.cpp` 39204、`include/app/cli_args.h` 1335、`src/app/cli_args.cpp` 6091）。
     该目录缺 `external/`（未解压 `external.7z`），不具备构建条件，未做编译验证。
