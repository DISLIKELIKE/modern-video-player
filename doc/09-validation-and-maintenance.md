# 验证与维护指南

## 1. 验证体系现状

项目没有以 CTest 为中心的单元测试套件，主要通过可执行文件内建诊断 CLI、媒体样本和 PowerShell/Shell gate 脚本验证。验证更接近系统回归和契约检查，覆盖真实 FFmpeg、GPU、字幕和驱动路径。

## 2. 主要脚本

| 脚本 | 作用 |
| --- | --- |
| `tools/run_all_checks.ps1` | 聚合基础 probe、forced failure 和格式回归 |
| `tools/run_windows_ci_gate.ps1` | Windows D3D11/HDR/性能/OpenGL/Vulkan gate |
| `tools/run_opengl_checks.ps1` | OpenGL 播放、fallback、10-bit、ASS、内嵌/位图字幕和色彩 |
| `tools/run_windows_vulkan_checks.ps1` | Vulkan 诊断、optional/strict/auto 策略和机器可读摘要 |
| `tools/run_linux_mvp_checks.sh` | Linux 软件音频、OpenGL、VAAPI fallback、libass 和字幕 |
| `tools/download_test_samples.ps1` | 下载回归媒体样本 |
| `tools/package_windows.ps1` / `package_linux.sh` | 平台打包 |

部分 Vulkan canary 脚本专门验证“成功、可选跳过、预期失败”等 gate 契约，不应与真实播放回归混为一类。

## 3. 变更后的最小验证

| 变更组件 | 最小验证建议 |
| --- | --- |
| PlayerCore/Scheduler/Queue | open-play-pause-seek-stop-close、EOF、连续切文件、失败退出 |
| Demux/Decoder | 多容器 probe、软解、硬解成功与 fallback、decoder drain |
| AudioPlayer | 有/无音频设备、静音、音量、倍速、seek 后 PTS |
| Renderer | diagnostics、普通播放、全屏、resize、截图、seek、字幕 overlay |
| Subtitle | SRT、ASS、内嵌文本、PGS/DVD、attachment font、切轨 |
| Filter | 启停、参数边界、软帧转换、性能和音频格式 |
| Config/Hotkey | 缺失/非法值、冲突、保存/reload、非默认工作目录 |
| Plugin | load/init/register/unload、重复名称、ABI 不匹配失败 |
| Streaming | parser fixture、网络错误、buffer/ABR contract；不要以此宣称完整播放 |

## 4. 诊断信息的使用

运行时后端选择不能只看配置。应结合 `--capabilities`、renderer diagnostics、日志中的 candidate/fallback 原因和实际 decoder/backend 名称。硬件能力问题至少记录操作系统、GPU、驱动、构建开关、FFmpeg 版本、renderer、decoder、输入媒体 codec/pixel format 和失败阶段。

## 5. 常见维护风险

- 修改 seek 时只清队列而未 flush codec/audio，导致旧帧或旧声音泄漏。
- 修改队列时忽略 generation，导致 flush 前阻塞操作在新时间线继续成功。
- 以已提交音频 PTS 代替设备已播放 PTS，造成视频提前。
- 在 renderer 中实现播放策略或字幕选择，破坏层次边界。
- 把 compile-time enabled 当作 runtime available，遗漏 fallback。
- 启用滤镜后仍假设硬件帧可直接渲染。
- 插件卸载时仍有 filter 实例或裸指针被工作线程使用。
- 把本地 M3U8 playlist 与网络 HLS manifest 混为同一组件。
- 把 SkinEngine、streaming parser 或 Display 描述为当前完整主链能力。

## 6. 推荐的代码定位路径

1. 应用行为从 `src/main.cpp` 或 `VideoPlayer` API 开始。
2. 生命周期、同步、seek、EOF 和线程问题进入 `PlayerCore` 与 Scheduler。
3. 后端选择问题查看 PlaybackStrategy、PlatformCapabilitiesProbe 和 Factory。
4. 像素/设备问题进入具体 renderer；音频设备问题进入 AudioPlayer。
5. 字幕选择与时序看 subtitle/PlayerCore，视觉绘制看 renderer overlay。
6. 构建差异查看 CMake 的最终 `MVP_HAVE_*` 定义，不只看 option 默认值。

## 7. 建议补强项

- 为 Clock、队列 generation、timeline serial、字幕时间线、配置解析和 manifest parser 增加组件级自动测试。
- 将 main 中可复用的 CLI 检查和应用装配逐步拆分，降低单文件复杂度。
- 明确 Display、TaskQueue、CommandQueue、AudioMixer/Equalizer 和 SkinEngine 的保留或接入策略。
- 为插件 registry 增加 provider ownership 和并发安全生命周期。
- 若推进流媒体，先定义与 Demuxer 的输入接口和时间线模型，再扩展 parser 功能。
- 在打包 gate 中验证配置文件、DLL/so、字体依赖和可选后端资源是否完整。

## 8. 文档维护规则

架构或组件行为变化时，应同步更新本目录中最接近的文档。文档必须区分“源码存在”“构建启用”“运行时可用”“已接入主链”四种状态。未经过真实设备或媒体验证的结论应标记为策略或静态代码结论，避免写成运行保证。
