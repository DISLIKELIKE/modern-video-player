# 应用服务组件

## 1. main 应用装配

文件：`src/main.cpp`。

main 是当前工程的 composition root，承担的职责明显多于简单入口：

- 解析播放文件、字幕选项和诊断 CLI。
- 加载 `AppSettings`，应用音量、倍速、后端偏好和字幕策略。
- 构建 PlaylistManager，恢复索引并处理上一项/下一项。
- 创建 VideoPlayer，驱动每个条目的生命周期和事件循环。
- 执行 renderer、字幕、流媒体、插件、格式和性能等自检命令。

新增用户功能时，应判断它属于播放核心、应用装配还是诊断 CLI。避免继续把长期业务逻辑堆积到 main；可复用策略应下沉到对应组件。

## 2. SettingsManager

文件：`include/config/settings_manager.h`、`src/config/settings_manager.cpp`。

SettingsManager 处理扁平 `key=value` 配置，提供字符串、整数、浮点和布尔读取，以及保存和 reload。默认配置位于 `config/player_settings.ini`。

主要设置类别包括音量、速度、音频/字幕延迟、硬解偏好、首选 renderer、播放列表恢复、字幕语言/forced/SDH 策略和热键。

限制：它不是完整 INI parser，不支持 section 语义、转义、引用、注释保留或稳定输出顺序。保存后可能丢失人工排版。配置路径是相对工作目录，安装和从其他目录启动时需要特别处理。

## 3. HotkeyManager

文件：`include/input/hotkey_manager.h`、`src/input/hotkey_manager.cpp`。

HotkeyManager 维护播放动作与键码映射，支持默认映射、配置 token 解析、冲突检测和动作查询。应用启动时先建立默认映射，再应用配置；非法 token 会被忽略，冲突可能使整套映射回退默认值。

Renderer 将平台事件映射为动作或请求，PlayerCore 消费请求。因此新增热键通常需要同时更新动作枚举、默认绑定、配置 key、renderer 事件映射和用户文档。

## 4. PlaylistManager

文件：`include/playlist/playlist_manager.h`、`src/playlist/playlist_manager.cpp`。

PlaylistManager 管理本地条目、当前索引、排序、前后切换以及本地 M3U8 导入导出。main 的播放循环消费 next/previous/open-file 请求，并在 EOF 后按策略切换条目。

这里的 M3U8 是本地播放列表语义，不等同于 streaming 目录中的 HLS manifest parser。相对路径、URL 基址和直播标签不能自动获得 HLS 语义。

## 5. Logger

文件：`include/logger.h`、`src/logger.cpp`。

Logger 提供全局分级和分类日志。Quill 可用时创建异步控制台和滚动文件后端；初始化失败或 Quill 不可用时回退标准输出/错误输出。配置文件为 `config/logging.conf`，环境变量 `MVP_LOG_*` 和 `MVP_LOG_CONFIG` 可覆盖部分设置。

日志属于跨组件基础设施。新模块应使用稳定 category，避免高频帧路径无节流日志。没有 Quill 的构建中，配置加载路径与功能可能受限，应单独验证。

## 6. SkinEngine

文件：`include/ui/skin_engine.h`、`src/ui/skin_engine.cpp`。

SkinEngine 当前保存主题变量并按 key 解析，是轻量主题骨架。没有生产调用把它绑定到窗口控件树、renderer 或完整布局系统，因此不应描述成可用的换肤功能。

如果继续建设 UI 主题，应先定义主题 token、默认值、renderer/overlay 消费接口、持久化和热重载边界，而不是直接在各后端读取 SkinEngine。

## 7. 服务间关系

```mermaid
flowchart LR
    Config[SettingsManager] --> Main[main]
    Hotkeys[HotkeyManager] --> Main
    Playlist[PlaylistManager] --> Main
    Main --> Player[VideoPlayer]
    Renderer[Renderer input] --> Player
    Player --> Main
    Main --> Playlist
    Logger[Logger] --> Main
    Logger --> Player
    Logger --> Components[All components]
    Skin[SkinEngine] -. not integrated .-> Renderer
```
