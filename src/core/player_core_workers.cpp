// PlayerCore：解复用线程、音频消费线程与解码入口。
#include "player_core_internal.h"

namespace vp::core {

/// 确保音频重采样器输出格式与当前 SDL 设备配置一致。
void PlayerCore::configureFrameQueues(const MediaInfo& info) {
    const size_t video_capacity =
        info.video_stream_idx >= 0 ? selectVideoFrameQueueCapacity(info, video_decoder_.backend()) : 0;
    const size_t audio_capacity = (info.audio_stream_idx >= 0 && audio_decoder_.isOpen())
                                      ? selectAudioFrameQueueCapacity(info)
                                      : 0;

    if (video_capacity > 0) {
        video_queue_.setCapacity(video_capacity);
    }
    if (audio_capacity > 0) {
        audio_queue_.setCapacity(audio_capacity);
    }

    LOG_INFO("Frame queues configured:"
             << " video=" << (video_capacity > 0 ? std::to_string(video_capacity) : std::string("disabled"))
             << " audio=" << (audio_capacity > 0 ? std::to_string(audio_capacity) : std::string("disabled"))
             << " fps=" << info.fps
             << " size=" << info.width << "x" << info.height
             << " backend=" << decoder::DecoderFactory::backendName(video_decoder_.backend()));
}

/// 启动解复用线程；负责读包、分发到音视频包队列并传播 EOF。
void PlayerCore::startDemuxThread() {
    reapCompletedWorkers();
    if (demux_worker_.isRunning()) {
        return;
    }
    const TimelineSerial demux_serial = currentTimelineSerial();
    if (demux_serial == kInvalidTimelineSerial) {
        LOG_WARNING("Demux thread start ignored: no active timeline serial");
        return;
    }
    setEofReached(false, "demux thread started");
    if (video_packet_queue_) {
        video_packet_queue_->start();
    }
    if (audio_packet_queue_) {
        audio_packet_queue_->start();
    }
    demux_worker_.start([this, demux_serial] {
        auto ensureQueuedPacketOwnsData = [&](PacketPtr& packet, const char* stream_tag) -> bool {
            if (!packet || packet->buf) {
                return true;
            }

            const int ret = av_packet_make_refcounted(packet.get());
            if (ret < 0) {
                LOG_WARNING("Failed to make queued " << stream_tag
                            << " packet refcounted before async handoff: "
                            << avErrorToString(ret) << " (" << ret << ")"
                            << " size=" << packet->size
                            << " pts=" << packet->pts
                            << " dts=" << packet->dts);
                return false;
            }
            return true;
        };

        // Demux only reads and dispatches packets; EOF is propagated downstream explicitly.
        while (!demux_worker_.stopRequested() && demuxer_ && !demuxer_->isEof()) {
            if (!video_packet_queue_ && !audio_packet_queue_) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }

            PacketPtr packet(av_packet_alloc());
            if (!packet) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }

            if (!demuxer_->readPacket(packet.get())) {
                if (video_packet_queue_) {
                    video_packet_queue_->setEof(true);
                }
                if (audio_packet_queue_) {
                    audio_packet_queue_->setEof(true);
                }
                setEofReached(true, "demux reached EOF");
                break;
            }

            const MediaInfo& info = demuxer_->getMediaInfo();
            bool queued = false;
            bool targeted_stream = false;
            if (packet->stream_index == info.video_stream_idx && video_packet_queue_) {
                targeted_stream = true;
                if (ensureQueuedPacketOwnsData(packet, "video")) {
                    // On successful push the queue owns the packet lifetime.
                    while (!demux_worker_.stopRequested() && !queued) {
                        queued = video_packet_queue_->push(DemuxPacket{std::move(packet), demux_serial}, 20);
                        if (queued) {
                            break;
                        }
                        counters_.demux_push_retries.fetch_add(1);
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    }
                }
                if (queued) {
                    counters_.demux_video_packets.fetch_add(1);
                }
            } else if (packet->stream_index == info.audio_stream_idx && audio_packet_queue_) {
                targeted_stream = true;
                if (ensureQueuedPacketOwnsData(packet, "audio")) {
                    while (!demux_worker_.stopRequested() && !queued) {
                        queued = audio_packet_queue_->push(DemuxPacket{std::move(packet), demux_serial}, 20);
                        if (queued) {
                            break;
                        }
                        counters_.demux_push_retries.fetch_add(1);
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    }
                }
                if (queued) {
                    counters_.demux_audio_packets.fetch_add(1);
                }
            }

            if (!queued) {
                counters_.demux_dropped_packets.fetch_add(1);
                if (targeted_stream) {
                    counters_.demux_queue_drop_packets.fetch_add(1);
                } else {
                    counters_.demux_ignored_packets.fetch_add(1);
                }
            }
            maybeLogDiagnostics("demux");
        }
    });
}

/// 停止解复用线程，并重置包队列的停止状态以便后续复用。
void PlayerCore::stopDemuxThread() {
    demux_worker_.requestStop();
    if (video_packet_queue_) {
        video_packet_queue_->stop();
    }
    if (audio_packet_queue_) {
        audio_packet_queue_->stop();
    }
    demux_worker_.join();
    if (video_packet_queue_) {
        video_packet_queue_->start();
    }
    if (audio_packet_queue_) {
        audio_packet_queue_->start();
    }
}

/// 启动音频消费线程；把解码 PCM 提交给 `AudioPlayer` 并推进音频主时钟。
void PlayerCore::startAudioConsumer() {
    reapCompletedWorkers();
    if (!audio_player_ || !audio_player_->isInitialized() || audio_consumer_worker_.isRunning()) {
        return;
    }
    audio_consumer_worker_.start([this] {
        // Lives on this thread only; reset whenever the timeline serial changes (seek/flush).
        AudioTempo tempo;
        TimelineSerial tempo_serial = kInvalidTimelineSerial;
        std::vector<uint8_t> stretched;
        while (!audio_consumer_worker_.stopRequested()) {
            AudioFrame frame;
            const double played_pts = audio_player_->getPlaybackPts();
            if (played_pts > 0.0 &&
                state_.load() == PlaybackState::Playing &&
                isAcceptedTimelineSerial(audio_output_serial_.load())) {
                // Use device playback progress as the audio master clock.
                const double audio_delay = audio_delay_seconds_.load();
                const double content_pts = std::max(0.0, played_pts - audio_delay);
                clock_.setAudioClock(content_pts);
                position_.store(content_pts);
                emitPositionChanged(content_pts);
            }

            if (audio_player_->getBufferedSeconds() > kMaxAudioBufferedSeconds) {
                // Apply backpressure when the audio device buffer gets too deep.
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                maybeLogDiagnostics("audio-backpressure");
                continue;
            }

            if (!audio_queue_.pop(frame, std::chrono::milliseconds(5))) {
                maybeLogDiagnostics("audio-idle");
                continue;
            }
            if (!frame.valid || frame.samples.empty()) {
                maybeLogDiagnostics("audio-invalid");
                continue;
            }
            if (!isAcceptedTimelineSerial(frame.serial)) {
                counters_.stale_audio_submit_frames_dropped.fetch_add(1);
                maybeLogDiagnostics("audio-stale");
                continue;
            }

            if (audio_player_->outputBytesPerSample() == 2) {
                const size_t sample_count = frame.samples.size() / 2;
                filter_pipeline_.processAudio(frame.samples.data(), sample_count, frame.channels);
            }
            const double audio_delay = audio_delay_seconds_.load();
            const double speed = speed_.load();
            if (frame.serial != tempo_serial) {
                tempo.reset();
                tempo_serial = frame.serial;
            }
            double media_pts = frame.pts;
            double media_rate = 1.0;
            if (std::abs(speed - 1.0) > 1e-6) {
                double stretched_pts = frame.pts;
                if (tempo.process(frame, toAvSampleFormat(audio_player_->outputFormat()), speed, stretched, stretched_pts)) {
                    if (stretched.empty()) {
                        continue;
                    }
                    frame.samples.swap(stretched);
                    media_pts = stretched_pts;
                    media_rate = speed;
                }
            } else if (tempo.active()) {
                tempo.reset();
                LOG_INFO("[音频变速][恢复原速] 已释放滤镜；倍速=1.0");
            }
            const double delayed_pts = std::max(0.0, media_pts + audio_delay);
            audio_output_serial_.store(frame.serial);
            audio_player_->play(frame.samples, delayed_pts, media_rate);
            counters_.audio_submitted_frames.fetch_add(1);
            maybeLogDiagnostics("audio-play");
        }
    });
}

/// 停止音频消费线程并等待退出。
void PlayerCore::stopAudioConsumer() {
    audio_consumer_worker_.stop();
}

/// 清空调度帧队列和压缩包队列，丢弃当前时间线上的残留数据。
void PlayerCore::flushPipelines() {
    scheduler_.flush();
    if (video_packet_queue_) {
        video_packet_queue_->clear();
    }
    if (audio_packet_queue_) {
        audio_packet_queue_->clear();
    }
}

void PlayerCore::reapCompletedWorkers() {
    demux_worker_.joinIfFinished();
    audio_consumer_worker_.joinIfFinished();
}

/// 从视频包队列和解码器内部缓存提取一帧，并规整为渲染输出格式。
bool PlayerCore::decodeVideoFrame(VideoFrame& out) {
    if (!video_decoder_.isOpen() || !video_packet_queue_) {
        return false;
    }
    VideoDecodeEnvironment env;
    env.packet_queue = video_packet_queue_.get();
    env.counters = &counters_;
    env.renderer = video_renderer_.get();
    env.filter_pipeline = &filter_pipeline_;
    env.is_accepted_serial = [this](TimelineSerial serial) { return isAcceptedTimelineSerial(serial); };
    env.current_serial = [this] { return currentTimelineSerial(); };
    env.accepted_serial = [this] { return acceptedTimelineSerial(); };
    env.log_diagnostics = [this](const char* source_tag) { maybeLogDiagnostics(source_tag); };
    while (true) {
        PendingRuntimeFailure failure;
        bool decoded = false;
        {
            std::lock_guard<std::mutex> codec_lock(video_codec_mutex_);
            decoded = video_decoder_.decode(out, env, failure);
        }
        if (failure.pending) {
            LOG_WARNING("[视频解码][失败处理] 已释放解码锁，开始处理运行时失败；原因=" << failure.reason);
            return handleRuntimeFailure(failure.code, failure.message, failure.reason, failure.policy);
        }
        out.is_seek_preview = false;
        if (!decoded) {
            return false;
        }
        if (!shouldDropBeforeSeekTarget(video_seek_drop_, out.serial, out.pts, out.duration, "视频")) {
            out.is_seek_preview = out.pts + kSeekPreviewMinGapSeconds <= video_seek_drop_.target.load() &&
                                  video_seek_drop_.serial.load() == out.serial;
            return true;
        }
    }
}
/// 从音频包队列解码一帧 PCM，并重采样到 SDL 输出格式。
bool PlayerCore::decodeAudioFrame(AudioFrame& out) {
    if (!audio_decoder_.isOpen() || !audio_packet_queue_ || !audio_player_ || !audio_player_->isInitialized()) {
        return false;
    }
    AudioDecodeEnvironment env;
    env.packet_queue = audio_packet_queue_.get();
    env.counters = &counters_;
    env.output_sample_format = toAvSampleFormat(audio_player_->outputFormat());
    env.output_sample_rate = audio_player_->outputSampleRate();
    env.output_channels = audio_player_->outputChannels();
    env.is_accepted_serial = [this](TimelineSerial serial) { return isAcceptedTimelineSerial(serial); };
    env.log_diagnostics = [this](const char* source_tag) { maybeLogDiagnostics(source_tag); };
    while (true) {
        PendingRuntimeFailure failure;
        bool decoded = false;
        {
            std::lock_guard<std::mutex> codec_lock(audio_codec_mutex_);
            decoded = audio_decoder_.decode(out, env, failure);
        }
        if (failure.pending) {
            LOG_WARNING("[音频解码][失败处理] 已释放解码锁，开始处理运行时失败；原因=" << failure.reason);
            return handleRuntimeFailure(failure.code, failure.message, failure.reason, failure.policy);
        }
        if (!decoded || !shouldDropBeforeSeekTarget(audio_seek_drop_, out.serial, out.pts, out.duration, "音频")) {
            return decoded;
        }
    }
}

/// 精确 seek：标记新时间线上早于目标时间的音视频帧需要丢弃。
void PlayerCore::armSeekDrop(double target_seconds, TimelineSerial serial) {
    for (SeekDropState* state : {&video_seek_drop_, &audio_seek_drop_}) {
        state->target.store(target_seconds);
        state->dropped.store(0);
        state->preview_pending.store(state == &video_seek_drop_);
        state->serial.store(serial);
    }
}

/// 帧结束时间不晚于 seek 目标时丢弃；首个保留帧解除标记并记录丢弃数量。
/// 视频的首个关键帧离目标较远时先放行作为预览，之后的中间帧照常丢弃。
bool PlayerCore::shouldDropBeforeSeekTarget(SeekDropState& state, TimelineSerial serial, double pts,
                                            double duration, const char* stream_tag) {
    TimelineSerial armed = state.serial.load();
    if (armed == kInvalidTimelineSerial || serial != armed) {
        return false;
    }
    constexpr double kKeepToleranceSeconds = 0.001;
    const double target = state.target.load();
    if (pts + std::max(0.0, duration) + kKeepToleranceSeconds <= target) {
        if (state.preview_pending.exchange(false) && target - pts >= kSeekPreviewMinGapSeconds) {
            LOG_INFO("[播放核心][精确seek] 先显示关键帧预览；流=" << stream_tag << "；目标=" << target
                     << "s；预览帧pts=" << pts << "s；待追赶=" << (target - pts) << "s；时间线=" << serial);
            return false;
        }
        state.dropped.fetch_add(1);
        return true;
    }
    if (state.serial.compare_exchange_strong(armed, kInvalidTimelineSerial)) {
        LOG_INFO("[播放核心][精确seek] 已到达目标；流=" << stream_tag << "；目标=" << target
                 << "s；首帧pts=" << pts << "s；丢弃帧数=" << state.dropped.load()
                 << "；时间线=" << serial << "；结果=成功");
    }
    return false;
}

}  // namespace vp::core
