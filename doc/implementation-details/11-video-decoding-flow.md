# 当前视频解码调用流程

本文只说明当前软件从视频文件到解码帧队列的纯视频解码过程，不展开音频、字幕、A/V 同步、滤镜和渲染。

## 1. 结论概览

当前视频解码分为两个阶段：

1. 初始化阶段：打开媒体容器，找到视频流，根据编码参数创建 FFmpeg 视频解码器。
2. 持续解码阶段：Demux worker 持续读取压缩包，Scheduler 视频解码线程反复请求 `PlayerCore` 解出一帧。

完整数据流如下：

```text
文件路径 std::string
    ↓ PlayerCore::open()
AVFormatContext + AVStream + AVCodecParameters
    ↓ PlayerCore::initDecoders()
AVCodecContext
    ↓ Demuxer::readPacket()
AVPacket（压缩视频数据）
    ↓ DemuxPacket
video_packet_queue_
    ↓ PlayerCore::decodeVideoFrame()
avcodec_send_packet() / avcodec_receive_frame()
    ↓
AVFrame（解码后的像素帧或硬件帧）
    ↓ prepareVideoOutputFrame()
VideoFrame
    ↓
video_queue_（解码完成帧队列）
```

## 2. 初始化阶段

### 2.1 文件路径交给 PlayerCore

外部调用：

```cpp
PlayerCore player;
player.open("test.mp4");
```

入口为 `PlayerCore::open(const std::string& filename)`，实现在 `src/core/player_core.cpp`。

`PlayerCore` 创建 `Demuxer`，再把文件路径交给它：

```cpp
demuxer_ = std::make_unique<Demuxer>();
demuxer_->open(filename);
```

此时输入数据只是文件路径，还没有产生压缩包或解码画面。

### 2.2 Demuxer 打开媒体容器

`Demuxer::open()` 依次调用：

```cpp
avformat_open_input(&format_ctx_, filename.c_str(), nullptr, &options);
avformat_find_stream_info(format_ctx_, nullptr);
detectStreams();
```

`avformat_open_input()` 得到：

```cpp
AVFormatContext* format_ctx_;
```

`AVFormatContext` 表示已经打开的媒体容器，内部保存流列表、容器状态和输入读取状态。

`avformat_find_stream_info()` 和 `detectStreams()` 找到视频流，并记录：

```text
视频流索引
视频宽度和高度
帧率
视频 time base
视频编码参数
```

这一阶段的核心数据是：

```text
AVFormatContext
    ↓
AVStream
    ↓
AVCodecParameters
```

`AVCodecParameters` 不包含解码器运行状态，它只是描述该视频流如何编码，例如：

```text
codec_id = H.264 / HEVC / AV1
width / height
profile
extradata，例如 H.264 SPS/PPS
```

### 2.3 创建视频解码器实例

`PlayerCore::initDecoders()` 取得视频流：

```cpp
AVFormatContext* format_context = demuxer_->getFormatContext();
AVStream* video_stream = format_context->streams[media_info.video_stream_idx];
```

根据 `codec_id` 查找对应的 FFmpeg 解码器实现：

```cpp
const AVCodec* codec =
    avcodec_find_decoder(video_stream->codecpar->codec_id);
```

然后分配解码器上下文：

```cpp
video_codec_ctx_ = avcodec_alloc_context3(codec);
```

把流编码参数复制到解码器上下文：

```cpp
avcodec_parameters_to_context(video_codec_ctx_, video_stream->codecpar);
```

最后打开解码器：

```cpp
avcodec_open2(video_codec_ctx_, codec, nullptr);
```

初始化阶段最终得到：

```cpp
AVCodecContext* video_codec_ctx_;
```

它是一个已经打开、可以接收压缩视频 `AVPacket` 的解码器实例。

## 3. 持续读取压缩视频包

播放开始后，Demux worker 循环执行：

```cpp
PacketPtr packet(av_packet_alloc());
demuxer_->readPacket(packet.get());
```

`Demuxer::readPacket()` 内部调用：

```cpp
av_read_frame(format_ctx_, packet);
```

每次成功读取一个 `AVPacket`。它仍是 H.264、HEVC、AV1 等压缩码流，不是像素画面。

关键字段包括：

```cpp
packet->data;
packet->size;
packet->pts;
packet->dts;
packet->duration;
packet->stream_index;
```

Demux worker 根据 `stream_index` 判断该 packet 属于哪条流。视频 packet 满足：

```cpp
packet->stream_index == media_info.video_stream_idx
```

视频 packet 被包装成：

```cpp
struct DemuxPacket {
    PacketPtr packet;
    TimelineSerial serial;
};
```

然后放入视频包队列：

```cpp
video_packet_queue_->push(
    DemuxPacket{std::move(packet), demux_serial},
    20
);
```

单看解码功能时，可以把 `video_packet_queue_` 理解为：

```text
等待视频解码器处理的压缩 AVPacket 队列
```

## 4. Scheduler 如何调用视频解码接口

### 4.1 Scheduler 不直接调用 FFmpeg

Scheduler 不持有 `AVCodecContext`，也不直接调用 `avcodec_send_packet()`。它保存的是一个可调用函数：

```cpp
std::function<bool(VideoFrame&)> video_decoder_;
```

`PlayerCore` 初始化时向 Scheduler 注册解码回调：

```cpp
scheduler_.setVideoDecoder(
    [this](VideoFrame& frame) {
        return decodeVideoFrame(frame);
    }
);
```

完整含义是：

```cpp
scheduler_.setVideoDecoder(
    [this](VideoFrame& frame) {
        return this->decodeVideoFrame(frame);
    }
);
```

因此建立了以下调用关系：

```text
Scheduler::video_decoder_(frame)
    ↓ lambda 转调
PlayerCore::decodeVideoFrame(frame)
```

Scheduler 只知道“调用这个函数可以尝试得到一个 `VideoFrame`”，不需要知道内部使用的是 H.264、HEVC、软件解码还是硬件解码。

### 4.2 Scheduler 视频解码线程

`Scheduler::start()` 创建视频解码线程，该线程运行：

```cpp
Scheduler::videoDecoderLoop();
```

忽略暂停、背压和状态控制后，核心逻辑可以简化为：

```cpp
while (running_) {
    VideoFrame frame;

    if (!video_decoder_(frame) || !frame.valid) {
        continue;
    }

    video_queue_->push(std::move(frame));
}
```

这里的三个步骤是：

1. 创建一个空 `VideoFrame`，用于接收解码结果。
2. 调用 `video_decoder_(frame)`，实际进入 `PlayerCore::decodeVideoFrame(frame)`。
3. 成功得到有效帧后，把它移动到 `video_queue_`。

Scheduler 的职责是反复驱动“解出一帧”操作；真正执行 FFmpeg send/receive 的是 `PlayerCore::decodeVideoFrame()`。

## 5. PlayerCore 如何解出一帧

`PlayerCore::decodeVideoFrame(VideoFrame& out)` 的核心循环采用 receive-first 模式：

```text
先尝试 receive frame
    ↓
成功：返回一帧
    ↓
EAGAIN：解码器需要更多输入
    ↓
从 packet queue 取一个 AVPacket
    ↓
send packet
    ↓
再次尝试 receive frame
```

简化代码如下：

```cpp
bool PlayerCore::decodeVideoFrame(VideoFrame& out) {
    while (true) {
        int result = avcodec_receive_frame(video_codec_ctx_, out.frame);

        if (result >= 0) {
            out.valid = true;
            return true;
        }

        if (result != AVERROR(EAGAIN)) {
            return false;
        }

        DemuxPacket packet;
        if (!video_packet_queue_->pop(packet, 20)) {
            return false;
        }

        result = avcodec_send_packet(
            video_codec_ctx_,
            packet.packet.get()
        );

        if (result < 0 && result != AVERROR(EAGAIN)) {
            return false;
        }
    }
}
```

实际实现还处理 EOF drain、时间线 serial 和错误恢复，但上述代码就是纯解码主干。

### 5.1 为什么先 receive，再 send

`AVPacket` 和 `AVFrame` 不是一一对应关系：

```text
一个 AVPacket 可能输出 0 帧
一个 AVPacket 可能输出 1 帧
一个 AVPacket 可能输出多帧
多个 AVPacket 可能共同产生 1 帧
```

H.264、HEVC 等编码还可能存在 B 帧重排。解码器收到 packet 后可能暂时不输出，而是等待后续 packet；也可能已经缓存了可以直接输出的 frame。

因此当前代码优先把解码器内部已经准备好的帧取完。只有 `avcodec_receive_frame()` 返回 `EAGAIN`，才继续送入新的 packet。

FFmpeg 返回值的处理含义如下：

| 返回值 | 含义 | 当前解码流程的操作 |
| --- | --- | --- |
| `>= 0` | 成功取得一个 `AVFrame` | 整理并返回 `VideoFrame` |
| `AVERROR(EAGAIN)` | 当前没有可输出帧，需要更多输入 | 从 packet queue 取包并 send |
| `AVERROR_EOF` | 解码器已经完全排空 | 结束本次解码 |
| 其他负值 | 解码错误 | 进入错误处理 |

一次 `video_decoder_(frame)` 调用可能发生：

```text
receive → EAGAIN
pop packet 1 → send
receive → EAGAIN
pop packet 2 → send
receive → 成功
返回 VideoFrame
```

也可能直接发生：

```text
receive → 成功
返回 VideoFrame
```

第二种情况表示解码器内部已经缓存了可输出帧。

## 6. 从 AVFrame 到 VideoFrame

`avcodec_receive_frame()` 成功后，`out.frame` 中得到 FFmpeg `AVFrame`。

它可能包含：

```text
软件解码像素帧，例如 YUV420P、NV12、P010
硬件解码帧，例如 D3D11VA surface 或 VAAPI surface
```

软件 YUV420P 帧通常通过以下字段访问：

```cpp
frame->data[0];     // Y 平面
frame->data[1];     // U 平面
frame->data[2];     // V 平面
frame->linesize[0];
frame->linesize[1];
frame->linesize[2];
frame->width;
frame->height;
frame->format;
```

项目随后调用：

```cpp
prepareVideoOutputFrame(out.frame, out);
```

该函数把解码器输出整理成后续可接受的帧：

```text
原生格式可以使用
    → 保留或引用当前 AVFrame

硬件帧不能直接使用
    → av_hwframe_transfer_data()
    → 下载为 CPU 软件帧

软件像素格式需要统一
    → swscale
    → 转换为 YUV420P
```

然后 `decodeVideoFrame()` 设置：

```cpp
out.pts = framePtsSeconds(out.frame, video_time_base_);
out.duration = /* 帧持续时间，单位秒 */;
out.serial = frame_serial;
out.valid = true;
```

最终得到项目自己的帧类型：

```cpp
struct VideoFrame {
    AVFrame* frame;
    double pts;
    double duration;
    TimelineSerial serial;
    bool valid;
};
```

其中真正的解码像素或硬件表面仍由 `AVFrame` 持有；`VideoFrame` 额外补充了项目需要的时间和有效性信息。

## 7. 解码结果进入帧队列

`PlayerCore::decodeVideoFrame()` 返回成功后，控制回到 `Scheduler::videoDecoderLoop()`：

```cpp
if (video_queue_->push(
        std::move(frame),
        std::chrono::milliseconds(20))) {
    video_decoded_frames_.fetch_add(1);
}
```

至此数据已经从压缩 packet 变为解码帧：

```text
video_packet_queue_
    保存：压缩 AVPacket

video_queue_
    保存：解码完成的 VideoFrame
```

本文的纯视频解码流程到这里结束。

## 8. 完整调用时序图

```mermaid
sequenceDiagram
    participant App as Application / PlayerCore
    participant Demuxer as Demuxer
    participant DemuxWorker as Demux worker
    participant PacketQ as video_packet_queue_
    participant Scheduler as Scheduler video decoder thread
    participant Decode as PlayerCore::decodeVideoFrame()
    participant FFmpeg as AVCodecContext
    participant FrameQ as video_queue_

    App->>Demuxer: open(filename)
    Demuxer->>Demuxer: avformat_open_input()
    Demuxer->>Demuxer: avformat_find_stream_info()
    Demuxer-->>App: AVFormatContext / video AVStream

    App->>FFmpeg: avcodec_find_decoder()
    App->>FFmpeg: avcodec_alloc_context3()
    App->>FFmpeg: avcodec_parameters_to_context()
    App->>FFmpeg: avcodec_open2()
    App->>Scheduler: setVideoDecoder(lambda)
    Note over App,Scheduler: lambda 转调 PlayerCore::decodeVideoFrame()

    loop 持续从容器读取 packet
        DemuxWorker->>Demuxer: readPacket()
        Demuxer->>Demuxer: av_read_frame()
        Demuxer-->>DemuxWorker: AVPacket
        alt packet 属于视频流
            DemuxWorker->>PacketQ: push(DemuxPacket)
        end
    end

    loop Scheduler::videoDecoderLoop()
        Scheduler->>Scheduler: 创建空 VideoFrame
        Scheduler->>Decode: video_decoder_(frame)
        Note over Scheduler,Decode: 实际进入 decodeVideoFrame(frame)

        Decode->>FFmpeg: avcodec_receive_frame()

        alt 成功取得 AVFrame
            FFmpeg-->>Decode: decoded AVFrame
            Decode->>Decode: prepareVideoOutputFrame()
            Decode->>Decode: 设置 pts、duration、serial、valid
            Decode-->>Scheduler: true + VideoFrame
            Scheduler->>FrameQ: push(VideoFrame)
        else 返回 EAGAIN
            FFmpeg-->>Decode: 需要更多输入
            Decode->>PacketQ: pop(DemuxPacket)
            PacketQ-->>Decode: 压缩 AVPacket
            Decode->>FFmpeg: avcodec_send_packet(AVPacket)
            Note over Decode,FFmpeg: 回到循环，再次 receive
        else 返回 EOF
            FFmpeg-->>Decode: 解码器已经排空
            Decode-->>Scheduler: false
        end
    end
```

## 9. 单次 Scheduler 调用流程图

```mermaid
flowchart TD
    A[Scheduler 创建空 VideoFrame] --> B[调用 video_decoder_]
    B --> C[lambda 转调 PlayerCore::decodeVideoFrame]
    C --> D[avcodec_receive_frame]

    D -->|成功| E[得到解码 AVFrame]
    E --> F[prepareVideoOutputFrame]
    F --> G[设置 pts duration serial valid]
    G --> H[返回 true 和 VideoFrame]
    H --> I[Scheduler push 到 video_queue_]

    D -->|EAGAIN| J[从 video_packet_queue_ pop]
    J --> K[得到压缩 AVPacket]
    K --> L[avcodec_send_packet]
    L --> D

    D -->|EOF| M[返回 false]
    D -->|其他错误| N[错误处理并返回 false]
```

## 10. 各组件职责

| 组件 | 输入 | 输出 | 纯解码职责 |
| --- | --- | --- | --- |
| `PlayerCore::open()` | 文件路径 | 已初始化媒体会话 | 创建 Demuxer 并启动解码器初始化 |
| `Demuxer::open()` | 文件路径 | `AVFormatContext`、流信息 | 打开容器并探测视频流 |
| `PlayerCore::initDecoders()` | `AVCodecParameters` | `AVCodecContext` | 查找、配置并打开视频解码器 |
| `Demuxer::readPacket()` | `AVFormatContext` | `AVPacket` | 从容器读取一个压缩包 |
| Demux worker | 各流 `AVPacket` | 视频 `DemuxPacket` | 按 `stream_index` 筛选视频包并入队 |
| `Scheduler::videoDecoderLoop()` | 解码回调 | `VideoFrame` | 循环请求解出一帧并放入帧队列 |
| `PlayerCore::decodeVideoFrame()` | 压缩 `AVPacket` | `VideoFrame` | 驱动 FFmpeg send/receive |
| `AVCodecContext` | 压缩码流 | `AVFrame` | 真正执行 H.264、HEVC、AV1 等解码 |
| `prepareVideoOutputFrame()` | 解码 `AVFrame` | 整理后的 `AVFrame` | 保留原生帧、下载硬件帧或转换格式 |
| `video_queue_` | `VideoFrame` | 等待后续消费的帧 | 保存解码完成的视频帧 |

## 11. 最简记忆版

```text
PlayerCore::open(文件路径)
    ↓
Demuxer::open()
    ↓
找到视频 AVStream 和 AVCodecParameters
    ↓
PlayerCore::initDecoders()
    ↓
创建并打开 AVCodecContext
    ↓
Demuxer::readPacket()
    ↓
AVPacket（压缩视频数据）
    ↓
video_packet_queue_
    ↓
Scheduler::videoDecoderLoop()
    ↓ video_decoder_(frame)
PlayerCore::decodeVideoFrame()
    ↓
avcodec_receive_frame()
    ↓ EAGAIN 时
pop AVPacket → avcodec_send_packet()
    ↓ 再次 receive
AVFrame（解码后的帧）
    ↓
VideoFrame
    ↓
video_queue_
```

一句话概括：

> Demux worker 负责持续生产压缩视频 `AVPacket`；Scheduler 视频线程负责反复发起“解出一帧”的请求；`PlayerCore::decodeVideoFrame()` 负责驱动 FFmpeg；`AVCodecContext` 真正把压缩码流转换为 `AVFrame`。