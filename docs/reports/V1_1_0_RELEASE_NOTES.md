# Modern Video Player 1.1.0

本版为内部结构重构版本，播放行为与 1.0.0-rc2 一致，无新增用户功能，主要用于降低关键模块复杂度、消除重复实现。

## 本版重点

- 视频与音频解码从 `PlayerCore` 拆出为 `VideoDecoderSession` / `AudioDecoderSession`，解码器上下文、硬件设备与重采样状态各自独立管理。
- 编解码器锁由递归锁改为普通互斥量，解码失败统一改为“释放解码锁后再处理”，避免在持锁状态下触发回调与资源释放。
- `PlayerCore` 按职责拆分为状态机、输入事件、字幕、线程与队列、诊断、截图等文件；`player_core.cpp` 由 8488 行降至约 1070 行。
- OpenGL 与 D3D11 渲染器抽取出共用实现（窗口几何、色彩/HDR 数学、Direct2D 字幕几何、DXGI 辅助）；两个渲染器中约 1100 行重复代码合并为一份。
- 两个渲染器中各约 910 行、嵌套约 20 层的字幕绘制函数合并为共用绘制器 `d2d_subtitle_painter`，并按步骤拆分为小函数。
- 渲染器按职责拆分为私有头与多个源文件；仓库中已没有超过 2000 行的源文件。
- 插件接口改为纯 C ABI（API 版本 2）：只传递 C 结构体、函数表与 UTF-8 字符串；动态库以引用计数租约持有，最后一个滤镜实例销毁后才卸载；同名滤镜拒绝注册。
- `SettingsManager` 支持 `[section]`，配置文件按节读写（`config/player_settings.ini` 已转换为分节格式）；同名重复键以后者覆盖并记录告警。
- Logger 的关闭流程与并发写日志加锁隔离，关闭后写日志安全回退到标准输出。
- `video_player.h` 不再引入 FFmpeg 头文件，新增编译期检查 `mvp_public_header_check` 防止回退。
- 解析器中的 `catch (...)` 收窄为数字解析异常，并在回退时输出中文告警日志。
- 新增 CTest：`config_settings_manager`、`core_parser_fallbacks`、`core_frame_queue`、`plugin_lifecycle`、`core_logger_shutdown`；CTest 共 18 项。

## 已验证能力

- Debug/Release 构建 0 警告 0 错误；CTest 两配置 18/18。
- 回归签名与基线一致；17 个样本全部通过。
- OpenGL 检查套件 25/25（含内嵌 ASS/文字/DVD/PGS 字幕后端、字幕样式与变换、输出色彩与 10-bit 拷回）。
- D3D11、OpenGL、SoftwareSDL 三种后端下的字幕延迟与播放性能检查均通过。
- Release 包解压到独立目录（PATH 仅含系统目录）后可正常启动、加载插件、探测与播放。

## 已知问题

- `--4k-playback-check`、`--high-bitrate-check` 在本机存在 1~5 帧迟到丢帧（判定要求为 0），与 1.0.0-rc2 表现一致，属既有现象。
- 设备丢失后不自动重建并继续播放（保持“会话失败、停止播放、不崩溃”）；OpenGL/Vulkan 渲染器未接入设备丢失检测。
- Linux 构建未在本轮验证（本轮改动涉及 OpenGL 渲染器与公共头文件组织）。

## 发布物

- 对外版本名：`Modern Video Player 1.1.0`
- 压缩包名：`modern-video-player-1.1.0-windows-x64.zip`
