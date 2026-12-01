# 可复用基础库与播放器SDK方案

## 需求转译
- 目标：其他C++项目可按需使用独立基础能力，无需链接整个播放器；播放器SDK后续预留DLL接口。
- 输入：现有源码、CMake、安装规则及当前架构任务。
- 输出：可单独构建/安装/消费的静态库目标、最小公开头、CMake包及后续SDK接口设计。
- 处理流程：当前字幕列表迁移验收 -> R1播放列表库 -> R2独立安装消费 -> R3 ABR模块 -> 后续SDK设计审批。
- 验收标准：基础库可在未提供FFmpeg/SDL/GPU依赖时单独配置；外部工程仅依赖安装前缀成功编译运行。
- 不在范围内：当前立即交付DLL、二进制跨编译器兼容、改变播放语义、修复基础模块既有行为、引入新插件系统。
- 待确认项：未来SDK宿主集成方式、ABI版本、回调/关闭协议；本轮不冻结，不阻碍独立基础库推进。

用户已确认“基础模块优先静态库，播放器SDK预留DLL接口”的方向。
本文件是执行方案，不代表基础库已实现。每个小步骤仍需验证，构建由用户手动执行。

## 依赖证据

通过编辑器read_file读取以下实际文件，未以原始字节不可读推断源码损坏：
- include/playlist/playlist_manager.h、src/playlist/playlist_manager.cpp：标准库容器、排序和文件I/O；无播放器、FFmpeg、SDL或日志依赖。
- include/streaming/adaptive_bitrate_selector.h、src/streaming/adaptive_bitrate_selector.cpp：标准库值类型和带宽选择算法；无HTTP下载依赖。
- include/subtitle/subtitle_timeline.h：依赖subtitle_parser.h，后者包含大规模样式/动画数据模型；尚不能当作小型独立组件承诺。
- CMakeLists.txt：当前mvp_core是内部静态库，根目录在创建目标前就执行媒体依赖探测，目录级include/link设置仍存在。

这些结论仅是依赖检查，不证明跨工程构建或运行通过。
cpp-qt技能已读取；其指定C:/Users/PVT01/Desktop/CppQt_KnowledgeBase此前编辑器读取和目录检查均不存在。
本方案不声称引用未读笔记，不改资源所有权与并发协议；SDK具体实现前须核实正确资料位置。

## 模块边界

| 目标（拟定） | 内容 | 公开依赖 | 不得携带 |
| --- | --- | --- | --- |
| MVP::playlist | PlaylistManager与PlaylistItem | C++17标准库 | FFmpeg/SDL/Quill/平台宏/播放器配置 |
| MVP::abr | AdaptiveBitrateSelector及值类型 | C++17标准库 | HTTP下载器/播放器/渲染器 |
| mvp_core（内部） | 现有播放会话及媒体/设备适配 | 目前仍有第三方需求 | 不宣称稳定SDK，不直接导出安装为公共API |
| 播放器SDK（后续设计） | 窄控制接口、状态/事件/错误 | 对外不暴露FFmpeg/SDL类型 | 直接导出PlayerCore、跨DLL隐式释放STL对象 |
| 应用诊断 | CLI、报告与回归入口 | 可消费上述模块 | 不成为基础库依赖 |

允许每个基础模块有自己的明确目标，不建立承接所有代码的万能common库。
静态库采用同工具链/运行库的源码重建契约，不承诺STL ABI跨版本一致。
对外“轻依赖”指无不必要的媒体/窗口依赖，不是没有标准库、文件系统或部署要求。

## R1 播放列表静态库

1. 先验收当前P1b字幕列表迁移，不同时改未验证的诊断与构建边界。
2. 新建独立模块CMake文件，复用原playlist_manager.cpp/h，不复制第二份实现或变更命名空间。
3. 从mvp_core源列表移除该cpp，由mvp_core链接新目标；因现有main使用此类型，传递需求须满足现有消费者。
4. 创建MVP::playlist构建树别名，公开C++17与最小include根；不挂播放器宏或依赖。
5. 根CMake在媒体包探测前建立基础模块并提供MVP_BUILD_PLAYER开关，默认ON保持原工程入口。
   OFF时跳过整个播放器/插件/媒体资源/媒体依赖配置路径，不简单配置完依赖后才关exe。
6. 禁止将现有QUILL/SDL目录级include/link需求倒灌基础模块；逐目标核实依赖隔离。
7. 不在此步骤顺带修正M3U8解析、保存、非法数字或排序行为，发现问题独立记录和审批。

验收：默认完整播放器Release/Debug构建与回归；基础库单独配置时无需外部媒体包，生成独立lib；
新源列表每个cpp只编译一次。不自动删除旧缓存，应使用隔离构建目录。
本步骤不调整全局CMAKE_CXX_FLAGS的其他既有行为，基础模块不得依赖其目录副作用。

## R2 安装与外部消费

- 用GNUInstallDirs、install(EXPORT)、CMakePackageConfigHelpers生成MVPConfig.cmake与版本文件。
- 包组件先只提供playlist，导出名固定为MVP::playlist；不把未完成组件放入默认导出。
- include使用BUILD_INTERFACE/INSTALL_INTERFACE，安装时保持playlist/playlist_manager.h相对布局；
  不安装整个内部include树，不泄露绝对源码路径、generated目录和外部依赖目录。
- 开发SDK安装与现有播放器运行包分离为明确安装组件，避免给现有CPack运行包额外塞入开发文件。
- 静态库按配置安装，导出正确的Debug/Release映射；调用者自行匹配CRT和工具链，不能混用假装兼容。
- 复用或新增最小消费示例，使用find_package(MVP CONFIG REQUIRED COMPONENTS playlist)，
  只链接MVP::playlist；不使用add_subdirectory仓库、不写原源码路径、不复制实现。
- 消费用例：添加/删除/排序与边界索引；M3U8往返写入独立临时目录，验证标题/URI/时长，检查返回值。
  不把现有读取器与写入器互相匹配视为通用M3U8标准正确性证明。
- 用户把安装前缀复制到另一目录，再配置消费工程，验证包可重定位；消费进程不加载媒体DLL。

基础库低层不强制初始化Quill/全局日志；验证程序或应用边界记录中文开始、结果与失败原因，
日志不能通过引入新的全局依赖破坏目标。I/O返回契约维持现状，修改错误API另提需求。

## R3 ABR与字幕候选

- R1/R2通过后再复用包导出机制增加MVP::abr，核心删除重复编译该cpp；不将streaming整个目录打包。
- ABR用例覆盖空候选、无合适码率、正常选择、非正码率、负带宽、headroom边界；记录既有行为而非偷偷改算法。
- 字幕时间线暂不拆：先统计SubtitleItem/样式/图片的传递类型与实际链接符号，决定能否单独提取数据模型。
- 不为了“库化”迁移线程、改变字幕生命周期或复制公共结构体形成双轨模型。

## SDK后续门禁

暂不创建空DLL或没有验收用途的导出层。先明确宿主是独立窗口还是嵌入窗口、
由谁泵事件、是否需要宿主帧回调，然后才能冻结接口。
拟采用opaque handle和窄C ABI；命名、函数集合尚待设计，不凭本文声明已具备可发布API。
必须定义ABI版本/结构体大小、字符串编码、错误码、配置能力查询、创建销毁配对、
回调线程/退订/重入、同步完成语义、关闭等待、DLL卸载顺序、异常不可跨ABI边界。
若需要返回内存，由同DLL提供配对释放或调用者提供缓冲；禁止跨模块默认delete/free约定。
FFmpeg/SDL依赖在SDK内部和部署清单中明确，不承诺DLL可无运行时依赖单文件运行。
许可证按实际第三方构建选项与分发形式核查，不因使用静态库/动态库而假定合规。
本节不是P7控制线程批准，不改变线程亲和性和原API语义。

## 验证和完成门禁

- 当前只输出方案，没有新库或DLL产物；不要求用户为本轮文档重新编译。
- 每项记录源码状态、配置/构建命令、产物标识、输入/预期/实际/退出码。
- 编码后遵守AGENTS.md人工build.bat构建；R1实施时为库模式增补明确构建脚本入口，
  消费示例也提供自己的build.bat，不让用户猜依赖路径或AI偷偷后台编译。
- 未完成独立消费与重定位之前，只能称内部模块库，不能称可供其他工程直接部署的基础SDK。
- Linux/macOS、二进制发布和SDK ABI验证按实际环境单独列项，Windows通过不替代其他平台。