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

## 修改历史
| 日期 | 修改内容 | 原因 | 验证结果 |
| --- | --- | --- | --- |

## 遗留问题与风险
（逐步追加）
