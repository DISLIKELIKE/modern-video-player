# 架构优化验证与模型交接

## 构建与证据规则

用户在仓库根目录手动执行：

```powershell
.\build.bat Release
.\build.bat Debug
```

默认输出 build-vs2022-x64/Release 或 Debug/modern-video-player.exe。
脚本保留缓存，生成器不匹配时应失败并报 CMake 日志，不自动删目录。
不调用 auto_version；现有 CMake configure_file 从 cmake/version_info.rc.in 生成资源。
前提为 VS2022 C++ 工具链、工程指定 Windows SDK 和现有外部依赖；不自动安装缺失软件。
PATH 中优先寻找 CMake，未找到才使用 VS2022 Community 内置路径。
其他 VS 安装版本请先把可用 CMake 加到 PATH。参数只接受 Release/Debug，--help 不构建。

按 AGENTS.md 第13.2节，编码模型不得自行后台编译。构建交给用户，收集退出码与日志后再继续。
若环境强制指定 CMake Tools 的构建/CTest 工具，执行模型应遵守上层工具约束；
不得用终端绕过专用工具，也不得把文档中的人工命令当成 AI 自动构建授权。

验证新代码前记录源码状态、构建配置、exe 的绝对路径/时间戳/哈希、机器/GPU/驱动、样本路径与哈希。
旧 build/ 下的 exe 不是 build-vs2022-x64/ 下新产物的替代证据。

## 最小回归入口

下列命令来自当前 src/main.cpp 的 printUsage。先选择真实存在、含音视频且可 seek 的样本；
脚本不自动虚构 MEDIA。检查输出中的结论和进程退出码，超时记失败，不能只看有没有崩溃。

```powershell
$exe = (Resolve-Path '.\build-vs2022-x64\Release\modern-video-player.exe').Path
$media = (Resolve-Path '<填写真实媒体路径>').Path
& $exe --version
& $exe --probe-file $media --json
& $exe --core-playback-behavior-check $media 1800
& $exe --seek-burst-serial-check $media 6
& $exe --paused-seek-serial-check $media 4
& $exe --close-reopen-serial-check $media 900
& $exe --forced-failsession-check $media 2200
& $exe --performance-log-check $media 1500
```

这是人工逐条执行清单，不是会自动汇总失败的脚本；每条立即记录 $LASTEXITCODE 与实际报告。
对预期失败的注入场景按既有检查的成功契约判断，不把内部注入失败等同于回归失败。
运行测试可能创建日志、配置或截图，先核实输出目标，不能覆盖用户数据。

| 阶段 | 增补验证 |
| --- | --- |
| P1 | --version、usage/非法参数契约、--settings-persistence-check（隔离配置路径）、--plugin-check；已有脚本仍可调用 |
| P2 | 被删除设施相关调用编译及最小行为；证实不是仅未被当前平台编译 |
| P3 | 默认/CLI/INI/环境冲突；非法值；open 前后设置；热更新；新旧会话偏好一致 |
| P4 | snapshot/reset 单测、中文日志追踪字段、既有门禁报告键/类型/值语义 |
| P5 | --renderer-fallback-check、--windows-backend-check、各后端 diagnostics；按真实平台选择 |
| P6 | serial 基础集、--chapter-nav-check、--ab-repeat-check、--frame-step-check、--screenshot-check、字幕相关检查 |
| P7 | 新增无 GPU 的命令队列/关闭/重入测试，完整 serial 集与交互冻结检查；按 ADR 给出超时上限 |
| P8 | 各后端原生/回拷计数、present、输出颜色、滤镜阻断直通、设备失败、关闭重开 |

复用 tools/run_all_checks.ps1，先核实它要求的 ProbeFile/SamplesFile 与超时；
Windows 全门禁复用 tools/run_windows_ci_gate.ps1，传显式 ExecutablePath、ProbeFile、BuildDir。
不要为了通过重构随意修改门禁阈值或输出协议。
Linux 平台变更需对应 CI 的证据；本机 Windows 结果不能代表 VAAPI/macOS。
P1 加入 CTest 后再通过工程专用测试工具发现并执行已注册测试，不提前宣称已有 CTest 覆盖。

## 边界覆盖

- 必测：空路径/无效媒体、失败打开、纯音频/纯视频、EOF、重复 stop/close、暂停 seek、
  密集 seek、失败关闭重开、后端不可用、旧 serial 数据、日志开销与异常出口。
- 变更涉及图像时测：分辨率/格式变化、硬帧和软件帧、滤镜转换；涉及配置时测隔离路径/写失败。
- P7/P8 必测：线程亲和性、回调重入、队列满/空、退出唤醒、对象先后销毁、设备错误。
- 不适用：PLC/MES/工业剔除与相机 ROI，当前播放器重构不触及这些接口。
- 性能只做同机器同样本同配置前后对比，阈值由基线和审批方案确定，不能凭空承诺提升。

## 给 Claude 的提示词

```text
严格遵守 AGENTS.md。读取 ARCHITECTURE_OPTIMIZATION_2026-11-10.md、TASK_CARDS 与 VALIDATION。
这次只细化下一个尚未通过的最小任务，不跨阶段，不编码未批准业务变更。
读取控制点/调用方/相邻检查/当前 git 状态，纠正过时假设，列出允许改的文件和明确接口。
在对应 ai-trace 文档写目标、输入输出、流程、边界、日志、验证、审批项；
向 DeepSeek 输出带符号锚点的小步骤和可运行检查。涉及并发必须补读本地对应笔记。
P7/P8 协议或外部契约未冻结时先交设计审批，不声称可直接编码。
```

## 给 DeepSeek 的提示词

```text
严格遵守 AGENTS.md，只实施 Claude 已批准的当前任务卡小步骤。
先核实当前源码与 git diff，定位真实控制路径；若与方案矛盾，停下反馈，不猜测补齐。
复用既有日志与测试，新增关键中文日志但不逐帧打印。不得顺带重构、加旧逻辑回退或改门禁阈值。
第一个实质修改后立刻做最窄验证，失败先修当前步骤；不要继续扩大范围。
维护同一阶段回溯文档的当前最终逻辑、验证记录和历史。
不自行后台编译；提示用户 build.bat，收到最新产物后验证。未构建标记待构建，未运行标记未验证。
交付文件清单、行为差异、命令/输入/预期/实际/结论、剩余风险，等 Claude 审计后再领取下一任务。
```

## 审计交接清单

Claude 检查需求/代码一致、无越界、无双轨实现、日志有上下文、生命周期与等待关系明确、
测试针对新产物、预期失败与跳过理由真实。每阶段状态只可为未开始/设计待审批/编码中/
待用户构建/验证失败/验证通过；没有证据不得把“实现完成”当“阶段完成”。