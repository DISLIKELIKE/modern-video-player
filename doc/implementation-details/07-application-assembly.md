# 应用入口与服务装配实现

## 1. 所属代码

- 应用入口：[src/main.cpp](../../src/main.cpp)
- 配置：[include/config/settings_manager.h](../../include/config/settings_manager.h)、[src/config/settings_manager.cpp](../../src/config/settings_manager.cpp)
- 热键：[include/input/hotkey_manager.h](../../include/input/hotkey_manager.h)、[src/input/hotkey_manager.cpp](../../src/input/hotkey_manager.cpp)
- 播放列表：[include/playlist/playlist_manager.h](../../include/playlist/playlist_manager.h)、[src/playlist/playlist_manager.cpp](../../src/playlist/playlist_manager.cpp)
- 日志：[include/logger.h](../../include/logger.h)、[src/logger.cpp](../../src/logger.cpp)

## 2. main 的正常播放装配

main 当前同时承担 CLI、设置加载、诊断命令和正常播放 composition root。正常路径大致为：

1. 解析播放文件和 CLI 覆盖项。
2. SettingsManager 加载 `config/player_settings.ini`。
3. 构造默认 HotkeyManager，并应用配置映射和冲突检查。
4. 创建 PlaylistManager，装入命令行文件或本地播放列表。
5. 创建 VideoPlayer，设置 renderer、硬解、音量、倍速、delay 和字幕策略。
6. 对当前条目执行 `open()`。
7. 加载 CLI 字幕或同名外挂字幕。
8. 执行 `play()`，循环 `pumpEvents()` 并消费 next/previous/open-file/quit 请求。
9. EOF 或用户切换后 stop/close，进入下一条目。
10. 退出时保存可持久化设置和播放列表索引。

新增功能时应避免继续扩大 main。可复用的 CLI 解析、应用会话控制或诊断 runner 可以逐步拆到独立模块。

## 2.1 操作的数据类型与设计作用

| 类型 | 主要数据 | 设计作用 |
| --- | --- | --- |
| `AppSettings` | 音量、速度、delay、renderer、硬解、字幕和播放列表偏好的值集合 | 在 main 中形成一次解析后的应用配置快照，避免业务代码反复读取字符串 key |
| `SettingsManager` 内部 map | `unordered_map<string,string>`，typed getter 返回 optional | 磁盘格式保持简单，类型转换失败可与“未配置”统一回退默认值 |
| `PlayerAction` | 播放、seek、音量、字幕、章节、列表、全屏等枚举 | 把物理按键和播放器语义解耦，renderer 只上报动作，不直接操作 PlayerCore 状态 |
| Hotkey 映射 | action 到 SDL key code 的 map | 支持配置替换和冲突检测，同时保持事件查询成本低 |
| `PlaylistItem` | URI、title、duration 秒、width/height、codec | 使用拥有型条目承载本地文件或 URL，播放列表不依赖调用者字符串生命周期 |
| `vector<PlaylistItem>` | PlaylistManager 独占，可返回 const reference 只读查看 | 保持顺序、索引和排序操作简单，适合由单一控制线程管理 |
| 消费式输入请求 | renderer 内部 bool/path/seek 请求，`consume*` 读取后清除 | 将窗口事件安全地转成“一次执行”命令，防止同一按键在每次 pump 中重复触发 |
| Logger category/severity | 字符串类别与 `LogSeverity` 枚举 | 统一跨组件日志过滤和后端路由，不让业务模块依赖 Quill 具体类型 |

应用服务大多采用拥有型值对象且不加内部锁，是因为它们设计为 main/控制线程单一所有。这样实现简单、状态变化容易推理；如果未来迁移到独立 UI 线程，应在边界增加命令队列，而不是直接让这些容器多线程共享。

## 3. SettingsManager 实现

SettingsManager 是无 section 的 `key=value` map。load 逐行去除空白和注释后分割；typed getter 做转换并在失败时返回默认值；save 重写整个文件。

重点边界：

- 不保留注释和原始顺序。
- 保存不是原子临时文件替换，异常中断可能留下不完整文件。
- 默认路径相对当前工作目录。
- 服务本身无锁，应由单一应用线程拥有。
- main 保存的部分值来自启动时 AppSettings，而不是从播放器查询最终运行值；未来加入运行时 UI 后需建立明确 settings state owner。

## 4. HotkeyManager 实现

HotkeyManager 保存 action 到 SDL keycode 的映射，支持 token 解析、默认映射、冲突检测和事件查询。main 应用配置后，如果发现重复绑定，可能整体回退默认映射。

Renderer 读取窗口事件并转换为消费式请求，PlayerCore::pumpEvents() 执行实际动作。新增 hotkey 需要同时修改 action、默认值、配置 key、renderer 输入和用户文档。

## 5. PlaylistManager 实现

PlaylistManager 使用 vector 保存条目和当前索引，提供 add/remove/sort/next/previous，以及本地 M3U8 导入导出。它不提供内部锁，应只在主控制线程修改。

本地 `.m3u8` 在此表示简单 M3U 播放列表，不是 HLS manifest。相对条目若没有基于 playlist 文件目录重新解析，会依赖当前工作目录；跨目录启动时需重点验证。

## 6. Logger 初始化

Logger 读取 `config/logging.conf` 和 `MVP_LOG_*` 环境覆盖。Quill 可用时创建异步控制台与滚动文件；失败时回退标准流。

高频 decoder/render/audio 路径应使用采样、聚合或 diagnostics snapshot，不能逐帧同步格式化日志。没有 Quill 的构建也要验证日志级别和配置行为。

## 7. 诊断 CLI 与生产路径

main 中存在大量 renderer、字幕、插件、streaming、格式和性能检查。文档和代码审查时要区分：

- 正常播放一定执行的装配。
- 仅特定 `--*-check` 参数执行的诊断。
- 为 gate/canary 服务的预期失败路径。

插件和自定义 streaming 组件主要属于第二类；不要因为 main 有调用就认为它们已进入正常播放器生命周期。

## 8. 修改时重点检查

- CLI 覆盖、配置默认值和运行时变更的优先级。
- 从不同工作目录启动时配置和 playlist 相对路径。
- 保存设置时读取的是最终运行状态还是启动快照。
- 播放列表切换是否完整 stop/close 上一条目。
- renderer 输入请求是否只由控制线程消费一次。
- 诊断命令是否意外初始化正常播放资源或修改用户设置。
- main 新增逻辑是否应下沉为可测试组件。
