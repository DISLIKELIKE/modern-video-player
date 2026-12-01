# 优化执行细则（GPT 严格按此执行，不得自由发挥）

> 本文件替代 `NEXT_OPTIMIZATION_FOR_GPT_2026-11-11.md` 作为执行依据。
> 所有证据于 2026-11-11 从当前工作区读取；行号会随修改漂移，**定位一律以“符号锚点”为准，行号只作参考**。

---

## 第 0 章 执行总规则（每个任务都必须遵守）

### 0.1 禁止事项（违反任何一条即判定任务失败）

1. 不得修改 `AGENTS.md`、`CMakeLists.txt` 中与当前任务无关的行、任何第三方目录（`external/`）。
2. 不得更改任何 CLI 参数名、报告输出键名（`xxx.yyy=` 左侧字符串）、键的输出顺序、退出码。
3. 不得删除或改名任何 public 函数，除非本任务步骤明确写出。
4. 不得新增本任务未列出的文件；不得新增 Markdown 文件（回溯文档除外）。
5. 不得“顺手”修复任务外问题；发现后写进回溯文档“遗留问题”。
6. 不得用 `#pragma warning(disable)`、`/NODEFAULTLIB`、`-w` 等方式掩盖错误或告警。
7. 不得引入新的第三方库。
8. 不得把任务拆分成本文未列出的子步骤顺序，也不得合并两个任务一起提交。
9. 移动代码时**函数体逐字复制**（只允许改：命名空间限定、include、`static`/匿名命名空间归属）；不得重写逻辑、重命名局部变量、调整格式。
10. 不得使用 `std::thread::detach()`；不得新增 `catch (...) {}` 空处理。

### 0.2 每个任务的固定流程

```
步骤 A  读取：打开任务“控制点”列出的全部文件，用符号锚点定位；若锚点不存在或代码与本文“现状”不符 → 立即停止，报告差异，不改任何文件。
步骤 B  基线：运行任务“基线命令”，把输出保存到 logs/baseline-<任务号>.txt（不得覆盖已有文件，存在则加 -2、-3 后缀）。
步骤 C  修改：严格按“修改步骤”逐条执行。
步骤 D  构建：.\build.bat Debug 与 .\build.bat Release 都必须退出码 0。
步骤 E  验证：运行任务“验收命令”，输出保存到 logs/after-<任务号>.txt，逐条对照“验收标准”。
步骤 F  回溯：在 docs/ai-trace/2026-11-10-full-migration.md 末尾追加本任务一节（模板见 0.5）。
步骤 G  停止，等待下一个任务指令。
```

任何步骤失败：**只修复当前步骤，最多尝试 2 次**；仍失败则停止并报告“失败步骤 + 原始错误 + 已尝试方法”。

### 0.3 环境与工具

| 项目 | 值 |
|---|---|
| 生成器 | Visual Studio 17 2022，x64 |
| CMake | `C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe` |
| CTest | 同目录 `ctest.exe` |
| 播放器构建目录 | `build-vs2022-x64` |
| 基础库构建目录 | `build-playlist-sdk`（`.\build.bat Debug playlist`） |
| 主测试媒体 | `juren-30s.mp4`（h264+aac，1920x1080，30s） |
| 无音轨媒体 | `samples\source\base_h264_aac.mp4`（名字含 aac，实际无音轨） |
| 含字幕媒体 | `build-playlist-sdk\subtitle-list-fixture.mkv`（ASS 轨 stream_index=2）；若不存在用下面命令生成 |
| LUT | `samples\lut\` 目录下任意 `.cube` |

生成含字幕样本（只在缺失时执行）：
```powershell
ffmpeg -hide_banner -loglevel error -n -i .\juren-30s.mp4 -i .\samples\subtitles\opengl_ass_style_validation.ass -map 0 -map 1 -c copy .\build-playlist-sdk\subtitle-list-fixture.mkv
```

已知工具问题（照做，不要尝试别的办法）：
- CTest 必须用 `-R` 显式写测试名，全量运行会出现 “No tests were found”。
- MSBuild 报 `FTK1013`：在构建命令追加 `-- /p:TrackFileAccess=false`，不得删除缓存目录。

### 0.4 通用回归命令（R-COMMON）

每个任务的验收命令都包含这一组：

```powershell
$exe = '.\build-vs2022-x64\Debug\modern-video-player.exe'
$ctest = 'C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe'
& $ctest --test-dir build-vs2022-x64 -C Debug --output-on-failure -R 'player_|abr_'
& $exe --close-reopen-serial-check .\juren-30s.mp4 900
& $exe --windows-backend-check .\juren-30s.mp4
& $exe --seek-burst-serial-check .\juren-30s.mp4 6
& $exe --paused-seek-serial-check .\juren-30s.mp4 4
```

标准：CTest 全部 Passed；4 个检查均输出 `.result=PASS` 且退出码 0。

### 0.5 回溯文档追加模板

```markdown
## T<编号> <标题>（<日期>）
- 控制点：<文件:符号>
- 修改前行为：<一句话 + 基线证据文件名>
- 修改内容：<逐条>
- 删除的旧逻辑：<无 / 列出>
- 构建：Debug=<0/非0> Release=<0/非0>
- 验收：<命令> → <实际结果>（逐条）
- 未验证项及原因：<无 / 列出>
- 遗留问题：<无 / 列出>
```

### 0.6 报告字段对比方法（凡要求“报告一致”的任务都用）

```powershell
function Get-ReportKeys([string]$file, [string]$prefix) {
  Get-Content $file | Where-Object { $_ -match "^$prefix\." } | ForEach-Object { ($_ -split '=',2)[0] }
}
Compare-Object (Get-ReportKeys logs\baseline-T?.txt 'xxx') (Get-ReportKeys logs\after-T?.txt 'xxx')
```
标准：`Compare-Object` 无输出（键集合与顺序都一致）；数值类字段允许不同。

---

## 第 1 章 缺陷修复（优先级最高，按 T1→T6 顺序）

### T1 删除会导致释放后访问的离线程发送诊断分支

- **严重度**：高（detach 后线程写已销毁的栈变量，且无锁访问可能被释放的 `video_codec_ctx_`）。
- **控制点**：`src/core/player_core.cpp` → `PlayerCore::decodeVideoFrame`，锚点字符串 `const bool offthread_send_diag =`。
- **现状**（必须核对一致）：
  ```cpp
  const bool offthread_send_diag =
      video_decoder_backend_ == decoder::DecoderBackend::Software &&
      envFlagEnabled("MVP_SOFTWARE_VIDEO_SEND_OFFTHREAD");
  if (offthread_send_diag) {
      ... std::thread send_thread([this, offthread_packet, &send_completed, &send_ret_atomic] {...});
      ... send_thread.detach();
  } else {
      ret = avcodec_send_packet(video_codec_ctx_, demux_packet.packet.get());
  }
  ```
- **修改步骤**：
  1. 删除 `const bool offthread_send_diag = ...;` 整条语句。
  2. 删除整个 `if (offthread_send_diag) { ... } else {` 分支，只保留 else 分支内的一行：
     `ret = avcodec_send_packet(video_codec_ctx_, demux_packet.packet.get());`，去掉多余的花括号。
  3. 在 `src/` 全局搜索 `MVP_SOFTWARE_VIDEO_SEND_OFFTHREAD`，确认已无引用。
  4. 不修改 `src/main.cpp` 中独立的 `--software-video-send-probe`（它使用自己的局部 codec，不在本任务范围）。
- **基线命令**：R-COMMON；外加 `& $exe --forced-failsession-check .\juren-30s.mp4 2200`。
- **验收命令**：同基线，并用 `MVP_RENDERER_BACKEND=software` 再跑一次：
  ```powershell
  $env:MVP_RENDERER_BACKEND='software'; & $exe --seek-burst-serial-check .\juren-30s.mp4 6; Remove-Item Env:MVP_RENDERER_BACKEND
  ```
- **验收标准**：全部 PASS/0；`grep -n "detach()" src/core` 无结果。

### T2 修复探测报告的负数流索引

- **控制点**：`src/main.cpp` → `detectProbeStreams(AVFormatContext*, int&, int&)`。
- **现状**：
  ```cpp
  video_stream_idx = av_find_best_stream(fmt_ctx, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
  audio_stream_idx = av_find_best_stream(fmt_ctx, AVMEDIA_TYPE_AUDIO, -1, video_stream_idx, nullptr, 0);
  ```
  找不到流时返回负的 FFmpeg 错误码，最终打印为 `"stream": -1381258232`。
- **修改步骤**：
  1. 在第一行后插入 `if (video_stream_idx < 0) { video_stream_idx = -1; }`。
  2. 第二行的 `related_stream` 参数保持传 `video_stream_idx`（此时已是 -1 或有效值）。
  3. 在第二行后插入 `if (audio_stream_idx < 0) { audio_stream_idx = -1; }`。
  4. 其余代码不动。
- **新增 CTest**（加在 `CMakeLists.txt` 现有 `if(BUILD_TESTING)` 块内，紧跟 `player_playlist_flow` 之后）：
  ```cmake
  add_test(NAME player_probe_missing_audio
      COMMAND $<TARGET_FILE:${PROJECT_NAME}> --probe-file "${CMAKE_SOURCE_DIR}/samples/source/base_h264_aac.mp4" --json)
  set_tests_properties(player_probe_missing_audio PROPERTIES
      PASS_REGULAR_EXPRESSION "\"audio\": \\{[^}]*\"stream\": -1,"
      TIMEOUT 30)
  ```
  （该命令退出码为 2，`PASS_REGULAR_EXPRESSION` 生效时 CTest 以正则为准，不看退出码。）
- **基线命令**：
  ```powershell
  & $exe --probe-file .\samples\source\base_h264_aac.mp4 --json
  & $exe --probe-file .\juren-30s.mp4 --json
  ```
- **验收标准**：
  - 无音轨样本：`"audio": {"stream": -1, ...}`，`overall` 仍为 `PARTIAL`，退出码仍为 2。
  - `juren-30s.mp4`：输出与基线逐行一致（`video.stream=0`，`audio.stream=1`，PASS/0）。
  - CTest `-R 'player_probe_missing_audio'` Passed；R-COMMON 通过。

### T3 修复位置回调节流的数据竞争

- **控制点**：`include/core/player_core.h` 成员 `last_position_emit_tp_`；`src/core/player_core.cpp` → `PlayerCore::emitPositionChanged`。
- **现状**：`std::chrono::steady_clock::time_point last_position_emit_tp_{};` 被渲染线程、音频消费线程、seek 调用线程无锁读写。
- **修改步骤**：
  1. 头文件中把该成员替换为：`std::atomic<int64_t> last_position_emit_ms_{0};`（位置不变）。
  2. `emitPositionChanged` 开头的节流段替换为：
     ```cpp
     const int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
         std::chrono::steady_clock::now().time_since_epoch()).count();
     int64_t last_ms = last_position_emit_ms_.load();
     if (now_ms - last_ms < 100) {
         return;
     }
     if (!last_position_emit_ms_.compare_exchange_strong(last_ms, now_ms)) {
         return;
     }
     ```
  3. 全文件搜索 `last_position_emit_tp_`，其余引用（如重置处）改为 `last_position_emit_ms_.store(0)`；若出现赋值为 `{}` 的地方同样替换。
- **验收**：R-COMMON；`& $exe --performance-log-check .\juren-30s.mp4 1500` PASS/0；`grep last_position_emit_tp_` 无结果。

### T4 Scheduler 重启预算耗尽后通知 PlayerCore

- **控制点**：`include/core/scheduler.h` 类 `Scheduler`；`src/core/scheduler.cpp` → `Scheduler::runProtectedLoop`，锚点 `restart budget exhausted`；`src/core/player_core.cpp` 中设置 Scheduler 回调的位置（锚点 `scheduler_.setIdleCallback`）。
- **现状**：预算耗尽只执行 `running_.store(false); return;`，PlayerCore 会话仍停在 Playing。
- **修改步骤**：
  1. `scheduler.h`：在 `setControlSnapshotProvider` 声明后新增
     `void setFatalCallback(std::function<void(const char* worker_name)> callback);`
     私有成员区新增 `std::function<void(const char*)> fatal_callback_;`。
  2. `scheduler.cpp`：实现 setter（只赋值）。在 `runProtectedLoop` 中，`running_.store(false);` 之后、`return;` 之前插入：
     ```cpp
     if (fatal_callback_) {
         fatal_callback_(worker_name);
     }
     ```
  3. `player_core.cpp`：在 `scheduler_.setIdleCallback(...)` 语句之后新增：
     ```cpp
     scheduler_.setFatalCallback([this](const char* worker_name) {
         LOG_ERROR("[调度器][致命] 工作线程重启预算耗尽；线程=" << worker_name << "；动作=请求失败会话");
         handleRuntimeFailure(ErrorCode::DecoderInitFailed,
                              "scheduler worker restart budget exhausted",
                              "scheduler restart budget exhausted",
                              FailureRecoveryPolicy::FailSession);
     });
     ```
  4. 先确认 `handleRuntimeFailure(..., FailSession)` 在工作线程调用是安全的：它必须走“延迟停止”路径（锚点 `armDeferredFailSession`、`requestDeferredStop`）。若读到它会在当前线程 join 自身，**停止并报告**，不要改成别的实现。
- **验收**：R-COMMON；`--forced-failsession-check` PASS/0。（预算耗尽路径无法在本机自然触发，回溯写“未验证：无注入手段”。）

### T5 AudioPlayer：锁外构造数据块、暂停时不恢复设备

- **控制点**：`src/audio_player.cpp` → `AudioPlayer::play(const std::vector<uint8_t>& data, double pts)`。
- **修改步骤**：
  1. 把 `AudioChunk chunk; chunk.data = data; chunk.offset = 0;` 三行移到 `std::lock_guard` 之前（锁外）；`chunk.pts` 的计算保留在锁内（它读取 `queued_bytes_`，需要与入队原子一致）。
  2. `queued_bytes_.fetch_add(data.size());` 保持在锁内。
  3. 把函数末尾 `SDL_PauseAudioDevice(audio_device_, 0);` 改为：
     ```cpp
     if (!paused_.load()) {
         SDL_PauseAudioDevice(audio_device_, 0);
     }
     ```
  4. 不改函数签名。
- **验收**：R-COMMON；`--ab-repeat-check`、`--frame-step-check`、`--interaction-freeze-check .\juren-30s.mp4 1800` 均 PASS/0。人工确认项（回溯标记“需人工”）：播放中按 Space 暂停后声音立即停止、再按恢复。

### T6 SettingsManager 原子写入与写入校验

- **控制点**：`src/config/settings_manager.cpp` → `SettingsManager::saveIni`、`SettingsManager::loadIni`。
- **修改步骤**：
  1. `saveIni`：
     - 目标路径 `std::filesystem::path target(file_path)`；临时路径 `target.string() + ".tmp"`。
     - 写临时文件；写完 `output.flush()`，`if (!output.good()) { output.close(); std::filesystem::remove(temp, ec); return false; }`；`output.close()`。
     - Windows 下用 `MoveFileExW(temp.wstring().c_str(), target.wstring().c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`；非 Windows 用 `std::filesystem::rename(temp, target, ec)`。失败时删除临时文件并返回 false。
     - 写出顺序改为按键排序：先把 `values_` 复制到 `std::vector<std::pair<std::string,std::string>>` 并 `std::sort`，再写出（保证文件稳定、便于对比）。
  2. `loadIni`：读取第一行后，若以 UTF-8 BOM（`\xEF\xBB\xBF`）开头则去掉。
  3. 失败路径加中文日志：`LOG_WARNING("[配置][保存] 失败；路径=" << file_path << "；原因=" << ...)`。
  4. 不修改 `[section]` 处理逻辑（现状：忽略 section 行），只在回溯“遗留问题”中记录。
- **验收**：`& $exe --settings-persistence-check "$env:TEMP\mvp_t6_settings.ini"` PASS/0；R-COMMON；人工检查生成的 ini 键已按字母排序、目录中无 `.tmp` 残留。

---

## 第 2 章 入口拆分（P1b / P1c）

`src/main.cpp` 共 13941 行；匿名命名空间 145–11944 行；`main()` 12149–13941 行。依赖关系已于 2026-11-11 核实（见本章附表）。

### 2.1 迁移通用规则

- 新文件命名空间统一为 `vp::diagnostics`（诊断）或 `vp::app`（应用）。
- 新 `.cpp` 只加入 `add_executable(${PROJECT_NAME} ...)` 的源列表，**不得**加入 `MVP_PLAYER_SOURCES`（即 `mvp_core`）。
- 头文件只声明被 `main.cpp` 调用的函数；辅助函数放在 `.cpp` 的匿名命名空间，除非被多个新文件共享（共享的放 `diagnostic_support.h`）。
- 每个函数上方的 `///` 注释随函数一起移动。
- `main.cpp` 的分发代码只把 `runXxx(...)` 改为 `diagnostics::runXxx(...)`，参数解析与 `printUsage` 调用保持不变。
- 每个子任务完成后，用 0.6 的方法对比该领域**每一个**检查的报告键集合。

### T7 第 0 步：抽出诊断公共辅助（diagnostic_support）

- **新增文件**：`include/diagnostics/diagnostic_support.h`、`src/diagnostics/diagnostic_support.cpp`。
- **迁移清单**（函数体逐字复制，删除 `main.cpp` 中原定义，`main.cpp` 顶部加 `#include "diagnostics/diagnostic_support.h"` 和 `using namespace vp::diagnostics;`）：

| 符号 | main.cpp 当前范围 |
|---|---|
| `toLower` | 149–159 |
| `extensionFromPath` | 163–177 |
| `joinTopN` | 181–207 |
| `avErrorToString` | 231–249 |
| `clockSourceName` | 255–277 |
| `endedReasonName` | 281–299 |
| `schedulerClockPolicyName` | 301–327 |
| `schedulerAudioMasterPolicyName` | 329–351 |
| `schedulerEndedPolicyName` | 353–375 |
| `tryParseInt` | 655–677 |
| `tryParseDouble` | 681–703 |
| `struct ScopedAvLogLevel` | 733–755 |
| `jsonEscape` | 809–853 |
| `class ScopedEnvOverride` | 3563–3691 |
| `counterDelta` | 5447–5451 |
| `staleDropTotal` | 5455–5471 |
| `illegalTransitionTotal` | 5475–5483 |
| `pumpPlayerForDuration` | 6908–6925 |
| `equalsIgnoreCase` | 6927–6929 |

- `joinTopN` 的默认参数 `limit = 16` 只写在头文件声明里，`.cpp` 定义去掉默认值。
- **验收**：Debug/Release 构建 0；R-COMMON；`--performance-log-check`、`--forced-failsession-check`、`--renderer-fallback-check` 报告键集合与基线一致。

### T8 字幕诊断迁移（并入已有 subtitle_checks）

- **目标文件**：`src/diagnostics/subtitle_checks.cpp` / `.h`（已存在）。
- **迁移函数**：`runSubtitleSyncCheck`、`runSubtitleStyleCheck`、`runEmbeddedSubtitleLivePacketCheck`、`runAttachmentFontCheck`、`runDirectWriteFontCollectionCheck`、`runBitmapSubtitleCheck`、`runBitmapSubtitleStressCheck`、`runEmbeddedSubtitlePolicyCheck`、`runSubtitleOwnershipCheck`。
- **随同迁移到 subtitle_checks.cpp 匿名命名空间的辅助**：`sortSubtitleItems`、`resolveSubtitleIndexByScan`、`buildSubtitleValidationTimeline`、`buildSeekValidationTimeline`、`resolveActiveSubtitleIndicesByScan`、`hashBitmapSubtitleForValidation`、`BitmapSubtitleValidationSummary`、`summarizeBitmapSubtitleItems`、`countActiveBitmapRects`、`selectBestBitmapSubtitleStream`、`subtitleFormatName`、`formatSubtitleColor`、`formatSubtitleTransitionMask`、`subtitleKaraokeModeName`、`subtitleFadeModeName`、`printSubtitleStyleFields`、`printSubtitleAnimationFields`。
- **注意**：`runEmbeddedSubtitlePolicyCheck` 使用 `preferredSubtitleLanguagesToConfigValue`、`embeddedSubtitleForcedPolicyName`、`embeddedSubtitleSdhPolicyName`，这三个在 T12 会迁到 `app/app_settings`。本任务先把这三个函数移到 `diagnostic_support`（T12 时再从 diagnostic_support 移到 app_settings，并让 diagnostics 引用 app 头）。
- `runDirectWriteFontCollectionCheck` 整个函数体位于 `#if defined(_WIN32)`；迁移后保留同样的 `#if`，并在 `subtitle_checks.cpp` 顶部按 main.cpp 原样加 `<windows.h>/<dwrite.h>/<wrl/client.h>` 的 `#if defined(_WIN32)` 包含块（含 `NOMINMAX`）。
- **验收命令**（每条对比报告键）：
  ```powershell
  & $exe --subtitle-sync-check .\samples\subtitles\opengl_ass_style_validation.ass
  & $exe --subtitle-style-check .\samples\subtitles\opengl_ass_style_validation.ass
  & $exe --embedded-subtitle-policy-check .\build-playlist-sdk\subtitle-list-fixture.mkv
  & $exe --subtitle-ownership-check .\build-playlist-sdk\subtitle-list-fixture.mkv
  & $exe --bitmap-subtitle-stress-check
  & $exe --attachment-font-check .\build-playlist-sdk\subtitle-list-fixture.mkv
  & $exe --directwrite-font-collection-check .\build-playlist-sdk\subtitle-list-fixture.mkv
  & $exe --embedded-subtitle-live-packet-check .\build-playlist-sdk\subtitle-list-fixture.mkv
  ```
  标准：每条的退出码与基线相同、报告键集合一致。

### T9 流媒体诊断迁移

- **新增**：`include/diagnostics/streaming_checks.h`、`src/diagnostics/streaming_checks.cpp`。
- **迁移函数**：`runStreamingBufferCheck`、`runAdaptiveBitrateCheck`。
- **随同迁移（匿名命名空间）**：`startsWithInsensitive`、`containsString`（`runPluginCheck` 也用它 → 改为放进 `diagnostic_support`）、`resolveUrl`、`readUrlText`、`StreamingManifestKind`、`StreamingVariantCandidate`、`joinIntegers`、`parseCsvIntegers`、`urlExtension`、`detectManifestKind`、`manifestKindName`、`downloadBufferedUrl`、`buildHlsVariantCandidates`、`buildDashVariantCandidates`、`downloadVariantSelection`。
- **验收**：先启动 `tools\start_streaming_fixture_server.ps1`（阅读脚本获得 URL；如脚本无法启动，回溯写“未验证：无本地流媒体服务”，只验证非法 URL 分支）：
  ```powershell
  & $exe --streaming-buffer-check http://127.0.0.1:1/none.m3u8
  & $exe --adaptive-bitrate-check http://127.0.0.1:1/none.m3u8 1000000,2000000
  ```
  标准：非法 URL 分支退出码与基线一致（预期 2），报告键一致。

### T10 后端诊断迁移

- **新增**：`include/diagnostics/backend_checks.h`、`src/diagnostics/backend_checks.cpp`。
- **迁移函数**：`runD3D11Diagnostics`、`runD3D11HdrOutputCheck`、`runVulkanDiagnostics`、`runOpenGLDiagnostics`、`runOpenGLOutputColorCheck`、`runOpenGLOutputColorIccCheck`、`runRendererFallbackCheck`。
- **随同迁移**：`#if defined(_WIN32) && defined(MVP_HAVE_D3D11_RENDERER) && MVP_HAVE_D3D11_RENDERER` 块内的 `formatHexUint32`、`printD3D11FormatSupport`、`printD3D11HdrOutputSnapshot`、`printD3D11RuntimeHdrState` 以及 `#else` 空桩；`rendererCandidateChainToString`。
- **特别处理**：`printD3D11RuntimeHdrState` 被 `runPerformanceLogCheck`（T11）使用，当前在 main.cpp 251 行有前置声明。把它声明在 `backend_checks.h`（不带 `#if`，声明始终存在；定义处保留 `#if/#else` 两个版本），删除 main.cpp 251 行的前置声明。
- `MVP_VULKAN_DEPENDENCY_SOURCE` 的 `#ifndef ... #define "unknown"` 守卫随 `runVulkanDiagnostics` 复制到 backend_checks.cpp 顶部；main.cpp 中保留原守卫（其他地方是否还用到要先 grep，若无则删除）。
- **验收命令**：
  ```powershell
  & $exe --d3d11-diagnostics
  & $exe --opengl-diagnostics
  & $exe --vulkan-diagnostics                       # 预期 FAIL/2（本机无 Vulkan），必须与基线一致
  & $exe --d3d11-hdr-output-check .\juren-30s.mp4 1200
  & $exe --renderer-fallback-check .\juren-30s.mp4
  $lut = (Get-ChildItem .\samples\lut\*.cube | Select-Object -First 1).FullName
  & $exe --opengl-output-color-check .\juren-30s.mp4 $lut
  & $exe --opengl-output-color-icc-check .\juren-30s.mp4
  ```

### T11 性能诊断迁移

- **新增**：`include/diagnostics/performance_checks.h`、`src/diagnostics/performance_checks.cpp`。
- **迁移函数**：`runPerformanceLogCheck`、`run1080p60Check`、`run4kPlaybackCheck`、`runHighBitrateCheck`、`runLongPlaybackCheck`。
- **依赖**：`collectFileProbeReport`、`collectFormatBitrateBitsPerSecond`、`ProbeReport`、`detectProbeStreams` 也被 `main()` 的 `--probe-file` 和 `runPlaylistFlowCheck`、`runSoftwareVideoDecodeCheckAndExit` 使用 → 本任务先把这四个连同 `printFileProbeTextReport`、`printFileProbeJsonReport` 移到新文件 `src/diagnostics/probe_report.cpp` + `include/diagnostics/probe_report.h`（作为本任务第一步，单独构建验证一次）。
- `run4kPlaybackCheck` 调用 `runBackendSessionSubprocess` → 该函数及 `BackendSessionResult`、`trimWhitespace`、`stripWrappingQuotes`、`parseBoolText`、`quoteCommandArg`、`parseBackendSessionOutput` 一并移到 `src/diagnostics/backend_session.cpp` + 头文件；`runWindowsBackendPlaybackCheck` 与 `runWindowsBackendSessionCheckAndExit` 也移入该文件。
- **验收命令**：
  ```powershell
  & $exe --probe-file .\juren-30s.mp4 --json
  & $exe --performance-log-check .\juren-30s.mp4 1500
  & $exe --1080p60-check .\juren-30s.mp4 3000
  & $exe --high-bitrate-check .\juren-30s.mp4 3000
  & $exe --4k-playback-check .\samples\mkv\demo__hevc_ac3__3840x2160__60fps__6ch__ma2.mkv 2000
  & $exe --long-playback-check .\juren-30s.mp4 5000
  & $exe --windows-backend-check .\juren-30s.mp4
  .\tools\run_all_checks.ps1 -ExecutablePath build-vs2022-x64/Debug/modern-video-player.exe -ProbeFile juren-30s.mp4 -RegressionOutputFile logs/after-T11-format.csv
  ```
  标准：退出码与基线一致；`run_all_checks.ps1` 退出 0。

### T12 播放行为诊断迁移

- **新增**：`include/diagnostics/playback_checks.h`、`src/diagnostics/playback_checks.cpp`。
- **迁移函数**：`runChapterNavigationCheck`、`runABRepeatCheck`、`runFrameStepCheck`、`runDelayAdjustCheck`、`runNumericSeekCheck`、`runSeekBurstSerialCheck`、`runPausedSeekSerialCheck`、`runCloseReopenSerialCheck`、`runSerialFailSessionRegressionCheck`、`runForcedFailSessionCheck`、`runInteractionFreezeCheck`、`runCorePlaybackBehaviorCheck`、`runUiInteractionCheck`、`runPlaylistFlowCheck`（含 `joinIndexList`）、`runPluginCheck`。
- Linux 检查 `runLinuxSoftwareAudioCheck`、`runLinuxOpenGLPlaybackCheck`、`runLinuxOpenGLFallbackCheck`、`runLinuxVaapiFallbackCheck`、`runLinuxAudioBackendSmoke`（含 `collectSdlAudioDrivers`）放 `src/diagnostics/linux_checks.cpp`；保留函数开头的 `#if !defined(__linux__)` 块。
- `runSoftwareVideoDecodeCheckAndExit`、`runSoftwareVideoSendProbeAndExit` 放 `src/diagnostics/software_decode_checks.cpp`；保留 `[[noreturn]]`。
- **验收命令**：上述每个检查在 Windows 各运行一次（Linux 检查预期 FAIL/2 且 `platform_ok=false`），退出码与基线一致；报告键一致。

### T13 CLI 参数与应用配置拆分

- **新增**：`include/app/cli_args.h`、`src/app/cli_args.cpp`、`include/app/app_settings.h`、`src/app/app_settings.cpp`。
- **新增静态库**：在 `CMakeLists.txt` 中 `add_executable(${PROJECT_NAME} ...)` 之前加：
  ```cmake
  add_library(mvp_app STATIC
      src/app/playlist_inputs.cpp
      src/app/cli_args.cpp
      src/app/app_settings.cpp
  )
  target_link_libraries(mvp_app PUBLIC mvp_core)
  if(MSVC)
      target_compile_options(mvp_app PRIVATE /utf-8 /external:anglebrackets /external:W0)
  endif()
  ```
  并从 `add_executable` 源列表中删除 `src/app/playlist_inputs.cpp`；把 exe 的 `target_link_libraries(${PROJECT_NAME} PRIVATE mvp_core)` 改为 `PRIVATE mvp_app`。
- **cli_args 迁移**：`PlaybackCliArgs`、`normalizeSubtitleLanguageTag`、`parsePreferredSubtitleLanguages`、`parseEmbeddedSubtitleForcedPolicy`、`parseEmbeddedSubtitleSdhPolicy`、`parsePlaybackCliArgs`。
- **app_settings 迁移**：`AppSettings`、`preferredSubtitleLanguagesToConfigValue`、`embeddedSubtitleForcedPolicyName`、`embeddedSubtitleSdhPolicyName`（从 diagnostic_support 移来）、`rendererTypeName`、`rendererTypeConfigName`、`parseRendererTypeConfigValue`、`hotkeySettingKey`、`loadHotkeySettings`、`syncHotkeySettings`、`loadAppSettings`、`saveAppSettings`、`detectAutoSubtitlePath`；`runSettingsPersistenceCheck` 留在诊断（移入 `playback_checks.cpp` 或新 `settings_checks.cpp`，二选一：**选 `settings_checks.cpp`**）。
- `saveAppSettings` 现有 12 个参数（多个 `double` 并排），本任务**不改签名**，只在回溯“遗留问题”中记录。
- **新增单元测试** `tests/cli_args_tests.cpp`（链接 `mvp_app`），注册 CTest `app_cli_args`。必须覆盖以下用例，每个断言失败时打印中文原因并返回 1：

| 输入 argv | 期望返回 | 期望 error 字符串 |
|---|---|---|
| `prog a.mp4` | true | 空；`media_inputs=={"a.mp4"}` |
| `prog --subtitle` | false | `missing subtitle file path after --subtitle` |
| `prog --subtitle a.srt --subtitle b.srt` | false | `duplicate --subtitle option` |
| `prog --subtitle-track abc` | false | `invalid stream index for --subtitle-track` |
| `prog --subtitle-language none` | true | languages 为空，`has_preferred_subtitle_languages==true` |
| `prog --subtitle-language ZH_cn,en,zh-cn` | true | languages=={"zh-cn","en"} |
| `prog --subtitle-forced only` | true | `OnlyForced` |
| `prog --subtitle-sdh bad` | false | `invalid policy for --subtitle-sdh (expected auto|prefer|avoid|only)` |
| `prog --unknown-flag` | false | `unknown option in playback mode: --unknown-flag` |

  （error 字符串以 `parsePlaybackCliArgs` 当前源码为准；若与上表不同，以源码为准并在回溯中记录差异，不改源码。）
- **验收**：CTest `-R 'app_cli_args|player_|abr_'` 全过；`--settings-persistence-check "$env:TEMP\mvp_t13.ini"` PASS/0；手动执行 `& $exe --subtitle-track abc`，stderr 首行 `Argument error: invalid stream index for --subtitle-track`、退出码 1，与基线一致。

### T14 播放主循环拆分

- **新增**：`include/app/playback_application.h`、`src/app/playback_application.cpp`（加入 `mvp_app`）。
- **迁移**：`tryResolveInteractiveMediaInput`、`createIdleRendererWindow`、`waitForIdlePlaylistSelection`，以及 `main()` 中从 `Logger::init` 到返回前的全部播放流程（当前约 13456–13939 行）。
- **对外接口**（固定，不得增减参数）：
  ```cpp
  namespace vp::app {
  int runPlaybackApplication(int argc, char* argv[], const PlaybackCliArgs& cli_args);
  }
  ```
- `g_player` 与 `signalHandler`：移入 `playback_application.cpp` 的匿名命名空间；`signal(SIGINT/SIGTERM, ...)` 注册随流程一起移动。
- `main()` 最终只允许包含：版本分发、诊断分发链、`parsePlaybackCliArgs` 与错误处理、`return vp::app::runPlaybackApplication(argc, argv, cli_args);`。
- **退出码必须保持**：未打开任何媒体且非 idle → 1；idle 未打开 → 0；正常结束 → 0；信号 → 0。
- **验收**：R-COMMON；`--playlist-flow-check`、`--ui-interaction-check .\juren-30s.mp4 1800` PASS/0；人工项（回溯标记）：双击运行无参数进入 idle 窗口、拖入 `juren-30s.mp4` 可播放、Q 退出、退出后 `config\player_settings.ini` 更新音量。

### T15 普通播放路径改用显式渲染偏好（P3 接线）

- **前置**：T13、T14 完成。
- **控制点**：`include/core/playback_strategy.h` 的 `PlaybackPreferences::renderer_override`（已存在，当前无调用方赋值）；`PlayerCore::open` 中构造 `PlaybackPreferences preferences{}` 的位置。
- **修改步骤**：
  1. `PlayerCore` 新增 public：`void setRendererOverride(std::optional<render::VideoRendererType> value);`，私有成员 `std::optional<render::VideoRendererType> renderer_override_;`，用 `std::mutex`（复用 `open_file_request_mutex_` 以外的新锁 `preference_mutex_`）保护。
  2. `PlayerCore::open` 中 `preferences.preferred_renderer = preferredRenderer();` 之后加 `preferences.renderer_override = rendererOverride();`。
  3. `VideoPlayer` 新增同名转发方法。
  4. 本任务**不修改**任何诊断函数中的 `ScopedEnvOverride("MVP_RENDERER_BACKEND", ...)`；也不修改 `main`/应用层现有逻辑——当前普通播放路径并未设置 `MVP_RENDERER_BACKEND`（先 grep `playback_application.cpp` 确认；若发现有，则改为调用 `setRendererOverride`）。
- **新增单元测试** `tests/playback_strategy_tests.cpp`（链接 `mvp_core`），CTest `core_playback_strategy`：
  - 构造 Windows 能力（D3D11/SoftwareSDL/OpenGL 均 compiled+runtime，优先级 100/80/20），`renderer_override=OpenGL` → 候选首项 OpenGL，`renderer_plan_reason=="renderer-override-env"`。
  - 不设 override、不设环境变量 → 候选 `D3D11, SoftwareSDL, OpenGL`，reason `platform-default-order`。
  - `d3d11_driver_hint="software"`、无 override → 首项 SoftwareSDL，reason `d3d11-driver-hint-software`。
  - 测试开始前用 `_putenv_s("MVP_RENDERER_BACKEND", "")` 与 `_putenv_s("MVP_D3D11_DRIVER_HINT", "")` 清空环境，结束后恢复原值。
- **验收**：CTest `-R 'core_playback_strategy|player_|abr_'` 全过；R-COMMON。

---

## 第 3 章 框架结构优化

### T16 统一环境变量读取函数

- **现状**：以下 8 处各自实现了 getenv 包装：`src/audio_player.cpp`（`getEnvironmentValueCopy`）、`src/core/playback_strategy.cpp`（`readEnvVar`）、`src/core/player_core.cpp`（`envFlagEnabled` 及 VAAPI 处裸 `std::getenv`）、`src/logger.cpp`（`readEnvVar`）、`src/render/d3d11_video_renderer.cpp`、`src/render/opengl_video_renderer.cpp`、`src/render/vulkan_video_renderer.cpp`（均为 `readEnvVar`），以及 `diagnostic_support` 中 `ScopedEnvOverride` 附近与 `runVulkanDiagnostics` 内的 lambda。
- **新增**：`include/platform/env.h`、`src/platform/env.cpp`（加入 `MVP_PLAYER_SOURCES`）：
  ```cpp
  namespace vp::platform {
  std::optional<std::string> readEnvVar(const char* key);   // Windows 用 _dupenv_s，其他用 std::getenv
  bool envFlagEnabled(const char* key);                     // 以 player_core.cpp 现有 envFlagEnabled 的判定规则为准，逐字复制
  }
  ```
- **修改步骤**：逐个文件替换为 `platform::readEnvVar` / `platform::envFlagEnabled`，删除本地实现。**`logger.cpp` 不替换**（日志初始化早于其他模块，保持独立，回溯记录原因）。
- 每替换一个文件构建一次。
- **验收**：R-COMMON；`--opengl-output-color-check`（读 `MVP_OPENGL_3DLUT_FILE`）、`--d3d11-hdr-output-check`、`--forced-failsession-check`（读注入变量）均与基线一致。

### T17 VideoPlayer 门面去除重复状态

- **证据**：`PlayerCore` 会因热键自行修改音量/倍速/字幕开关（`player_core.cpp` 中 `consumeVolumeChangeRequest` → `setVolume`、倍速、`toggleSubtitleEnabled`），但 `VideoPlayer::getVolume()` 返回门面缓存 `volume_`；`VideoPlayer::open()` 又用缓存覆盖：`core_player_->setVolume(volume_); setPlaybackSpeed(playback_speed_); setSubtitleEnabled(subtitle_enabled_);`。
- **修改步骤**：
  1. 删除 `VideoPlayer` 成员 `volume_`、`playback_speed_`、`prefer_hardware_decode_`、`preferred_renderer_`、`subtitle_enabled_`。
  2. 对应 setter 直接转发 `core_player_->setX(v)`；getter 直接返回 `core_player_->getX()`。
  3. `open()` 中删除这些值的重新下发（PlayerCore 自己保存）。保留外部字幕 `subtitle_items_` 重新下发逻辑（PlayerCore 的 `clearExternalSubtitles()` 在 open 前调用，属于既有语义，不改）。
  4. 删除 `open()` 中永远不会执行的 `if (!core_player_) { core_player_ = std::make_unique<...>(); }`；把成员声明改为 `const std::unique_ptr<core::PlayerCore> core_player_;`，并删除所有 `core_player_ ? ... : default` 判空，直接调用。
  5. 确认 `PlayerCore::setVolume/setPlaybackSpeed/setSubtitleEnabled/setPreferHardwareDecode/setPreferredRenderer` 在未 open 时只写成员不访问资源（读源码确认；若会访问空指针则停止报告）。
- **验收**：R-COMMON；`--settings-persistence-check`、`--delay-adjust-check .\juren-30s.mp4 .\samples\subtitles\opengl_ass_style_validation.ass`、`--interaction-freeze-check` PASS/0；人工项：播放中用 `+`/`-` 改音量，`PageDown` 切下一项后音量保持。

### T18 PlayerCore 诊断计数器收拢

- **控制点**：`include/core/player_core.h` 中从 `demux_video_packets_` 到 `illegal_pipeline_transitions_` 的 `std::atomic` 计数器（约 41 个）；`PlayerCore::resetDiagnostics`、`PlayerCore::getDiagnosticsSnapshot`。
- **修改步骤**：
  1. 在 `PlayerCore` 私有区新增 `struct RuntimeCounters`，把上述计数器原样移入（类型、初值、名字去掉尾部下划线以外不变，例如 `std::atomic<uint64_t> demux_video_packets{0};`）。`video_send_packet_last_ret_` 的初值保持 `std::numeric_limits<int>::min()`。
  2. `RuntimeCounters` 提供 `void reset();`（逐个 `store` 为初值，`video_send_packet_last_ret` 重置为 `kVideoSendPacketRetNotSet`）与 `void fillSnapshot(DiagnosticsSnapshot& out) const;`（逐个 `load` 到同名快照字段）。
  3. 成员 `RuntimeCounters counters_;`；全文件把 `xxx_.fetch_add` / `xxx_.load` / `xxx_.store` 替换为 `counters_.xxx...`。
  4. `resetDiagnostics()` 中被移入的计数器 `store` 改为一次 `counters_.reset();`，其余语句（渲染器 reset、队列 reset、时间戳）保持。
  5. `getDiagnosticsSnapshot()` 中对应的赋值改为一次 `counters_.fillSnapshot(snapshot);`，**位置放在原第一条计数器赋值处**，保证 `runtime_drop_total` 等派生字段仍在其后计算。
  6. `maybeLogDiagnostics` 的 `[diag:...]` 日志输出格式与字段顺序不变。
- **验收**：R-COMMON；`--performance-log-check`、`--forced-failsession-check`、`--close-reopen-serial-check` 报告键集合与基线一致（0.6 方法）；日志中 `[diag:` 行的键名序列与基线一致（用正则提取 `key=` 对比）。

### T19 渲染器诊断字段分组

- **前置**：T10、T18 完成。
- **控制点**：`include/render/video_renderer.h` 的 `RendererDiagnostics`；`include/core/player_core.h` 的 `DiagnosticsSnapshot` 中 `display_copy_*`、`renderer_opengl_*`、`renderer_d3d11_*` 字段；所有读取方（`grep -rn "renderer_opengl_\|renderer_d3d11_\|display_copy_" src include`）。
- **修改步骤**：
  1. `RendererDiagnostics` 改为三个嵌套结构：`DisplayCopyStats display_copy;`、`OpenGLRendererDiagnostics opengl;`、`D3D11RendererDiagnostics d3d11;`。字段名去掉 `display_copy_`/`opengl_`/`d3d11_` 前缀（如 `opengl_output_lut_path` → `opengl.output_lut_path`），类型与默认值不变。
  2. D3D11/OpenGL 渲染器的 `getDiagnostics()` 改为写嵌套字段。
  3. `DiagnosticsSnapshot` 删除全部 `display_copy_*`、`renderer_opengl_*`、`renderer_d3d11_*` 扁平字段，新增一个成员 `render::RendererDiagnostics renderer;`。
  4. `PlayerCore::getDiagnosticsSnapshot` 中约 60 行逐字段复制替换为 `snapshot.renderer = renderer_diagnostics;`。
  5. 所有读取方改访问路径；**打印出的报告键字符串一个字都不改**（例如 `std::cout << "d3d11-hdr-output-check.present_count=" << diag.renderer.d3d11.present_count`）。
- **验收**：`--d3d11-hdr-output-check`、`--opengl-output-color-check`、`--opengl-output-color-icc-check`、`--performance-log-check` 报告键集合与基线一致；`tools/run_windows_ci_gate.ps1` 中引用的键（`grep -o "[a-z0-9-]*\.[a-z_0-9.]*" tools/*.ps1` 抽查）在新输出中都存在。

### T20 解码器工厂描述表

- **控制点**：`src/decoder/decoder_factory.cpp` → `DecoderFactory::probeCapabilities` 中的 `switch (support.backend)`、`DecoderFactory::backendName`。
- **修改步骤**：
  1. 匿名命名空间新增：
     ```cpp
     struct DecoderBackendDescriptor {
         DecoderBackend backend;
         const char* name;
         std::initializer_list<const char*> codecs;
     };
     ```
     以及表 `kDecoderDescriptors`，内容与现有 switch **完全一致**：
     D3D11VA {h264,hevc,vp9,av1}；DXVA2 {h264,hevc,vp9}；VAAPI {h264,hevc,vp9,av1}；VideoToolbox {h264,hevc,vp9}；Software {h264,hevc,vp9,av1,aac,mp3,opus}；CUDA {}。名称与 `backendName` 现有返回值一致（缺失项保持 `backendName` 原 default 返回值）。
  2. `probeCapabilities` 改为查表填充 `supported_codecs`；`backendName` 改为查表，未找到返回原 default 字符串。
  3. `selectBackendOrder` 不改。
- **新增单元测试** `tests/decoder_factory_tests.cpp`，CTest `core_decoder_order`：
  - Windows 能力：D3D11VA(hw, prio100) + Software(prio10)；codec `h264`，`prefer_hardware=true` → `{D3D11VA, Software}`；`false` → `{Software}`。
  - codec `mpeg2video`（不在任何表中）→ `{Software}`（来自“软件解码强制兜底”）。
  - codec `H264`（大写）→ 与 `h264` 结果相同。
  - 所有后端 `backendName` 返回值与修改前一致（修改前先运行一次记录到测试期望值）。
- **验收**：CTest `-R 'core_decoder_order|player_|abr_'` 全过；`--windows-backend-check` PASS/0。

### T21 SDL 子系统初始化归属统一

- **证据**：`src/display.cpp` `SDL_Init(VIDEO|AUDIO)` 与 `close()` 中无条件 `SDL_Quit()`；`src/render/d3d11_video_renderer.cpp` `SDL_Init(VIDEO|AUDIO)` 与 close 中无条件 `SDL_Quit()`；`src/render/opengl_video_renderer.cpp` 多处 `SDL_Init/SDL_Quit`；只有 `src/render/vulkan_video_renderer.cpp` 按“自己初始化的子系统”释放；`AudioPlayer` 从不初始化音频子系统，依赖渲染器顺带初始化。
- **新增**：`include/platform/sdl_subsystem.h`、`src/platform/sdl_subsystem.cpp`（加入 `MVP_PLAYER_SOURCES`）：
  ```cpp
  namespace vp::platform {
  class SdlSubsystemGuard {
  public:
      SdlSubsystemGuard() = default;
      explicit SdlSubsystemGuard(Uint32 flags);   // 只对 SDL_WasInit 未初始化的位调用 SDL_InitSubSystem，记录 owned_
      ~SdlSubsystemGuard();                        // SDL_QuitSubSystem(owned_)
      SdlSubsystemGuard(SdlSubsystemGuard&&) noexcept;
      SdlSubsystemGuard& operator=(SdlSubsystemGuard&&) noexcept;
      SdlSubsystemGuard(const SdlSubsystemGuard&) = delete;
      SdlSubsystemGuard& operator=(const SdlSubsystemGuard&) = delete;
      bool ok() const;                             // 请求的所有位当前均已初始化
      const char* lastError() const;
  private:
      Uint32 owned_{0};
      bool ok_{false};
      std::string error_;
  };
  }
  ```
  实现以 `vulkan_video_renderer.cpp` 中 `ensureSdlSubsystems`/`releaseSdlSubsystems` 的逻辑为准逐字迁移。
- **修改步骤**（每个文件单独构建验证一次，顺序固定）：
  1. `vulkan_video_renderer.cpp`：改用 `SdlSubsystemGuard sdl_guard_` 成员替代本地两个函数。
  2. `display.cpp`：`SDL_Init(...)` → `sdl_guard_ = platform::SdlSubsystemGuard(SDL_INIT_VIDEO | SDL_INIT_AUDIO)`，失败按原错误分支处理；删除 `close()` 中的 `SDL_Quit()`，改为 `sdl_guard_ = {}`（在窗口/渲染器销毁之后）。
  3. `d3d11_video_renderer.cpp`：同上。
  4. `opengl_video_renderer.cpp`：运行时路径同上；`probeSystemDiagnostics` 中的 `SDL_Init/SDL_InitSubSystem/SDL_QuitSubSystem/SDL_Quit` 改为局部 `SdlSubsystemGuard probe_guard(SDL_INIT_VIDEO);`。
  5. `audio_player.cpp`：`AudioPlayer` 新增成员 `platform::SdlSubsystemGuard sdl_audio_guard_;`，在打开音频设备前 `sdl_audio_guard_ = platform::SdlSubsystemGuard(SDL_INIT_AUDIO);`，失败按原“音频初始化失败、继续纯视频”路径处理；关闭设备后释放。
  6. 全局 grep：`src/` 中除 `sdl_subsystem.cpp` 外不得再出现 `SDL_Quit()`（`main.cpp`/诊断中若有 `SDL_Quit`，记录在回溯，不改）。
- **验收**：R-COMMON；`--renderer-fallback-check`（会依次创建/销毁多个渲染器）、`--ui-interaction-check`、`--close-reopen-serial-check` PASS/0；`MVP_RENDERER_BACKEND=software` 和 `=opengl` 各跑一次 `--close-reopen-serial-check` PASS/0。

### T22 视频解码会话拆分（P6 第一步）

- **前置**：T18 完成；阅读 `C:/Users/PVT01/Desktop/ai-agents/ai守则/CppQt_KnowledgeBase/90-AI上下文包/AI编码指令.md`、`10-所有权与生命周期/借用悬挂的三道防线.md`，并在回溯写明采用的条款。
- **控制点**（`src/core/player_core.cpp`）：`initDecoders`、`releaseDecoders`、`configureD3D11HardwareFramesContext`、`configureHardwareFramesContext`、`tryConfigureHardwareDecode`、`selectVideoPixelFormat`、`selectSoftwarePixelFormat`、`prepareVideoOutputFrame`、`ensureVideoScaler`、`convertVideoFrameToYuv420`、`releaseVideoScaler`；成员 `video_codec_ctx_`、`video_hw_device_ctx_`、`video_hw_pixel_fmt_`、`video_decoder_backend_`、`video_sws_ctx_`、`video_sws_src_width_`、`video_sws_src_height_`、`video_sws_src_fmt_`、`video_time_base_`。
- **本任务只做第一步**：新建 `include/core/video_decoder_resources.h`、`src/core/video_decoder_resources.cpp`，内容为 RAII 删除器与资源持有结构：
  ```cpp
  namespace vp::core {
  struct AvCodecContextDeleter { void operator()(AVCodecContext* p) const noexcept; };   // avcodec_free_context
  struct AvBufferRefDeleter   { void operator()(AVBufferRef* p) const noexcept; };      // av_buffer_unref
  struct SwsContextDeleter    { void operator()(SwsContext* p) const noexcept; };       // sws_freeContext
  using CodecContextPtr = std::unique_ptr<AVCodecContext, AvCodecContextDeleter>;
  using BufferRefPtr    = std::unique_ptr<AVBufferRef, AvBufferRefDeleter>;
  using SwsContextPtr   = std::unique_ptr<SwsContext, SwsContextDeleter>;
  }
  ```
  然后把 `PlayerCore` 中 `video_codec_ctx_`、`video_hw_device_ctx_`、`video_sws_ctx_`、`audio_codec_ctx_`、`audio_swr_ctx_`（`SwrContext` 同样加删除器）从裸指针改为上述智能指针：
  - 读取处用 `.get()`；
  - 原 `avcodec_free_context(&video_codec_ctx_)` 等释放调用改为 `.reset()`；
  - 原赋值 `video_codec_ctx_ = avcodec_alloc_context3(...)` 改为 `.reset(avcodec_alloc_context3(...))`；
  - `video_codec_ctx_->get_format` 回调、`opaque` 等通过 `.get()` 设置，逻辑不变；
  - **锁范围不变**：所有原在 `video_codec_mutex_`/`audio_codec_mutex_` 内的释放仍在锁内调用 `.reset()`。
- 不新建 `VideoDecoderSession` 类（留待后续任务，需单独审批）。
- **验收**：R-COMMON；`.\tools\run_all_checks.ps1`（17 样本）退出 0；`--frame-step-check`、`--screenshot-check .\juren-30s.mp4`、`--forced-failsession-check` PASS/0；`MVP_RENDERER_BACKEND=software` 下 `--screenshot-check` 和 `--seek-burst-serial-check` PASS/0；按 `50-反模式清单/50-反模式速查表.md` 10 项自检写入回溯。

### T23 Demuxer 封装 AVFormatContext 访问

- **证据**：`include/demuxer.h` `AVFormatContext* getFormatContext() const`；调用方：`player_core.cpp`（3 处，锚点 `getFormatContext()`）、`main.cpp`/诊断（3 处）。调用方在 Demuxer 的 `mutex_` 外读取 `fmt_ctx->streams[...]`。
- **本任务只做调用点盘点与最小封装**：
  1. 在 Demuxer 新增两个只读查询（内部加 `mutex_`）：
     - `std::string videoCodecName() const;`（替代 `player_core.cpp` 中 `probeVideoCodecName(fmt_ctx, info)` 的用途，逐字复制其逻辑）
     - `const AVCodecParameters* codecParameters(int stream_index) const;`（返回指针仅在 Demuxer 打开期间有效，头文件注释一行写明）
  2. 只替换 `player_core.cpp` 中能被上述两个函数覆盖的调用；其余调用保留 `getFormatContext()`，在回溯列出未替换的调用点和原因。
  3. 不删除 `getFormatContext()`。
- **验收**：R-COMMON；17 样本格式回归退出 0。

### T24 构建与告警收敛

- **CMP0144**：在 `CMakeLists.txt` 第 2 行 `project(...)` 之后插入：
  ```cmake
  if(POLICY CMP0144)
      cmake_policy(SET CMP0144 NEW)
  endif()
  ```
  验收：配置输出无 `CMP0144` 警告，且仍出现 `-- Quill: enabled`。若出现 `Quill: disabled`，回退本条并报告。
- **C4244**：`src/render/d3d11_video_renderer.cpp` 锚点 `out_metadata.MaxContentLightLevel = content_light->MaxCLL;`，改为：
  ```cpp
  out_metadata.MaxContentLightLevel = static_cast<UINT16>(std::min<unsigned int>(content_light->MaxCLL, 0xFFFFu));
  out_metadata.MaxFrameAverageLightLevel = static_cast<UINT16>(std::min<unsigned int>(content_light->MaxFALL, 0xFFFFu));
  ```
  文件已包含 `<algorithm>` 则无需新增 include（先 grep）。
- **C4702**：在 T10–T12 迁移完成后执行。对每个告警行，确认是否是 `#if !defined(__linux__) ... return false; #endif` 之后的代码；若是，把函数体剩余部分包进 `#else ... #endif`（保持 Linux 编译路径不变）。不得用 pragma 关闭。
- **目录级设置**：把 `CMakeLists.txt` 中 `include_directories(...)`（约 393 行起的那一个块）改为 `target_include_directories(mvp_core PUBLIC ...)` 中已存在的项（若已在 `mvp_core` 的列表里则直接删除该块）；SDL 外部路径的 `include_directories(${SDL2_PATH}/include)` 与 `link_directories(${SDL2_PATH}/lib/x64)` 改为在 `mvp_core` 上 `target_include_directories` / `target_link_directories(mvp_core PUBLIC ...)`；FFmpeg、Quill 同理。`set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /W4")` 改为 `target_compile_options(mvp_core PRIVATE /W4)` 和 `target_compile_options(${PROJECT_NAME} PRIVATE /W4)`。
  验收：`.\build.bat Debug` 与 `.\build.bat Debug playlist` 都成功；在 `build-playlist-sdk` 的 `mvp_playlist.vcxproj` 中 grep 不到 `ffmpeg`、`SDL2`、`quill` 路径。
- 总验收：Debug/Release 构建日志中 `C4244`、`C4702`、`CMP0144` 出现次数为 0（`Select-String` 统计）。

---

## 第 4 章 高风险阶段（只交设计与独立原型，经用户确认后才允许接入）

本章任务**禁止修改** `PlayerCore`、`VideoPlayer`、`IVideoRenderer` 的任何现有声明。

### T25 异步控制邮箱原型（P7）

- **用户已确认**：允许异步控制 API。
- **新增**：`include/core/control_mailbox.h`、`src/core/control_mailbox.cpp`、`tests/control_mailbox_tests.cpp`（CTest `core_control_mailbox`）。不加入任何播放流程。
- **接口（固定）**：
  ```cpp
  namespace vp::core {
  enum class ControlCommandType { Open, Play, Pause, Seek, Stop, Close };
  enum class ControlSubmitResult { Accepted, RejectedFull, RejectedClosed, RejectedStaleSession };
  enum class ControlCompletion { Completed, Rejected, Cancelled, Failed };
  struct ControlCommand { uint64_t command_id; uint64_t session_id; ControlCommandType type; double seek_seconds{0.0}; std::string path; };
  struct ControlResult  { uint64_t command_id; uint64_t session_id; ControlCompletion completion; int error_code{0}; };

  class ControlMailbox {
  public:
      explicit ControlMailbox(std::size_t capacity);
      ControlSubmitResult submit(ControlCommand command);                       // 满→RejectedFull；关闭后→RejectedClosed；session_id < current→RejectedStaleSession
      bool waitPop(ControlCommand& out, std::chrono::milliseconds timeout);    // 带谓词等待；关闭且空→false
      void setCurrentSession(uint64_t session_id);
      std::vector<ControlCommand> close();                                     // 置关闭、唤醒全部等待者、返回未执行命令（调用方据此回执 Cancelled）
      std::size_t size() const;
  };
  }
  ```
  Close 命令必须插入队首（优先级高于普通命令）。
- **测试用例（全部必须有）**：容量满拒绝；关闭后拒绝；旧会话拒绝；Close 插队到队首；`close()` 唤醒阻塞中的 `waitPop`（另起线程等待，主线程 close，用 `join` 回收，**不得 detach**）；`close()` 返回剩余命令的顺序与入队顺序一致（Close 除外）。
- **前置阅读**：`LLFC-Concurrency/06`、`09`、`26`、`28` 号笔记；回溯写明采用条款（谓词等待、显式关闭、有界容量）。
- **交付后停止**，等待用户确认接入方案。

### T26 硬解设备借用视图设计（P8）

- 只交付：`include/render/native_device_view.h`（声明）与回溯中的设计说明，不改调用点。
  ```cpp
  namespace vp::render {
  enum class NativeDeviceKind { None, D3D11 };
  struct NativeDeviceView {
      NativeDeviceKind kind{NativeDeviceKind::None};
      void* handle{nullptr};   // 借用：仅在渲染器 init 成功到 close 之间有效，禁止保存
  };
  }
  ```
- 设计说明必须回答：当前唯一调用点（`PlayerCore::tryConfigureHardwareDecode`，锚点 `nativeDeviceHandle()`）如何改为 `nativeDeviceView()`；`HwDeviceFactory` 如何根据 `kind` 校验；OpenGL 渲染器当前 `nativeDeviceHandle` 返回什么、是否与 D3D11VA 共享设备；设备丢失与关闭顺序。
- **交付后停止**。

### T27 DLL SDK 头文件草案

- 方向已确认：自有窗口、宿主显式泵事件、窄 C ABI、opaque handle。
- 只交付 `include/mvp_sdk/mvp_player.h`（纯 C，`extern "C"`，不包含任何 C++/FFmpeg/SDL 头），声明：
  `mvp_get_abi_version`、`mvp_player_create`、`mvp_player_destroy`、`mvp_player_open`（UTF-8 路径）、`mvp_player_play`、`mvp_player_pause`、`mvp_player_seek`、`mvp_player_stop`、`mvp_player_close`、`mvp_player_pump_events`、`mvp_player_get_state`、`mvp_player_last_error`（返回 DLL 内部字符串，生命周期到下一次调用为止）。
  所有函数返回 `int` 错误码（0 成功），句柄类型 `typedef struct mvp_player mvp_player;`。
- 头文件顶部注释（不超过 5 行）写明：线程要求（所有调用必须在创建句柄的线程）、`destroy` 前必须 `close`、字符串编码 UTF-8。
- 不实现 DLL，不改 CMake。**交付后停止**。

---

## 第 5 章 已核实但本轮不处理的问题（只记录，不修改）

| 问题 | 位置 | 不处理原因 |
|---|---|---|
| 两套队列（`ThreadSafeQueue` 与 `FrameQueue`）职责重叠，`FrameQueue::flushed_` 无效 | `include/thread_safe_queue.h`、`include/core/frame_queue.h` | 涉及全部管线线程，需在 T25 接入后统一设计 |
| `std::recursive_mutex video_codec_mutex_/audio_codec_mutex_` 可能无需递归 | `include/core/player_core.h` | 需证明无重入路径，留到解码会话拆分时处理 |
| 插件 ABI 名义 C 链接、实际传 `std::string`/`std::function`/`unique_ptr`；卸载 DLL 后滤镜实例生命周期 | `include/plugin/plugin_api.h`、`src/plugin/plugin_manager.cpp` | 当前无 `createVideoFilter` 调用方，未触发；随 DLL SDK 一并重设计 |
| Logger `shutdown` 与 `dispatchLog` 之间的数据竞争 | `src/logger.cpp` | 只在进程退出时出现，需与插件/线程退出顺序一起处理 |
| `std::cerr/std::cout` 绕过日志（display.cpp 10 处、audio_player.cpp 4 处） | 同左 | 可在 T21 修改这两个文件时一并处理（仅限这两个文件） |
| `SettingsManager` 忽略 `[section]`，同名键覆盖 | `src/config/settings_manager.cpp` | 改变配置文件语义，需用户确认 |
| 解析类用 `try/catch(...)` 吞异常（ass/srt/hls/dash/playlist） | 各解析器 | 改为 `std::from_chars` 会影响宽松解析行为，需逐一建测试后再改 |
| `VideoFilterChain`/`AudioFilterChain` 无使用者，与 `FilterPipeline` 重复 | `src/filters/` | 需确认插件是否依赖 |
| `video_player.h`/`player_core.h` 公开头直接包含 FFmpeg | `include/` | 需 Pimpl，属于 SDK 设计范围 |
| `saveAppSettings` 12 个参数（多个 `double` 并排） | `src/app/app_settings.cpp`（T13 后） | 改签名影响面大，T13 完成后单独提任务 |

---

## 附：执行顺序总表

| 顺序 | 任务 | 依赖 |
|---|---|---|
| 1 | T1 删除离线程发送分支 | 无 |
| 2 | T2 探测负数索引 | 无 |
| 3 | T3 位置节流竞争 | 无 |
| 4 | T4 调度器致命通知 | 无 |
| 5 | T5 音频锁外构造 | 无 |
| 6 | T6 配置原子写入 | 无 |
| 7 | T7 诊断公共辅助 | 无 |
| 8–13 | T8→T12 诊断迁移 | T7 |
| 14 | T13 CLI/配置拆分 | T8（三个字幕策略名函数） |
| 15 | T14 播放主循环拆分 | T13 |
| 16 | T15 渲染偏好接线 | T13、T14 |
| 17 | T16 环境变量统一 | T7 |
| 18 | T17 门面去重复状态 | 无 |
| 19 | T18 计数器收拢 | 无 |
| 20 | T19 渲染诊断分组 | T10、T18 |
| 21 | T20 解码器工厂描述表 | 无 |
| 22 | T21 SDL 子系统归属 | 无 |
| 23 | T22 解码资源 RAII | T18 |
| 24 | T23 Demuxer 封装 | 无 |
| 25 | T24 构建与告警 | T10–T12 |
| 26–28 | T25–T27 高风险设计 | 交付后停止 |
