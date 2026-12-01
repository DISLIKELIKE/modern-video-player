# 架构优化编码任务卡

## 共用执行合同

先读 AGENTS.md、执行总纲和验证手册。每次只领取下面一个小步骤，完成后停止交付审计。
文件名为现有控制点或建议的新归属，实际新类型签名须先提交 Claude 审核。
各任务均要求：输入来自当前源码/基线，输出为该步骤变更与验证证据；
入口 -> 校验 -> 执行 -> 记录结果 -> 结束，失败立即停止当前步骤，不继续叠加修改。
每阶段维护 docs/ai-trace/2026-11-10-architecture-PN.md，包含 AGENTS.md 第8节全部栏目。
每次开始检查 git status，不覆盖用户改动；新增流程中文日志带阶段、会话或命令追踪信息，
高频帧处理不逐帧打印。每项验收都包含构建、对应回归和回溯更新，未执行不得写通过。

## P0 基线与构建入口

- 控制点：build.bat、CMakeLists.txt、tools/run_all_checks.ps1，现有 CI 和门禁。
- 小步骤：① 用户构建 Release/Debug；② 记录命令列表与机器/样本/后端；③ 执行最小回归，列明原有失败。
- 验收：构建退出码、exe 时间戳、依赖加载与诊断返回码可追溯，原资源模板未变。
- 不在范围：删除缓存、杀编译进程、下载或升级依赖、修改旧门禁判定。
- 后续全部阶段依赖 P0；无样本或无新产物即标记阻塞，不能用旧 exe 证明新源码。

## P1 先共享库，再拆 main

- 控制点：CMakeLists.txt 的 MVP_PLAYER_SOURCES、target_compile_definitions、target_link_libraries、
  POST_BUILD、安装/打包；src/main.cpp 的 main/printUsage/诊断与播放循环。
- P1a：业务源归入 mvp_core 静态库；exe 仅保留入口相关源，Windows RC 仍属于 exe。
  把正确的编译宏、/utf-8、第三方 include/link 需求赋给实际编译对象，不能只给 exe。
  plugin、DLL 拷贝、generated 头与 install/CPack 产物保持有效；不顺便全面重写 CMake。
- P1b：诊断按领域迁到 src/diagnostics，声明头只暴露最小分发接口；
  main 继续接收现有 --*-check 参数并调用迁出的唯一实现。
  这保留的是现行 CLI 契约，不是新旧两套实现；不新增 mvp_diag 双入口。
- P1c：把 CLI 解析/应用配置/播放列表循环分别迁出，每次只搬一个领域，不同时改解析算法。
- P1d：include(CTest)，BUILD_TESTING 控制测试；先注册 --version 和一个不依赖硬件的纯逻辑用例。
  可复用现有检查作为集成测试；新增 mvp_tests 只为已有 exe 无法独立验证的逻辑。
- 验收：既有脚本无需换 exe 或参数；版本/帮助、退出码、报告字段不变；
  核心可被测试目标链接且没有 main 符号冲突，Release/Debug 和现有平台 CI 通过。
- 不在范围：线程、同步、后端选择、输出格式变化；不引入泛化测试框架或重复诊断实现。

## P2 清理确证无用代码

- 控制点：core/command.h、task_queue.h、frame_pool.* 与所有调用、构建列表、导出头、脚本。
- 小步骤：① 每个候选记录全仓引用及安装/公开接口用途；② 一次只删除一个有确证的设施；
  ③ 更新相应构建列表与失效说明。
- 验收：无悬空引用，相关构建和回归通过。P7 不得为了将来可能用到而保留死实现，届时重新设计。
- 不在范围：Display；它是 SDL 活跃依赖。外部消费者未知时先确认，不能静默删公开 API。

## P3 有效配置与偏好归属

- 控制点：SettingsManager、main 的 AppSettings/PlaybackCliArgs、VideoPlayer 偏好缓存、
  PlaybackStrategy 和各后端 getenv。
- P3a：列表列出每一项默认值、CLI/INI/环境来源、现有优先级、读取时机和热更新能力，先审批冲突。
- P3b：只迁一组后端选项到强类型有效配置；在原生效边界生成快照并注入。
  会话初始化快照与允许热更新项分开，不能以不可变快照取消已支持的 LUT/输出状态刷新。
- P3c：建立单一偏好拥有者；区分持久偏好与会话实际状态，失败回退不能覆盖用户偏好。
- 验收：无覆盖/单来源/冲突/非法值/关闭重开/热更新矩阵与原行为一致；有效值和来源可诊断。
- 不在范围：擅定新的优先级或废弃环境变量；去掉后端读取时必须让原入口走新的唯一路径。

## P4 强类型分组诊断

- 控制点：core::DiagnosticsSnapshot、render::RendererDiagnostics、getDiagnosticsSnapshot、
  日志序列化、main 的报告、tools 的字段断言。
- 小步骤：① Core/Queue/Decoder/Renderer 子快照；② 后端专有结构移到所属边界；
  ③ 单一序列化出口映射到既有报告键。
- 验收：既有报告键、值类型、重置时机、累计语义不变，测试覆盖 snapshot/reset；
  快照锁顺序可审计，不在持锁状态调用外部回调。非跨模块一致快照不得假称同一时刻状态。
- 不在范围：全面动态注册表、字符串替代枚举、删除门禁依赖字段、改变 ABI 而不审调用方。

## P5 工厂描述表

- 控制点：renderer_factory、decoder_factory、platform_capabilities、playback_strategy。
- 小步骤：① 描述符集中编译可用集合与创建函数；② 运行时 probe 仍独立；③ 策略消费描述符。
- 验收：Auto/显式指定、后端未编译、probe 失败、初始化失败时的候选顺序与原因完全一致。
  编译宏仍保护平台头文件和源列表，不强求“所有 #if 消失”。
- 不在范围：动态插件化、变更平台默认值、扩大硬解支持集合、隐藏失败。

## P6 状态归属与资源模块拆分

- 前置：核实 C++/Qt 知识库，读实际相关所有权/Pimpl 笔记；涉及锁/退出再读 LLFC 对应主题。
- 控制点：PlayerCore::CoreStateSnapshot/transition*/makeSchedulerControlSnapshot、Scheduler、
  initDecoders/releaseDecoders、sws/swr、字幕、截图与章节调用点。
- P6a：逐项建立 Core/Scheduler 状态语义与读写方表，完全同义才共享枚举；
  否则显式适配。区分公共 PlaybackState、会话状态、运行状态与管线阶段，不强并成一个枚举。
- P6b：一次只提取 VideoDecoderSession 或 AudioDecoderSession：资源随 RAII 对象释放，
  时间线 serial、EAGAIN、drain/flush、硬帧和转换行为保持；Core 只编排。
- P6c：一次只提取 SubtitleController 或截图/章节等内聚职责，按实际资源与线程依赖决定分组，
  不先发明一个承接杂项的巨型 PlaybackFeatures。
- 验收：失败打开、seek、暂停 seek、EOF drain、close/reopen、硬件回退及字幕/截图回归。
- 不在范围：新增控制线程、移除仍必要的锁、改变回调所在线程、公开原始资源所有权。

## P7 控制串行化：必须独立设计审批

- 本卡目前是设计门禁，不是可直接编码的最终线程协议。
- 输入：P6 后真实调用链、事件线程与渲染亲和性、回调位置、API 同步语义、锁顺序图。
- P7a Claude 输出 ADR：控制所有者用现有事件线程还是专用线程；列每个方法投递方/执行方/
  完成条件/失败返回/回调分发方/等待边，用户确认后 DeepSeek 才能编码。
- 必须冻结：有界邮箱满时拒绝策略、关闭后拒绝、SessionId/CommandId、命令完成回执、
  stop/close 优先级、排队取消和执行中取消、线程退出与资源销毁顺序、回调重入策略。
- 同步 API 不自动异步化；控制线程不能等待自身，事件线程不能等待必须由自己执行的 GPU/窗口任务。
  长 I/O 须有可中断方案与明确超时语义，不以 detach、无界等待或捕获裸 this 规避生命周期。
- P7b 最小原型：只迁一个低风险控制请求，加关闭握手与测试，再逐个迁控制入口。
- 验收：并发 play/pause/seek/stop/close、队列满、回调触发控制、执行中退出、重复关闭、
  慢 I/O、旧会话命令晚到均有确定结果和有界完成时间；serial 防线仍保留。
- 日志：投递/接受/拒绝/开始/完成/取消/超时，携带 CommandId、SessionId、TimelineSerial 和耗时。
- 不在范围：单线程解码全部媒体、取消所有 mutex、默认合并 seek、未经确认改 API。

## P8 硬解互通类型化

- 控制点：IVideoRenderer::nativeDeviceHandle/supports*、PlayerCore 硬件上下文初始化、
  D3D11/OpenGL 原生帧路径与回退策略。
- P8a：记录每个现有组合的设备/帧/context 拥有者、借用有效期、线程、同步栅栏、设备丢失路径；
  Claude 审批具体类型与生命周期协议后再编码。
- P8b：先迁一个已支持组合，替换 void* 约定，再迁下一组合；不创造尚不存在的后端。
- 验收：native/copy-back/filter 强制软件帧、像素格式不匹配、设备失败、关闭重开与 present 回归；
  无悬挂借用，候选与显式回退契约不变；无 GPU 环境就记录对应项未验证。
- 不在范围：GPU 重写、跨平台零拷贝承诺、P7 与 P8 同时修改生命周期。