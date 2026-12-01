# 可复用基础库与SDK目标调整

## 需求转译
- 目标：把独立能力做成轻依赖静态库，SDK预留DLL接口，支持其他项目按需消费。
- 输入：用户确认及实际模块依赖。
- 输出：库边界、执行顺序、公开依赖及验收方案。
- 处理流程：核实playlist/ABR/字幕模型 -> 更新方案 -> 当前迁移验收 -> 按R1/R2小步实施。
- 验收标准：方案无隐藏媒体依赖，定义独立配置/安装/重定位消费；真实库交付需未来实际验证。
- 不在范围内：R3 ABR、DLL SDK、控制线程、其他诊断整体迁移、跨编译器ABI承诺。
- 待确认项：SDK宿主窗口、回调和销毁协议，后续专项审批。

## 修改前流程
- 当前行为：mvp_core内部静态库，顶层先探测第三方媒体依赖，公共头暴露内部类型。
- 问题或差异：不能只凭lib产物认定跨项目轻依赖复用已实现。
- 根因与证据：编辑器read_file读取playlist_manager头/源、adaptive_bitrate_selector头/源、
  subtitle_timeline.h及subtitle_parser.h，前两模块标准库依赖，字幕模型需再评估。

## 修改内容
- 当前实施文件：CMakeLists.txt、cmake/playlist/CMakeLists.txt及MVPConfig.cmake.in、build.bat、
  examples/playlist_consumer中的CMakeLists.txt/main.cpp/build.bat/README.md、.vscode/settings.json及本回溯。
- 实施：同一playlist_manager.cpp仅由mvp_playlist编译，MVP::playlist供核心和外部消费者链接。
  MVP_BUILD_PLAYER默认ON；OFF在媒体依赖、平台资源配置前返回。
  开发组件MVPDevelopment显式安装，库位于lib/Debug或lib/Release，公开头仅playlist_manager.h。
  包导出MVP::playlist，支持组件检查和版本检查；示例只通过find_package消费安装包。
- 修改文件：docs/plans/REUSABLE_LIBRARIES_AND_SDK_2026-11-10.md、架构执行总纲及本文。
- 修改内容：定义R1播放列表静态库、R2安装消费、R3 ABR候选和SDK设计门禁。
- 删除或替代的旧逻辑：移除mvp_core直接编译播放列表实现的源列表项，由同一基础库提供，未保留重复实现。
- 是否保留兼容逻辑：否；默认播放器构建保持是未来验收契约，不新增双轨实现。

## 当前最终逻辑
1. 触发条件：默认build.bat配置播放器；build.bat Debug或Release playlist配置独立基础库并安装。
2. 执行步骤：创建mvp_playlist；播放器ON时链接同一库，OFF时不探测媒体依赖。
3. 分支与跳过条件：开发文件只在显式安装MVPDevelopment时输出，默认运行安装不带头/静态库。
4. 输出与副作用：build-playlist-sdk/install为脚本默认SDK前缀；验证用relocated-multiconfig为已重定位双配置包。
5. 失败处理：脚本非零即停；消费示例报中文原因；不混用Debug/Release库，不隐藏CRT不匹配。

## 本轮构建授权
- 用户明确确认本次临时覆盖AGENTS.md第13.2节人工构建限制，范围为当前字幕列表验收与R1/R2。
  不修改AGENTS.md；通过Build_CMakeTools构建，未用终端编译绕过专用工具。
- CMake Tools最初使用旧build与MSBuild4.8失败，读取GetDiagnostics后新增工作区设置对齐VS2022 x64。
  最终恢复默认根工程/build-vs2022-x64、MVP_BUILD_PLAYER=ON、Debug构建，无消费测试配置残留。

## 日志设计
- 入口与出口：后续构建/消费程序记录中文步骤与结果，本轮无运行流程变化。
- 关键节点：基础库配置不得探测媒体包；消费端记录模块/版本/配置。
- 跳过原因：平台或依赖未提供时明确记录，基础库不得静默改用播放器依赖。
- 写入结果：后续安装/消费检查路径与返回码。
- 异常与耗时：后续验证记录，基础库不强制引入全局日志依赖。

## 边界控制
- 已覆盖边界：静态库与DLL区别、标准库/媒体依赖边界、安装头布局、CRT/ABI、默认运行包隔离。
- 不适用边界：本轮无图像、线程、设备和协议实现变更。
- 未覆盖边界及原因：外部消费实际配置编译、SDK ABI、跨平台及第三方许可待实现与发布前核实。
- 本地知识库：技能文件已读，指定正文目录此前不存在；不声称读取未获取笔记，本轮不设计资源协议实现。

## 验证记录
- 实现验收：默认播放器与独立基础库Debug/Release均由Build_CMakeTools构建成功。
  独立库配置显式禁用FFMPEG/SDL2/quill/Vulkan包查找且MVP_BUILD_PLAYER=OFF，仍构建通过。
- 安装重定位：双配置安装至stage-multiconfig后移动到relocated-multiconfig，原前缀不存在；
  消费工程仅指定新包路径并链接MVP::playlist，两配置均构建/运行成功，添加/排序/越界删除/清空/M3U8往返通过。
  Debug与Release dumpbin /dependents只有Windows/MSVC运行库，无媒体/播放器DLL。
- CTest：首次Debug消费测试1/1通过、工具退出0。后续两次工具同时输出用例通过和No tests were found，
  总返回-1；如实记录工具异常，不计为后续CTest完整成功。两配置exe直接运行均退出0作独立补充证据。
- 局部失败修复：消费缓存旧MVP_DIR导致Release误选旧Debug库，触发LNK2038；
  指定新MVP_DIR后同一Release构建通过，示例脚本同步显式传MVP_DIR，不加/NODEFAULTLIB掩盖问题。
- 默认运行安装：Release安装至runtime-install-check，包含exe/插件/媒体DLL，无include/lib目录，开发组件未泄漏。
- 播放器回归：双配置字幕列表无字幕媒体PASS/0、无效路径FAIL/2；
  ffmpeg以原视频和现有ASS字幕流拷贝生成隔离MKV，两个产物报告track_count=1、ASS、stream_index=2，逐轨标志正常，PASS/0。
  两配置close-reopen-serial-check结果PASS/0。
- 脚本帮助/非法模式退出码和git diff --check通过；构建配置文件编辑器诊断无错误。
- 当前结论：本次授权的字幕列表Windows验收与R1/R2实现及独立重定位消费通过；
  Linux/macOS、DLL ABI、所有诊断、ABR未实施；CTest后续工具异常仍保留，未声称无警告构建。
- 执行方式：文档编辑器诊断及链接搜索。
- 输入与环境：当前Windows仓库，保留用户工作区改动。
- 预期结果：方案文件存在、总纲引用正确，无代码变化。
- 实际结果：三份文档get_errors均未报告错误；总纲引用与新增方案路径一致。
- 结论：此处为最初方案阶段检查；当前实施与验收以本节前述“当前结论”为准。

## 修改历史
| 日期 | 修改内容 | 原因 | 验证结果 |
| --- | --- | --- | --- |
| 2026-11-10 | 用户授权直接构建，完成字幕列表验收及R1/R2 | 允许按范围自动推进 | 双配置构建/消费/重定位/播放器回归通过，CTest工具异常已披露 |
| 2026-11-10 | 增加基础库与SDK方案 | 用户确认轻依赖复用方向 | 文档检查通过；库实现未开始 |

## 遗留问题与风险
- 当前已交付同工具链可复用的播放列表静态库，不是完整播放器SDK；静态库仍要求匹配CRT/架构。
- Linux/macOS、完整播放器回归、软解截图、后续CTest工具状态未覆盖；原C4702/C4244和Vulkan缺失警告不在本轮修复。