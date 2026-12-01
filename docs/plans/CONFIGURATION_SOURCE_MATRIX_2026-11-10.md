# 配置来源矩阵

## 当前有效来源

| 配置 | CLI/INI入口 | 环境变量入口 | 当前读取位置 | 生效时机 | 热更新 | 本阶段处理 |
| --- | --- | --- | --- | --- | --- | --- |
| 首选渲染器 | player_settings.ini / `renderer.preferred_backend` | `MVP_RENDERER_BACKEND` | main、PlaybackStrategy | open计划 | 否 | 已增加会话级显式 override，环境变量保留回退 |
| D3D11驱动提示 | 暂无稳定INI字段 | `MVP_D3D11_DRIVER_HINT` | PlaybackStrategy | open计划 | 否 | 已增加会话级显式 hint，环境变量保留回退 |
| 硬件解码偏好 | AppSettings | 测试/调用方通过VideoPlayer设置 | PlayerCore/PlaybackPreferences | open计划 | open前 | 暂保留偏好对象，不改优先级 |
| 音频输出禁用 | 暂无普通CLI | `MVP_DISABLE_AUDIO_OUTPUT` | PlayerCore | open初始化 | 否 | 暂不迁移，避免改变视频-only回退 |
| VAAPI设备 | 平台配置 | `MVP_VAAPI_DEVICE` | PlayerCore | 硬件设备初始化 | 否 | Windows本机不适用，保持现状 |
| OpenGL HDR/LUT/ICC | CLI覆盖及配置 | `MVP_OPENGL_*` | main覆盖后由OpenGL renderer读取 | open/渲染器刷新 | 部分支持 | 暂不统一，需保留刷新时机 |
| D3D11 HDR | CLI覆盖及配置 | `MVP_D3D11_HDR_OUTPUT_MODE` | main覆盖后由D3D11 renderer读取 | open/输出状态刷新 | 部分支持 | 暂不统一，需保留输出探测 |
| 测试故障注入 | 仅诊断命令 | `MVP_FORCE_FAIL_SESSION_ON_VIDEO_DECODE`等 | main/PlayerCore | 特定检查 | 否 | 保留测试可见性，不进入普通偏好 |

## 规则

1. 普通用户配置优先级：显式会话设置 > 持久化偏好 > 环境变量兼容回退 > 默认值；
   但 HDR/LUT/ICC 的现有 CLI 覆盖和热刷新时机不能凭表格改写。
2. 测试注入环境变量不是产品配置，不得被普通 `PlayerOptions` 持久化或写回INI。
3. 有效配置快照只在后端计划边界生成；需要热更新的输出状态继续拥有独立刷新入口。
4. 未完成迁移前，环境变量仍是事实来源；新增显式字段没有调用方赋值时只提供兼容扩展，不改变旧行为。
5. 每次迁移一个来源组，必须验证缺省、冲突、非法值、open/close/reopen和注入检查。

## 当前证据

本矩阵基于 `src/main.cpp`、`src/core/playback_strategy.cpp`、`src/core/player_core.cpp`、
`src/render/opengl_video_renderer.cpp`、`src/render/d3d11_video_renderer.cpp` 的实际搜索结果。
未把字段搜索误认为线程安全或热更新正确性的证明；下一步只在调用链和回归覆盖明确后迁移。