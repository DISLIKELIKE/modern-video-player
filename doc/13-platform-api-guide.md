# 平台 API 与项目 API 导读

本文解释项目文档中“平台 API 细节”的含义，列出当前代码实际使用的主要 API，并说明音视频开发面试中哪些内容需要熟练掌握、哪些只需理解对象模型和调用顺序、哪些可以使用时查阅官方文档。

相关材料：

- [音视频开发工程师面试讲解指南](11-audio-video-interview-guide.md)
- [面试源码导读与注释版代码块](12-interview-code-walkthrough.md)
- [视频渲染](04-rendering.md)
- [构建与平台能力](08-build-platform.md)

## 1. API 是什么

API 是 Application Programming Interface，即一个模块向其他模块提供的可调用接口和使用约定。

API 不只是函数名，还包括：

- 函数的参数、返回值和错误码。
- 类、接口、结构体和枚举。
- 数据所有权与对象生命周期。
- 调用顺序和线程约束。
- 同步规则、状态变化和失败语义。

例如 `avcodec_send_packet()` 和 `avcodec_receive_frame()` 是 FFmpeg API。真正掌握这组 API，不只是知道函数名称，还要理解 `EAGAIN`、一个 packet 对应零到多个 frame、EOF drain 和 codec context 的线程约束。

## 2. 什么是平台 API

平台 API 是由操作系统、图形系统、音频设备框架或平台相关运行库提供的接口，用于访问窗口、输入、音频设备、GPU、硬件解码器和动态库等系统资源。

本项目中的典型平台 API 包括：

| 类别 | API/对象示例 | 用途 |
| --- | --- | --- |
| SDL2 | `SDL_CreateWindow`、`SDL_OpenAudioDevice`、`SDL_PollEvent` | 跨平台窗口、事件和音频设备 |
| D3D11/DXGI | `D3D11CreateDevice`、`ID3D11Texture2D`、`IDXGISwapChain::Present` | Windows GPU 渲染和硬件帧共享 |
| OpenGL | `glTexSubImage2D`、`glUseProgram`、`glDrawArrays` | 跨平台 GPU 纹理上传和 shader 渲染 |
| Vulkan | `vkCreateDevice`、`vkQueueSubmit`、`vkQueuePresentKHR` | 显式 GPU 资源、命令与同步 |
| FFmpeg 硬件设备 | `av_hwdevice_ctx_create`、`av_hwframe_transfer_data` | D3D11VA、VAAPI 等硬件解码设备接入 |
| Win32/Linux 平台接口 | 窗口句柄、动态库、VAAPI 设备等 | 操作系统集成 |

SDL、OpenGL 和 Vulkan 是跨平台库或图形标准，但它们负责与平台窗口、设备和 GPU 交互，因此在本项目语境中也归入“平台 API”范围。

## 3. 什么是平台 API 细节

“平台 API 细节”指的是把通用设计落实到具体平台时，需要处理的函数参数、结构体字段、flags、错误码、资源创建顺序和线程限制。

以 D3D11 播放路径为例，通用目标是：

> 将视频帧交给 GPU，执行 YUV 到 RGB 色彩转换，并呈现到窗口。

具体平台 API 细节包括：

```cpp
D3D11CreateDevice(...);
device->CreateTexture2D(...);
device->CreateShaderResourceView(...);
context->PSSetShaderResources(...);
context->Draw(...);
swapChain->Present(1, 0);
```

还包括：

- `D3D11_TEXTURE2D_DESC` 各字段如何填写。
- NV12/P010 的 Y plane 和 UV plane 如何创建 shader resource view。
- `HRESULT` 如何检查和转换为诊断信息。
- COM 对象如何通过 `ComPtr` 管理。
- swap chain resize 前后释放和重建哪些资源。
- `Present(1, 0)` 的同步间隔和 flags 如何选择。

这些内容非常重要，但通常不需要逐个背诵。面试时更重要的是能够解释资源模型、数据路径、线程限制和同步原因。

## 4. 三类 API 不要混淆

### 4.1 项目内部 API

项目内部 API 是本项目各组件之间约定的接口：

```cpp
VideoPlayer::open(...)
PlayerCore::seek(...)
IVideoRenderer::renderFrame(...)
ThreadSafeQueue<DemuxPacket>::push(...)
```

它们用于隔离模块和稳定调用关系。例如应用层只依赖 `VideoPlayer`，不直接持有 FFmpeg context。

### 4.2 第三方音视频库 API

FFmpeg API 负责媒体容器、编解码、格式转换和硬件设备抽象：

```cpp
avformat_open_input(...)
av_read_frame(...)
avcodec_send_packet(...)
avcodec_receive_frame(...)
sws_scale(...)
swr_convert(...)
```

FFmpeg 大部分接口是跨平台的。只有硬件 device、hardware frame 和具体平台 device 共享部分与平台高度相关。

### 4.3 平台和设备 API

SDL2、D3D11、OpenGL、Vulkan、Win32 和 VAAPI 等接口直接处理系统资源：

```cpp
SDL_OpenAudioDevice(...)
D3D11CreateDevice(...)
glTexSubImage2D(...)
vkQueueSubmit(...)
```

因此，“API”是总称，“平台 API”是其中与系统、设备和图形后端相关的一类。

## 5. FFmpeg API

### 对应代码

- [demuxer.cpp](../src/demuxer.cpp)
- [player_core.cpp](../src/core/player_core.cpp)
- [embedded_subtitle_loader.cpp](../src/subtitle/embedded_subtitle_loader.cpp)

### 当前项目实际使用的主要 API

| API | 数据类型 | 作用 | 必须理解的语义 |
| --- | --- | --- | --- |
| `avformat_open_input` | `AVFormatContext` | 打开媒体输入 | 网络/文件选项、失败清理 |
| `avformat_find_stream_info` | `AVFormatContext` | 探测 stream 信息 | 探测可能阻塞，结果影响解码器选择 |
| `av_read_frame` | `AVPacket` | 读取压缩 packet | 返回的是压缩数据，不是解码帧 |
| `avcodec_send_packet` | `AVCodecContext`、`AVPacket` | 向 decoder 提交输入 | `EAGAIN` 时必须先 receive |
| `avcodec_receive_frame` | `AVCodecContext`、`AVFrame` | 取解码输出 | 一个 packet 可产生零到多个 frame |
| `avcodec_flush_buffers` | `AVCodecContext` | 清除 decoder 缓存 | seek 后清 B 帧和旧时间线数据 |
| `av_hwframe_transfer_data` | `AVFrame` | 硬件帧复制到软件帧 | copy-back 有 GPU 到 CPU 成本 |
| `sws_scale` | `SwsContext` | 视频像素格式转换 | stride、色彩和位深损失 |
| `swr_convert` | `SwrContext` | 音频重采样和格式转换 | sample format、声道和采样率 |

### 面试必须讲清楚

```cpp
int ret = avcodec_receive_frame(codec, frame);

if (ret == AVERROR(EAGAIN)) {
    // decoder 当前没有可取的帧，需要继续提交 packet。
    ret = avcodec_send_packet(codec, packet);
}

if (packet_queue_eof) {
    // null packet 表示输入结束，要求 decoder 输出内部缓存帧。
    avcodec_send_packet(codec, nullptr);
}
```

需要能够解释：

- send/receive 为什么不是一进一出。
- `EAGAIN` 在 send 和 receive 两侧分别代表什么。
- 为什么 EOF 后还要 drain。
- 为什么 seek 后要同时 flush queue、codec 和音频设备。
- PTS、DTS 和 time base 如何参与呈现顺序与同步。

## 6. SDL2 API

### 对应代码

- [audio_player.cpp](../src/audio_player.cpp)
- [display.cpp](../src/display.cpp)
- [d3d11_video_renderer.cpp](../src/render/d3d11_video_renderer.cpp)
- [opengl_video_renderer.cpp](../src/render/opengl_video_renderer.cpp)
- [vulkan_video_renderer.cpp](../src/render/vulkan_video_renderer.cpp)

### 当前项目实际使用的主要 API

```cpp
SDL_CreateWindow(...);
SDL_CreateRenderer(...);
SDL_CreateTexture(...);
SDL_UpdateYUVTexture(...);
SDL_RenderPresent(...);
SDL_OpenAudioDevice(...);
SDL_PauseAudioDevice(...);
SDL_PollEvent(...);
```

### 需要理解的内容

- `SDL_CreateWindow` 创建平台窗口，其他 renderer 也借助 SDL 建立窗口系统连接。
- `SDL_UpdateYUVTexture` 接收 Y、U、V plane 和各自 pitch。
- `SDL_OpenAudioDevice` 会协商实际设备格式，不能假设返回格式与请求完全一致。
- SDL 音频 callback 是设备消费路径，不能进行解码、文件 I/O 或长时间阻塞。
- `SDL_PollEvent` 必须持续执行，负责窗口和输入事件，也参与播放器控制线程收尾。

### 不需要死记

- 每个窗口 flag 和事件枚举值。
- `SDL_AudioSpec` 的所有字段。
- 所有平台音频驱动名称。
- 每个 SDL 错误字符串的格式。

## 7. D3D11 与 DXGI API

### 对应代码

- [d3d11_video_renderer.cpp](../src/render/d3d11_video_renderer.cpp)
- [hw_device_factory.cpp](../src/platform/hw_device_factory.cpp)

### 当前项目实际使用的对象与 API

```cpp
ID3D11Device
ID3D11DeviceContext
ID3D11Device3
ID3D11Texture2D
ID3D11ShaderResourceView
IDXGISwapChain1
IDXGISwapChain3
IDXGISwapChain4

D3D11CreateDevice(...)
ID3D11Device::CreateTexture2D(...)
ID3D11Device::CreateShaderResourceView(...)
ID3D11Device3::CreateShaderResourceView1(...)
IDXGISwapChain::Present(...)
```

### 对象模型

| 对象 | 作用 |
| --- | --- |
| Device | 创建 GPU 资源，代表 D3D11 设备能力 |
| DeviceContext | 设置 pipeline 状态、提交 draw/copy 命令 |
| Texture2D | 保存视频 plane、render target 或交换链图像 |
| ShaderResourceView | 描述 shader 如何读取 texture |
| RenderTargetView | 描述渲染输出目标 |
| SwapChain | 管理窗口可呈现图像并执行 present |

### 需要理解的内容

- D3D11VA decoder 与 D3D11 renderer 共享 device，才有机会直接消费硬件 surface。
- NV12/P010 是多 plane 格式，需要分别为 Y 和 UV plane 建立可采样 view。
- 硬解、硬件帧和零拷贝是三个不同概念。
- CPU 视频滤镜需要软件可写帧，会阻断 native hardware path。
- `ComPtr` 管理 COM 引用计数，renderer 对外借出的 native device handle 不转移所有权。
- swap chain resize、设备丢失和 HDR capability 都是平台后端必须处理的状态。

### 不需要死记

- `D3D11_TEXTURE2D_DESC` 的每个字段。
- 全部 `DXGI_FORMAT` 枚举。
- shader 编译 API 的完整参数。
- 所有 feature level 和 capability flag 的数值。

## 8. OpenGL API

### 对应代码

- [opengl_video_renderer.cpp](../src/render/opengl_video_renderer.cpp)

### 当前项目实际使用的主要 API

```cpp
glGenTextures(...);
glBindTexture(...);
glTexImage2D(...);
glTexSubImage2D(...);
glUseProgram(...);
glDrawArrays(...);
```

### 需要理解的内容

- OpenGL context 有线程亲和性，资源创建、纹理上传和 draw 必须在正确的 context 线程执行。
- Y、U、V plane 可上传为独立纹理，再由 fragment shader 完成 YUV 到 RGB 转换。
- `glTexImage2D` 定义或重建存储，`glTexSubImage2D` 更新已有纹理内容。
- 跨线程提交 software frame 时必须明确是复制像素还是延长底层 buffer 生命周期。
- shader 中的色彩矩阵和 range 处理会直接影响颜色准确性。

### 不需要死记

- shader 编译和链接的全部样板代码。
- 所有 texture parameter 枚举。
- vertex attribute 的具体 location。
- 每个 OpenGL 扩展字符串。

## 9. Vulkan API

### 对应代码

- [vulkan_video_renderer.cpp](../src/render/vulkan_video_renderer.cpp)

### 当前项目实际使用的主要 API

```cpp
vkCreateInstance(...);
vkCreateDevice(...);
vkQueueSubmit(...);
vkQueuePresentKHR(...);
```

项目还围绕 Vulkan device、queue、swapchain、command buffer、image、staging resource 和 fence 建立资源与呈现流程。

### 需要理解的内容

- Instance 表示 Vulkan 运行时连接，PhysicalDevice 表示物理 GPU，Device 表示逻辑设备。
- Queue 接收 command buffer；command buffer 记录显式 copy 和渲染命令。
- swapchain image 需要 acquire、使用、同步并 present。
- semaphore 主要表达 GPU 队列间依赖，fence 主要供 CPU 等待 GPU 完成。
- 当前项目 Vulkan 路径仍通过 CPU `sws_scale` 转 RGBA 后上传，不属于硬件帧零拷贝。

### 不需要死记

- 每个 `Vk*CreateInfo` 的全部字段。
- graphics pipeline 的全部固定功能参数。
- validation layer 初始化样板。
- 每个 image layout transition 的数值定义。

## 10. FFmpeg 硬件设备 API

### 对应代码

- [hw_device_factory.cpp](../src/platform/hw_device_factory.cpp)
- [player_core.cpp](../src/core/player_core.cpp)

### 关键 API 和类型

```cpp
AVHWDeviceContext
AVHWFramesContext
AVBufferRef

av_hwdevice_ctx_create(...)
av_hwdevice_ctx_alloc(...)
av_hwdevice_ctx_init(...)
av_hwframe_transfer_data(...)
```

### 需要理解的内容

- Windows 主要对应 `AV_HWDEVICE_TYPE_D3D11VA`，Linux 可对应 `AV_HWDEVICE_TYPE_VAAPI`。
- `AVHWDeviceContext` 描述硬件设备；`AVHWFramesContext` 描述该设备上的 frame pool 和格式。
- decoder 输出硬件 `AVFrame` 后，renderer 若支持其 native format，可以直接引用硬件 surface。
- renderer 不支持或 CPU filter 开启时，需要 `av_hwframe_transfer_data` copy-back。
- FFmpeg 的 `AVBufferRef` 使用引用计数，引用和释放必须覆盖跨线程生命周期。

## 11. C++ 标准库 API 是否属于平台 API

`std::thread`、`std::mutex`、`std::condition_variable`、`std::atomic` 和智能指针也是 API，但通常称为 C++ 标准库 API，不称为平台 API。

本项目必须理解的标准库接口包括：

```cpp
std::thread
std::mutex
std::scoped_lock
std::condition_variable
std::atomic
std::unique_ptr
std::shared_ptr
```

面试重点是：

- mutex 保护什么不变量。
- condition variable 的谓词包含哪些停止和 generation 条件。
- atomic 适合单个高频标量，不适合替代复合状态锁。
- thread 在哪个组件创建、由谁 request stop、由谁 join。
- FFmpeg/SDL/GPU 资源如何通过 RAII 管理。

## 12. 面试掌握层级

### 第一层：必须熟练解释

这些 API 直接决定播放正确性：

```text
av_read_frame
avcodec_send_packet
avcodec_receive_frame
avcodec_flush_buffers
av_hwframe_transfer_data
sws_scale
swr_convert
SDL_OpenAudioDevice
SDL audio callback
```

需要能结合 packet、frame、PTS、seek、drain、音频消费时钟和线程模型进行讲解。

### 第二层：掌握对象模型与调用顺序

- SDL window、texture、audio device、event loop。
- D3D11 device、context、texture、view、swapchain。
- OpenGL context、texture、shader、draw、swap。
- Vulkan instance、device、queue、image、command buffer、semaphore、fence。
- FFmpeg hardware device、hardware frames 和 renderer device 共享。

这层不要求默写初始化代码，但需要能画出资源和数据关系。

### 第三层：使用时查官方文档

- 结构体的全部字段。
- flags 和枚举的具体数值。
- shader 编译样板代码。
- 平台错误码全集。
- Vulkan pipeline 或 D3D11 swapchain 的全部初始化参数。
- 不常用扩展和 capability query 的全部分支。

## 13. 面试时如何讲平台 API

推荐从通用问题开始，再落到具体 API：

1. 这组 API 解决什么问题。
2. 输入和输出的数据类型是什么。
3. CPU/GPU/设备之间的数据如何移动。
4. 哪个线程调用，是否存在 context 或 callback 约束。
5. 对象和 buffer 由谁拥有，何时释放。
6. 正常调用顺序是什么。
7. 失败、resize、seek、EOF 或设备丢失时如何恢复。
8. 当前实现是否存在复制、格式损失或性能边界。

可以这样回答：

> 我不会死记 D3D11、OpenGL 或 Vulkan 每个结构体字段，但我理解它们的资源模型、线程约束、数据上传路径和同步方式。在这个项目中，我重点关注解码帧如何进入 renderer、什么时候能直接使用硬件 surface、什么时候必须 copy-back，以及成功 present 后如何推进视频时钟。具体 flags 和初始化参数会根据目标平台和官方文档确认。

## 14. 各岗位的学习重点

| 目标岗位 | 重点 API | 应达到的深度 |
| --- | --- | --- |
| 通用音视频开发 | FFmpeg、SDL audio、线程同步 | 能独立解释解码、同步、seek、EOF 和设备消费 |
| Windows 音视频 | D3D11、DXGI、D3D11VA | 能解释 device 共享、NV12/P010、swapchain 和零拷贝条件 |
| Linux 音视频 | VAAPI、平台窗口/显示接口 | 能解释 device/frame context 和软件回退 |
| 图形渲染 | OpenGL/Vulkan/D3D11 | 能解释纹理、shader、色彩、命令提交和同步 |
| 播放器架构 | 项目内部 API、FFmpeg、并发 API | 能解释模块边界、状态机、生命周期和失败恢复 |

## 15. 自检问题

1. API 为什么不仅是一个函数名？
2. 项目内部 API 与平台 API 的区别是什么？
3. FFmpeg API 哪些部分是跨平台的，哪些与硬件平台相关？
4. `avcodec_send_packet` 返回 `EAGAIN` 时为什么不能继续送新 packet？
5. `SDL_OpenAudioDevice` 返回的实际格式为什么可能与请求不同？
6. D3D11 device、context、texture 和 swapchain 各负责什么？
7. D3D11VA decoder 和 renderer 为什么需要共享 device？
8. OpenGL context 为什么影响 renderer 线程设计？
9. Vulkan semaphore 和 fence 分别解决什么同步问题？
10. `av_hwframe_transfer_data` 为什么会影响零拷贝和性能？
11. 哪些平台 API 参数值得理解，哪些可以查文档？
12. 平台 API 调用成功后，如何验证画面、颜色、延迟和资源释放确实正确？

## 16. 结论

- API 是模块对外提供的接口和使用约定。
- 平台 API 是操作系统、窗口、音频设备、GPU 和硬件解码框架提供的接口。
- 平台 API 细节是具体参数、结构体、flags、错误码、调用顺序、线程约束和资源生命周期。
- 面试时应优先掌握数据流、对象模型、同步、所有权、失败恢复和性能代价。
- 结构体全部字段、枚举数值和初始化样板不必死记，但必须知道何时需要查阅和如何验证。
