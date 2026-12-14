# UI 层

本项目没有 Qt Widget 层；用户界面由 SDL/D3D11/OpenGL/Vulkan renderer 的窗口事件、底部控制条 overlay、字幕 overlay 和热键系统组成。

## 一、窗口与视图的组合关系

```mermaid
flowchart TB
    MAIN[main.cpp playback loop]
    VP[VideoPlayer]
    PC[PlayerCore]

    subgraph INPUT[输入层]
        HK[HotkeyManager]
        IPS[IPlaybackInputSource]
        SDL_EVT[SDL / platform events]
        DROP[拖拽打开文件]
    end

    subgraph RENDER_UI[窗口 UI / Overlay]
        VR[IVideoRenderer]
        CTRL[底部控制条<br/>进度/音量/暂停]
        SUB[字幕 overlay]
        TRACK[字幕轨提示]
    end

    subgraph BACKENDS[后端窗口]
        D3D[D3D11VideoRenderer]
        OGL[OpenGLVideoRenderer]
        SDL[SdlVideoRenderer]
        VK[VulkanVideoRenderer]
        DISP[Display legacy]
    end

    MAIN --> VP --> PC
    PC --> VR
    VR --> D3D & OGL & SDL & VK
    DISP -.旧链路.-> RENDER_UI
    HK --> IPS
    SDL_EVT --> IPS
    DROP --> IPS
    IPS --> PC
    PC --> CTRL & SUB & TRACK
```

## 二、UI 职责矩阵

| 组件 | 类型 | 入口 | 主要数据 | 输出请求 |
|---|---|---|---|---|
| `main.cpp` | 事件泵调用方 | playback loop | 播放列表、设置、退出条件 | `player.pumpEvents()` |
| `IPlaybackInputSource` | 接口 | renderer 实现 | 键盘、鼠标、拖拽 | `pollCommand(PlaybackCommand&)` 逐条取出输入命令 |
| `HotkeyManager` | 配置模型 | 设置加载 | action → key code | `actionForKey` |
| `KeyActionMapper` | 共享按键映射 | 各 renderer 持有 | 热键表、静音恢复音量 | 窗口动作（全屏/退出）+ `PlaybackCommand` |
| `PlaybackCommandQueue` | 线程安全命令队列 | 各 renderer 持有 | 待执行命令（上限 256） | 相邻同类增量累加、绝对值取最新 |
| `IRenderOverlaySink` | 接口 | PlayerCore | 字幕、进度、音量、字幕轨 | renderer overlay 状态 |
| `D3D11VideoRenderer` | 窗口 + GPU renderer | RendererFactory | video frame + overlay | 输入请求、诊断 |
| `OpenGLVideoRenderer` | 窗口 + GPU renderer | RendererFactory | video frame + overlay | 输入请求、诊断 |
| `SdlVideoRenderer` | 软件窗口 renderer | RendererFactory | YUV frame + overlay | 输入请求 |
| `VulkanVideoRenderer` | Vulkan 窗口 renderer | RendererFactory | video frame + overlay | 输入请求、诊断 |
| `Display` | legacy SDL 实现 | 旧 Display 路径 | pending frame + SDL texture | 输入请求 |

## 三、输入信号路由

```mermaid
sequenceDiagram
    autonumber
    participant OS as SDL / OS event
    participant REN as Renderer(IPlaybackInputSource)
    participant PC as PlayerCore
    participant VP as VideoPlayer
    participant MAIN as main loop

    MAIN->>VP: pumpEvents()
    VP->>PC: pumpEvents()
    PC->>REN: handleEvents()
    OS-->>REN: keyboard / mouse / drop
    REN->>REN: KeyActionMapper 翻译按键；鼠标/拖拽生成命令
    REN->>REN: PlaybackCommandQueue.push(command)
    loop 直到队列为空
        PC->>REN: pollCommand(command)
        PC->>PC: applyPlaybackCommand：play/pause/seek/setVolume/open request
    end
```

## 四、Overlay 数据流

```mermaid
sequenceDiagram
    autonumber
    participant PC as PlayerCore
    participant TL as SubtitleTimeline
    participant SINK as IRenderOverlaySink
    participant REN as Renderer

    PC->>TL: updateSubtitleOverlay(frame.pts)
    TL-->>PC: 当前字幕文本/样式/位图
    PC->>SINK: setSubtitleItems(...)
    PC->>SINK: setSubtitleClock(...)
    PC->>SINK: setOverlayState(position, duration, volume, paused)
    SINK->>REN: 缓存 overlay 状态
    REN->>REN: renderFrame + present 时绘制
```

## 五、UI 线程模型

| 线程 | 持有者 | 职责 |
|---|---|---|
| main/event thread | `main.cpp`, `PlayerCore::pumpEvents` | 调用 renderer `handleEvents`，取出并执行输入命令 |
| render thread | `Scheduler::renderLoop` | 拉取 VideoFrame 并调用 PlayerCore render callback |
| renderer 内部线程 | 部分后端 / legacy Display | 旧 SDL Display 有独立 render thread；新后端按各自实现 |
| audio callback | SDL audio | 从 AudioPlayer 队列取样本 |

## 六、UI 持久化

| 状态 | 持久化位置 | 何时写 |
|---|---|---|
| 音量 / 倍速 | `config/player_settings.ini` | 程序退出或设置检查 |
| 音频/字幕延迟 | `config/player_settings.ini` | 程序退出或设置检查 |
| 硬解偏好 | `config/player_settings.ini` | 程序退出或设置检查 |
| 热键 | `hotkey.*` | `syncHotkeySettings` |
| 播放列表恢复 | `player.resume_last_playlist`, `player.last_playlist_index` | `saveAppSettings` |
| 窗口位置/大小 | 当前未统一持久化 | — |

## 七、注意点

- `PlayerCore::pumpEvents` 会检查事件线程 id；从非事件线程调用会被忽略并记录 warning。
- renderer 的输入以 `PlaybackCommand` 排队，`PlayerCore::pumpEvents` 按入队顺序逐条执行；相邻同类增量命令（SeekBy、ChangeSpeed、Change*Delay）累加，相邻同类绝对值命令（SeekToRatio、SetVolume、OpenFile）只保留最新。
- 按键到命令的翻译统一在 `input::KeyActionMapper`，新增快捷键动作只需改 `HotkeyManager`、`KeyActionMapper`、`PlaybackCommandType` 与 `PlayerCore::applyPlaybackCommand`。
- 新后端应同时实现 `IVideoRenderer`、`IPlaybackInputSource` 和必要的 `IRenderOverlaySink`，否则 PlayerCore 无法统一接入。

