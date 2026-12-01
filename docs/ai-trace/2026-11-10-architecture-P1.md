# P1 共享库与入口拆分

## 需求转译
- 目标：完成 P1a 后逐项实施 P1b；当前迁出截图诊断，不改变播放业务或 CLI。
- 输入：当前 CMake 源列表、平台依赖、已有 Release 产物及媒体。
- 输出：mvp_core 静态库和原名称 exe，运行时文件与安装内容保持不变。
- 处理流程：基线检查 -> 拆构建目标 -> 静态契约检查 -> 用户手动构建 -> 新产物回归。
- 验收标准：核心不含 main/RC；exe 链接核心，宏和依赖正确传递；新构建和原命令通过。
- 不在范围内：其他诊断迁移、P1c-P1d、控制线程、资源所有权代码、API/CLI/日志协议修改。
- 待确认项：P1a及P1b截图迁移的Windows双配置构建与对应回归完成，其他诊断迁移、Linux与打包未执行。

## 修改前流程
- 当前行为：全部业务源和 main/RC 直接组成单一 exe。
- 问题或差异：其他测试目标无法复用业务编译目标；拆分时若仅保留 exe 编译宏会影响核心。
- 根因与证据：VS Code read_file 读取仓库 CMakeLists.txt 的 MVP_PLAYER_SOURCES、
  target_compile_definitions、平台 target_link_libraries、POST_BUILD 和 install/CPack 规则。
- 工作区：既有用户改动及 build-vs2022-x64 产物保留，不清理缓存或文件。

## 修改内容
- 后续P1b列表项：runEmbeddedSubtitleListCheck从main完整迁至已有subtitle_checks模块，
  复用现有声明头和构建注册；只替换唯一CLI调用，不改打开/列轨/计数/选择/关闭与报告流程。
  命令仍为--embedded-subtitle-list，媒体可打开即列表诊断成功；无字幕不等于失败。
- 后续P1b：新增include/diagnostics/subtitle_checks.h与src/diagnostics/subtitle_checks.cpp，
  将runLibassShapingCheck完整迁出main，应用目标注册新源；CLI仍使用原参数与0/2退出码。
  不改底层probe或报告字段，不新增执行分支，保留现有日志输出。
- 修改文件：CMakeLists.txt、src/main.cpp、include/diagnostics/screenshot_check.h、src/diagnostics/screenshot_check.cpp、本文。
- 修改内容：业务源/头归静态库，main/RC 归 exe；核心 PUBLIC 传播 C++17、宏、头路径与链接依赖。
  MSVC 编码选项同时应用两个实际编译目标；插件、DLL 拷贝与 install/CPack 保持原规则。
- 删除或替代的旧逻辑：替换业务源码直接编入 exe 的目标组织，不再重复编译业务源。
- 是否保留兼容逻辑：否；命令行未改变，无新旧双轨实现。
- P1b 首项：runScreenshotCheck 从 main 完整迁至 vp::diagnostics，main 只调用声明，
  CLI 仍为 --screenshot-check，成功/失败退出码仍为0/2；诊断源编入应用而非 mvp_core。

## 当前最终逻辑
1. 触发条件：用户运行 build.bat Release 或 Debug。
2. 执行步骤：配置生成业务静态库 -> exe 编译 main/截图诊断/RC 并链接核心 -> 原有运行时拷贝。
3. 分支与跳过条件：原后端条件编译和依赖探测保持不变。
4. 输出与副作用：新增中间静态库，不将其加入安装包；exe 路径保持不变。
5. 失败处理：沿用 CMake/build.bat 非零错误码，不隐藏依赖或编译错误。

## 日志设计
- 入口与出口：沿用 build.bat 的配置/编译/产物检查日志。
- 关键节点：CMake 新增中文目标归属摘要，标记 P1a。
- 跳过原因：后端禁用与依赖失败仍沿用原配置消息。
- 写入结果：由构建工具输出，未构建不能声称产物已更新。
- 异常与耗时：沿用工具输出，不改高频播放日志。
- 截图诊断为纯迁移，保留既有截图业务日志和报告字段，不新增诊断执行步骤或额外输出。

## 边界控制
- 已覆盖边界：业务源唯一归属、入口和 RC 归属、宏和第三方依赖传播、安装与插件规则保持。
- 不适用边界：没有修改图像、ROI、设备动作、协议、线程及资源生命周期实现。
- 未覆盖边界及原因：真实 MSVC 链接、Linux 构建、运行库加载、打包需构建和运行证据。

## 验证记录
- 自动验收补充：用户确认本轮直接构建例外后，CMake Tools完成默认播放器Debug/Release构建。
  两配置列表检查含ASS字幕隔离MKV均PASS/0（track_count=1，stream_index=2，supported_text=true），
  原无字幕媒体PASS/0、无效路径FAIL/2，关闭重开PASS/0。当前列表迁移验收通过。
  后续转入已授权R1/R2基础库，未继续迁移其他诊断，详见2026-11-10-reusable-libraries.md。
- libass迁移新产物验收：用户反馈双配置构建成功，Release时间18:05:10，
  SHA256=61E06F96AC25611612B094A9EC536E76A43EB786FE7BA3D042CEF75247F00AA1；
  Debug时间18:06:03，SHA256=0DFC9908645E9AB51E288B8B4E9D5376C3B209190B768F690B7153EA0A2B5982。
  运行原基线命令，两配置完整报告与前次一致，NonLinux、requires Linux、FAIL/2，Windows分支通过；Linux未验证。
- 字幕列表迁移前基线：Release执行--embedded-subtitle-list .\juren-30s.mp4，
  open_ok=true、所有轨道计数0、best_stream_index=-1、PASS/0；不存在的
  .\samples\__subtitle_list_missing__.mkv返回open_ok=false、计数0、索引-1、FAIL/2。
  修改后编辑器仍报include/C++17配置错误；补齐标准头，未用旧exe证明新源码。
  待用户Release/Debug构建后执行相同命令，并覆盖真实含字幕媒体的逐轨字段；当前没有声称通过。
  本项不改资源所有权、线程、配置、写入或字幕算法；沿用Demuxer日志及原报告，无新增行为日志。
- 字幕整形诊断迁移基线：修改前Release/Debug均执行--libass-shaping-check
  .\samples\subtitles\__migration_missing__.ass，均报告NonLinux、platform_ok=false、
  parser_supported_extension=true、其余初始化/输出标志false、计数0、
  error=libass shaping probe requires Linux、result=FAIL，退出2。
  修改后get_errors中CMake无错误，C++仍有既有include/C++17环境诊断，不能替代真实编译。
  待用户build.bat Release/Debug后对照全部报告；Linux成功路径不在当前Windows可验证范围。
  本项没有修改线程、所有权、文件写入或字幕算法；失败/不支持平台路径保持原逻辑。
- 基线产物：build-vs2022-x64/Release/modern-video-player.exe，1971200 字节，
  修改时间2026-11-10 17:09:34；SHA256=0F754C2CD4F1FF0EDB129ED29A67023BEAB52A60E6AD0EA7DED1CE62F19FBC98。
- 基线命令：--version 返回 1.0.0-rc2 且退出0；--probe-file juren-30s.mp4 --json 报告 PASS；
  --close-reopen-serial-check juren-30s.mp4 900 报告 PASS、退出0，两次会话 stale/非法迁移计数为0。
- 样本差异：samples/source/base_h264_aac.mp4 的探测为视频720p、未找到音轨，PARTIAL/退出2；
  不按名称假定有音频，不将此计入本轮修改回归，不修探测路径。
- 修改后执行方式：PowerShell 断言静态库/入口/RC/宏和两个平台链接分支；检查45个基础源的唯一性与存在性；git diff --check。
- 预期结果：契约通过；用户构建后版本和 close/reopen 与基线一致。
- 实际结果：上述静态断言通过，git diff --check 退出0；仅提示已有 AGENTS.md 换行符转换警告，该文件未改。
  用户反馈 Release/Debug 构建均通过。随后对两个新产物分别执行 --version、
  --probe-file juren-30s.mp4 --json、--close-reopen-serial-check juren-30s.mp4 900：
  版本均为1.0.0-rc2，媒体探测 PASS/退出0，关闭重开 PASS/退出0；second_rendered_ok=true，
  first/second_session_stale_total 和 first/second_session_illegal_transition_total 均为0。
- 新 Release：时间2026-11-10 17:22:13，SHA256=5A8FB6E03D0FF1C614D34CFC1234868760B4B2D1F25EE45BD66762E823DD4FA8。
- 新 Debug：时间2026-11-10 17:22:45，SHA256=95DD542821F0E1D0B5E414DB7AC970284443FE9437BF463730FD2A706C171D6C。
- 结论：P1a 的 Windows Release/Debug 构建（用户反馈）与新产物轻量运行回归通过；
  不代表完整 P0/P1 矩阵、Linux 或打包验证通过。
- P1b 静态检查：终端 git show 基线无法匹配函数，Get-Content 读取新源亦未匹配报告字段，
  自动比对未完成，不能标记通过。改用编辑器 read_file 读取 src/diagnostics/screenshot_check.cpp，
  完整明文可见；与本轮修改前编辑器读取的原函数对照，9个报告字段、800ms预热、3秒等待、
  10ms轮询、输入文件检查、暂停截图/停止关闭和合取判定保留。读取通道差异原因待验证。
- P1b 运行验收：用户执行 build.bat Release/Debug；收到构建结果后，对两个新产物执行
  --screenshot-check juren-30s.mp4（预期PASS/0且输出文件存在）和无效路径（预期FAIL/2），
  同时版本检查，记录生成截图路径；当前未执行，不用旧exe代替验证。
- P1b 编辑器验证：grep_search确认声明/定义/CLI调用各一个，CMake注册新源；get_errors对CMake和文档无错误，
  C++文件报告include路径缺失及C++17未启用，原有main的video_player.h/libavutil也无法解析。
  当前编辑器诊断不能证明实际编译结果；未修改编辑器配置或降级项目C++17语法，等待真实构建日志判断。
- P1b真实构建：用户提供Debug与Release完整成功日志，均编译main.cpp、screenshot_check.cpp并链接exe。
  日志有CMP0144/QUILL_ROOT策略警告、Vulkan依赖缺失而关闭后端；Debug另有main.cpp的C4702不可达代码警告。
  未据此认定警告由本次迁移产生，未抑制警告或扩大修改范围。
- P1b新Release：时间2026-11-10 17:29:18，SHA256=688B4CC0E2DBE2D5FFFC640ADEE9D006FB36616466949E2798C5B333B23DD8E0。
- P1b新Debug：时间2026-11-10 17:28:52，SHA256=8FF9C9BEAA8385B0695DC41D7A5B180C9D9E609BCE50AEA93B352C27D89D9F65。
- P1b运行实际结果：对上述两产物分别执行--version、--screenshot-check juren-30s.mp4，
  版本1.0.0-rc2/退出0；截图全部布尔报告为true、result=PASS/退出0。
  Release输出screenshots/screenshot_20261110_173000_188.ppm，Debug输出screenshots/screenshot_20261110_173001_646.ppm，
  均通过文件存在与非空检查，大小各6220811字节；生成文件保留，未清理用户目录。
  对不存在的samples/__p1b_missing_screenshot_input__.mp4，均报告result=FAIL/退出2。
- P1b结论：截图诊断迁移的Windows双配置构建与成功/无效输入契约通过；未验证PPM画面内容、Linux和其他后端矩阵，
  不代表P1b全部诊断迁移完成。此前自动源文本比对未完成的事实仍保留，不追记为通过。

## 修改历史
| 日期 | 修改内容 | 原因 | 验证结果 |
| --- | --- | --- | --- |
| 2026-11-10 | libass双配置Windows分支验收，继续迁移内嵌字幕列表 | 用户反馈构建成功并要求继续 | libass基线一致；列表新源码待构建 |
| 2026-11-10 | 用户人工确认截图正常后恢复迁移；迁出libass报告函数 | 用户授权继续架构优化 | 双配置旧产物基线已记录；新代码待构建 |
| 2026-11-10 | P1a 提取 mvp_core | 用户授权直接实施 | 基线轻量检查和修改后静态契约通过，待用户构建 |
| 2026-11-10 | 核验新 Release/Debug 产物并完成轻量回归 | 用户反馈两种构建通过 | 两配置版本/探测/关闭重开通过；P1b 尚未修改 |
| 2026-11-10 | P1b迁出截图诊断至应用侧独立源 | 用户要求执行下一步 | 编辑器核对已完成，终端自动比对未完成；待构建和运行 |
| 2026-11-10 | P1b截图诊断双配置运行验收 | 用户提供真实构建成功日志 | Release/Debug版本、截图PASS/0、非空输出和无效路径FAIL/2通过 |

## 遗留问题与风险
- 2026-11-10截图内容复核未通过：两张原PPM共享读签名均为P6、尺寸0 0、最大值255；
  FFmpeg无法解析尺寸，Pillow无法识别图片。编辑器不支持PPM预览，未获得有效画面，不能继续称截图内容正常。
  前述PASS只覆盖原诊断的存在性契约，不等于图片格式或内容有效，本次发现暴露该验收缺口。
- 根因证据：编辑器read_file读取src/core/player_core.cpp::captureScreenshotFrame，硬件路径令
  screenshot_source指向transferred_frame，sws_scale后av_frame_free释放该帧，稍后写PPM头仍访问
  screenshot_source->width/height，存在释放后访问。后续诊断迁移暂停；修复需独立审批和回溯。
- 拟修复范围（待用户确认）：在释放前固化有效尺寸，输出阶段不再解引用已释放帧；
  截图诊断增补PPM头/尺寸/像素载荷有效性验证，保留既有CLI与字段并增补中文关键日志。
  用户构建后验证D3D11VA与软件截图、失败输入，解码并实际查看新图；不得仅凭非空再次通过。
- 工具环境：为图像检查安装Pillow到系统Python3.13；安装工具报告与实际解释器初次不一致，
  经实际解释器pip安装后导入成功。未对原图剥离封装、修补头部或覆盖文件，未生成有效PNG。
- 未运行完整 P0 Release/Debug 回归矩阵；P1b仅迁移截图诊断，未继续其他领域。
- Linux、安装包、插件加载、全后端与完整业务回归未执行，不以本轮轻量检查替代。