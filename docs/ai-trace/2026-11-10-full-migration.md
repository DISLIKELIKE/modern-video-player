# 全阶段迁移持续回溯

## 需求转译
- 目标：完成P0、剩余P1、R3、P2-P8与DLL SDK，逐阶段保留行为证据，不伪造整体完成。
- 输入：既有实现、样本、回归工具及用户决策。
- 输出：基础库、应用边界、控制/硬解边界与SDK，配套构建和测试。
- 处理流程：本机基线 -> 基础库/测试 -> 入口与诊断 -> 配置/状态/资源 -> 协议设计 -> 控制/interop/SDK -> 回归。
- 验收标准：Windows VS2022 x64可用后端与本地/可生成样本；其余平台和缺失Vulkan明确未验证。
- 不在范围内：未经验证的跨平台承诺、覆盖用户改动、静默修改业务判定。
- 待确认项：异步控制具体完成/取消/关闭协议仍需按实际调用链细化，不根据一般授权虚构协议。

## 修改前流程
- 当前行为：P1a/R1/R2已完成，部分诊断迁出；主入口仍较大，ABR仍在内部核心源列表。
- 问题或差异：ABR不能独立消费；播放器缺少最小CTest，工具全量选择有空项异常。
- 根因与证据：编辑器读取CMakeLists.txt、ABR头/源、已安装包配置和本机脚本。

## 修改内容
- 修改文件：CMakeLists.txt、cmake/abr/CMakeLists.txt、cmake/playlist/MVPConfig.cmake.in、
  tests/abr_tests.cpp、examples/playlist_consumer相关配置/脚本/说明、.vscode/settings.json、本文。
- 修改内容：导出MVP::abr，原算法不变，内部核心链接同一目标；新增10项边界与版本CTest，复用测试作为外部消费者。
- 删除或替代的旧逻辑：删除核心直接编译ABR的重复源归属，唯一库提供实现。
- 后续切片：删除未发现运行调用的core/command.h、core/task_queue.h、core/frame_pool.h及frame_pool.cpp；
  保留活跃Display。renderer_factory的编译宏创建分支收拢为描述表，名称、Auto默认和未编译返回空保持。
  播放列表输入组装迁出main至app/playlist_inputs.cpp，M3U8加载失败回退和标题规则保持。
- 字幕诊断继续迁出：自动加载和指定轨道报告进入subtitle_checks，字段、文本归一化和退出码保持。
- 是否保留兼容逻辑：否；不复制旧算法，不新增隐含回退。

## 当前最终逻辑
1. 触发条件：根工程构建基础库，MVP_BUILD_PLAYER控制是否继续媒体工程。
2. 执行步骤：创建ABR/playlist；核心链接同一目标；开发组件导出对应CMake目标；应用入口引用app/playlist_inputs。
3. 分支与跳过条件：基础库模式不探测媒体依赖；BUILD_TESTING控制边界测试目标。
4. 输出与副作用：ABR独立头/静态库；开发文件不混入默认运行安装。
5. 失败处理：测试非零失败；不以旧exe证明新代码；明确区分工具失败与测试失败。

## 授权和设计决策
- 用户授权全部剩余阶段自动编码、构建验证，覆盖本任务AGENTS.md第13.2节人工构建要求，不修改AGENTS.md。
- 问答确认：允许异步控制API；DLL自有窗口、宿主显式泵事件、窄C ABI；仅本机Windows可执行范围验收。
- 这不是具体线程协议/接口集合已经通过审核的证据，P7/P8/SDK需在实施前冻结细节。

## 日志设计
- 入口与出口：ABR测试及消费者中文开始/完成/失败；基础库不强制依赖全局日志。
- 关键节点：边界用例数、构建目标和依赖归属。
- 跳过原因：平台/硬件缺失如实记录，不补造通过。
- 写入结果：显式开发组件安装与原运行组件分离。
- 异常与耗时：既有构建和测试工具记录，无逐帧新增日志。

## 边界控制
- 已覆盖边界：空候选、负带宽、无合适码率、非法码率、相同码率顺序、headroom上下限、双配置CRT和重定位。
- 不适用边界：本切片未改图像、硬件或并发实现。
- 未覆盖边界及原因：非有限浮点/溢出等既有算法问题未改，后续需求需单独核实；高风险阶段尚未实施。
- 知识库：cpp-qt技能已读，指定知识正文目录此前不存在，不声称读过；并发实现前必须补查LLFC主题笔记。
- 实际知识库路径已核实为C:/Users/PVT01/Desktop/ai-agents/ai守则/CppQt_KnowledgeBase；已读取AI编码指令、
  反模式清单、借用悬挂三道防线，以及LLFC条件变量队列/线程基础。采用RAII、借用不逃逸、显式退出责任原则；
  这些资料不是本工程并发正确性证明。

## 验证记录
- P0初始：17项格式CSV路径全部存在。run_all_checks.ps1使用Debug旧产物运行探测、强制FailSession和17格式回归，
  全脚本退出0；输出logs/full-migration-format-baseline.csv。这是原行为基线，不是新构建回归。
- 构建首次失败FTK1013，资源跟踪tlog缺少Unicode标记；未删除/改写资源。
  用cmake.buildToolArgs=/p:TrackFileAccess=false后默认Debug构建通过；错误的buildArgs分隔符尝试失败已纠正。
- ABR Debug/Release隔离库均构建通过，安装至r3-install后移动至build-playlist-sdk/r3-relocated。
  消费工程仅用MVP_DIR找新包，Debug/Release均构建通过；Release两个消费者直接运行退出0。
- CTest全量调用仍输出空项异常，列出测试后显式选择abr_boundaries退出0。
  消费工具实际使用Debug，首次因仅构建Release而找不到Debug/abr_consumer.exe；补建Debug后
  显式选择playlist_consumer_roundtrip和abr_consumer_boundaries，2项分别PASS，工具总退出0。
- 本机业务矩阵：windows-backend、seek-burst、paused-seek、frame-step、ab-repeat、delay-adjust、
  interaction-freeze均PASS/0；core-playback-behavior在Windows报告FAIL/2，但源码明确要求startup_platform=Linux，
  其余播放/状态/seek/progress/runtime字段均通过，按当前验收范围记为不适用，不修改测试伪造通过。
- P5工厂切片：Debug构建通过；windows-backend-check和renderer-fallback-check均PASS/0。
- P2清理切片：引用搜索未发现四个设施的运行调用/导出用途；读取条件变量和线程基础笔记后删除，
  Debug构建通过。Display未删除，SDL渲染器仍直接拥有它。
- P1b字幕切片：自动加载、指定有效轨道、指定无效轨道、无字幕媒体分别PASS/0、PASS/0、FAIL/2、FAIL/2，
  含ASS隔离样本轨道为stream_index=2。
- P1c入口切片：app/playlist_inputs.cpp接管M3U8识别、标题和输入组装；playlist-flow open_passes=5、
  sequence_ok=true、PASS/0；close-reopen PASS/0。
- 最新切片后P0回归：run_all_checks.ps1使用build-vs2022-x64/Debug产物，探测、FailSession和17项格式回归均退出0，
  输出logs/full-migration-format-after-slices.csv；显式CTest player_version和abr_boundaries均通过。
- P3来源审计：MVP_RENDERER_BACKEND、MVP_D3D11_DRIVER_HINT由playback_strategy读取；音频禁用、VAAPI设备、
  测试注入和软件发送开关由PlayerCore读取；HDR/LUT/ICC等由渲染器读取，CLI在main中通过ScopedEnvOverride覆盖。
  当前不直接统一为快照，避免破坏诊断注入、热更新和渲染器读取时机；先保持行为，下一小步只设计有效配置结构。
- P3有效配置小步：PlaybackPreferences新增可选renderer_override和d3d11_driver_hint；策略优先使用会话值，
  未提供时回退原环境变量，未改变现有CLI/诊断注入行为。该切片待构建和后端回归。
- P3矩阵：已新增docs/plans/CONFIGURATION_SOURCE_MATRIX_2026-11-10.md，记录来源、读取位置、生效时机、
  热更新和迁移边界；未把HDR/LUT/ICC强行改成初始化快照。
- P1d测试组织小步：默认播放器CTest新增player_probe_baseline和player_playlist_flow，均复用现有CLI报告契约；
  P4未做空分组抽象，先保留平面强类型快照并完成字段/调用方审计。
- P1d CTest验收：显式执行player_version、player_probe_baseline、player_playlist_flow、abr_boundaries，
  四项均PASS/0；CTest工具空选择问题通过显式测试名规避，不修改测试判定。
- 后端诊断矩阵：最新Debug产物的D3D11、OpenGL diagnostics均probe_succeeded=true、result=PASS/0；
  Vulkan compiled_in=false、runtime_available=false、result=FAIL/2，原因与CMake缺少Vulkan SDK一致，记为未验证/环境缺口。
- 结论：R3本机基础库双配置与安装重定位消费验证通过；P2清理、P5工厂切片、P1b字幕切片和P1c列表输入切片通过；
  P1d仅完成最小版本/ABR测试，P0全业务矩阵及其余阶段未完成。

## 当前阶段状态
| 阶段 | 状态 |
| --- | --- |
| P0 | 初始格式/FailSession基线通过，完整后端业务矩阵进行中 |
| R3 | ABR双配置安装消费与边界验证通过 |
| P1d | 最小测试注册完成，后续模块测试未完成 |
| P1b | 截图、libass、字幕列表、自动加载、指定轨道已迁移；后端/性能/流媒体仍在main |
| P1c | 播放列表输入组装已迁移；CLI/配置/播放循环仍在main |
| P2 | 四个孤立设施已删除；历史文档引用未改，Display保留 |
| P5 | renderer_factory描述表切片完成；decoder工厂和平台能力仍未改 |
| P1d | 版本/探测/播放列表流/ABR边界CTest完成并通过；更大业务矩阵仍由脚本覆盖 |
| P3 | 完成来源审计；有效配置快照尚未实施 |
| P4 | 平面强类型诊断字段审计完成；未做无收益分组套壳，保持兼容字段 |
| P6 | Worker/Scheduler/PlayerCore退出与状态调用链审计完成；资源模块拆分未实施 |
| P7 | 异步控制方向已确认，协议草案已写；命令邮箱/完成回执/取消未实施 |
| P8 | D3D11/OpenGL诊断通过；Native视图和同步生命周期未实施 |
| SDK | 自有窗口/显式泵事件/窄C ABI方向已确认，DLL未创建 |

## 修改历史
| 日期 | 修改内容 | 原因 | 验证结果 |
| --- | --- | --- | --- |
| 2026-11-10 | 全阶段授权、R3与最小测试入口 | 用户要求连续实施 | R3本机验证通过，其余阶段见状态表 |

## 遗留问题与风险
- 全阶段尚未完成，缺失能力或环境不应被解释为通过；原有编译警告保留。
- 软件截图未覆盖；Linux/macOS/Vulkan不在当前本机可用验收能力内。
- P7异步控制协议、P8硬解互通生命周期、DLL C ABI仍未实现；需按已确认宿主窗口/泵事件方向冻结具体接口。
- P1b剩余后端/性能/流媒体诊断仍在main，因依赖平台辅助和报告契约，下一步需按领域接口设计后迁移，
  不将单纯搬函数当作完成P1b。

## T1-T6 缺陷修复（2026-11-14，依据 docs/plans/NEXT_OPTIMIZATION_FOR_GPT_2026-11-11_DETAILED.md）
- 授权：用户要求直接按细则修改代码；沿用此前对AGENTS.md第13.2节的构建例外授权。
- 基线：logs/baseline-T1-T6.txt（旧Debug产物，12项检查）；结果：logs/after-T1-T6.txt。
- T1 控制点：src/core/player_core.cpp::decodeVideoFrame。删除 MVP_SOFTWARE_VIDEO_SEND_OFFTHREAD 离线程发送分支
  （超时后detach线程写已销毁栈变量并无锁使用video_codec_ctx_），只保留 avcodec_send_packet 直接调用。
  main.cpp的独立--software-video-send-probe未改。删除的旧逻辑：该环境变量不再生效。
- T2 控制点：src/main.cpp::detectProbeStreams。av_find_best_stream返回负错误码时归一为-1；
  新增CTest player_probe_missing_audio。基线"stream": -1381258232 → 修改后 "stream": -1，overall仍PARTIAL、退出码仍2。
- T3 控制点：PlayerCore::emitPositionChanged。last_position_emit_tp_改为std::atomic<int64_t> last_position_emit_ms_，
  以compare_exchange_strong节流；构造时store(nowSteadyMs())、帧步进时store(0)强制发出，保持原两处语义。
- T4 控制点：Scheduler::runProtectedLoop。新增setFatalCallback；预算耗尽running_=false后调用回调；
  PlayerCore注册回调走handleRuntimeFailure(FailSession)。已核实该路径只armDeferredFailSession+requestStopAsync、不join自身。
- T5 控制点：AudioPlayer::play。AudioChunk数据拷贝移到锁外，pts计算与入队仍在锁内；仅paused_为false时恢复设备。
- T6 控制点：SettingsManager::saveIni/loadIni。写.tmp→flush并检查→MoveFileExW(REPLACE_EXISTING|WRITE_THROUGH)；
  按键排序写出；读取时去UTF-8 BOM；失败输出中文LOG_WARNING。[section]忽略行为未改。
  过程问题：首次替换锚点误命中导致saveIni插入到loadIni循环中、构建失败；已重写该段并复核整个文件后构建通过。
- 构建：Debug（CMake Tools）=0；Release（build.bat Release）=0，Release产物时间2026-11-14T10:41:34。
  注：CMake Tools切换Release时实际仍构建Debug，Release产物未更新，故改用build.bat验证。新增告警0，原有C4244=2、main.cpp C4702保留。
- 验收：12项检查退出码与基线完全一致；报告键集合逐行一致（KEYS IDENTICAL）；
  MVP_RENDERER_BACKEND=software下seek-burst PASS/0；CTest player_version/probe_baseline/playlist_flow/
  probe_missing_audio/abr_boundaries 5/5 Passed；Release产物close-reopen/seek-burst/forced-failsession PASS/0，探测输出stream=-1。
  配置检查在独立临时目录运行PASS/0，结束后目录无.tmp残留。
- 未验证项：T4预算耗尽路径无注入手段，未实际触发；T5暂停后声音立即停止需人工确认；T6写入失败分支未注入验证。
- 遗留问题：SettingsManager仍忽略[section]；Release构建时CMake Tools buildArgs切换不生效（工具层面，非源码）。