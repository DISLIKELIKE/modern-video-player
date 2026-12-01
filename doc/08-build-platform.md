# 构建、平台与依赖

## 1. 构建目标

顶层 `CMakeLists.txt` 创建两个主要目标：

- `modern-video-player`：播放器可执行文件，包含 main、核心、各服务组件及按开关选择的 renderer。
- `sample_logger_plugin`：用于验证插件 API 的动态库示例。

项目要求 CMake 3.15+ 和 C++17。Windows 使用 MSVC `/W4`，非 Windows 使用 `-Wall -Wextra -pedantic`。

## 2. 主要依赖

| 依赖 | 用途 | 获取方式 |
| --- | --- | --- |
| FFmpeg | demux、decode、resample、scale、AVIO、subtitle | package config、vcpkg 风格 target 或 `external/ffmpeg` |
| SDL2 | 音频、窗口、事件、软件渲染 | package config 或 `external/SDL2` |
| Quill | 异步日志，可选 | package config 或 `external/quill` headers |
| Vulkan | Vulkan renderer，可选 | `find_package`、pkg-config 或 Windows `VULKAN_SDK` |
| libass/fontconfig/freetype | Linux 字幕和字体 | pkg-config，Linux 构建要求 |

## 3. 功能开关

```text
ENABLE_D3D11_RENDERER
ENABLE_OPENGL_RENDERER
ENABLE_SDL_RENDERER
ENABLE_VULKAN_RENDERER
ENABLE_D3D11VA
ENABLE_DXVA2
ENABLE_VAAPI
ENABLE_VIDEOTOOLBOX
DEBUG_MODE
```

CMake 会把最终有效能力转换为 `MVP_HAVE_*` compile definitions。平台不匹配或依赖缺失时，部分开关会被强制关闭。至少需要启用一个 renderer，否则配置失败。

## 4. 平台能力探测

文件：`include/platform/platform_capabilities.h`、`src/platform/platform_capabilities.cpp`。

PlatformCapabilitiesProbe 汇总编译能力和部分运行时探测，为 PlaybackStrategy 提供输入。需要区分三种状态：代码枚举存在、构建已启用、运行时真正可用。

- D3D11/OpenGL 的部分 availability 可能先被视为候选，最终以 renderer init 为准。
- Vulkan 和 VAAPI 具有更明确的依赖/runtime probe。
- DXVA2、VideoToolbox 等开关可能是预留，不表示完整交付。

## 5. PlaybackStrategy

文件：`include/core/playback_strategy.h`、`src/core/playback_strategy.cpp`。

输入为媒体信息、平台能力和用户偏好，输出 `PlaybackOpenPlan`，包含 renderer 与 decoder 候选顺序。PlayerCore 只负责消费计划和执行 fallback，不应复制平台排序规则。

环境变量可以覆盖持久化首选项，例如 `MVP_RENDERER_BACKEND`；Windows 还支持驱动提示。新增策略条件应集中在 PlaybackStrategy 或 capability probe 中，并通过 diagnostics 暴露最终选择理由。

## 6. Windows 构建注意事项

- 仓库 bundled SDL2 路径固定使用 `lib/x64`，实际回退配置主要面向 x64。
- FFmpeg DLL、SDL2 DLL 和可选运行库需要进入可执行文件搜索路径或打包目录。
- Vulkan 可由 `find_package(Vulkan)` 或 `VULKAN_SDK` fallback 提供。
- D3D11 renderer 和 D3D11VA 仅在 Windows 有效。

## 7. Linux 构建注意事项

- FFmpeg、SDL2、libass、fontconfig、freetype 通过 pkg-config 查找。
- OpenGL 为通用 renderer，Vulkan 和 VAAPI 取决于系统包、驱动和运行时环境。
- 桌面显示、字体和 GPU 驱动会影响自动化结果，headless CI 需要明确虚拟显示或 optional gate 策略。

## 8. macOS 状态

源码和 CMake 保留 OpenGL/VideoToolbox 等策略枚举或开关，但当前文档与脚本表明 macOS 尚未形成完整交付闭环。新增 macOS 支持时需要补齐 renderer、硬解、字幕字体、打包和 CI gate，而非仅打开开关。

## 9. 配置与打包边界

`config/player_settings.ini` 和 `config/logging.conf` 是运行时配置。当前 CMake install/CPack 与平台包装脚本是否复制这些文件需要在发布流程中显式确认；缺少配置时程序会采用默认值或回退行为。

`DEBUG_MODE` 默认开启，即使使用 Release configuration 也可能保留调试日志定义。性能或发布构建应在 configure 阶段明确设置该选项。
