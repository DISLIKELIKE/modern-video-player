#include "player_core_internal.h"

namespace vp::core {

/// 构造播放核心，并绑定调度器、队列、滤镜和默认回调。
PlayerCore::PlayerCore() {
    filters::builtin::registerBuiltinFilters();
    scheduler_.setVideoQueue(&video_queue_);
    scheduler_.setAudioQueue(&audio_queue_);
    scheduler_.setClock(&clock_);
    scheduler_.setVideoDecoder([this](VideoFrame& frame) { return decodeVideoFrame(frame); });
    scheduler_.setAudioDecoder([this](AudioFrame& frame) { return decodeAudioFrame(frame); });
    scheduler_.setRenderCallback([this](VideoFrame&& frame) { return renderFrame(std::move(frame)); });
    scheduler_.setIdleCallback([this] { onRenderIdle(); });
    scheduler_.setFatalCallback([this](const char* worker_name) {
        LOG_ERROR("[调度器][致命] 工作线程重启预算耗尽；线程=" << worker_name << "；动作=请求失败会话");
        handleRuntimeFailure(ErrorCode::DecoderInitFailed,
                             "scheduler worker restart budget exhausted",
                             "scheduler restart budget exhausted",
                             FailureRecoveryPolicy::FailSession);
    });
    scheduler_.setControlSnapshotProvider([this] { return makeSchedulerControlSnapshot(); });
    last_position_emit_ms_.store(nowSteadyMs());
    resetDiagnostics();
}

PlayerCore::~PlayerCore() {
    close();
}

/// 打开媒体，并串起渲染器、音频设备、解码器和内部队列资源。
bool PlayerCore::open(const std::string& filename) {
    close();
    resetOpenRequestState();

    const auto fail_open = [&](ErrorCode code, const char* message, const char* reason) {
        transitionRunState(RunState::Stopped, reason);
        transitionPipelinePhase(PipelinePhase::Idle, reason);
        setEofReached(false, reason);
        clearPendingSeekSerial(reason);
        setDeferredStopPending(false, reason);
        setEndedReason(EndedReason::None, reason);
        applySessionReleaseSideEffects(reason);
        transitionSessionState(SessionState::Failed, reason);
        publishPlaybackStateFromInternalState(reason);
        emitError(code, message);
        return false;
    };

    demuxer_ = std::make_unique<Demuxer>();
    if (!demuxer_->open(filename)) {
        return fail_open(ErrorCode::FileNotFound, "failed to open media file", "open demuxer failed");
    }

    current_media_source_path_ = filename;
    selectInitialSubtitleTrack();
    const MediaInfo& info = demuxer_->getMediaInfo();
    const bool has_video_stream = info.video_stream_idx >= 0;
    const bool has_audio_stream = info.audio_stream_idx >= 0;
    platform::PlatformCapabilities platform_capabilities{};
    const PlaybackOpenPlan open_plan = buildOpenPlan(info, platform_capabilities);
    recordStartupPlan(platform_capabilities, open_plan);
    rebuildChapterPoints();
    if (has_video_stream) {
        const OpenStepFailure renderer_failure = initVideoRenderer(info, open_plan, platform_capabilities);
        if (renderer_failure.failed) {
            return fail_open(renderer_failure.code, renderer_failure.message, renderer_failure.reason);
        }
    } else {
        startup_selected_renderer_ = "None";
        startup_renderer_fallback_reason_ = "no-video-stream";
    }
    const OpenStepFailure audio_failure = initAudioOutput(info, has_video_stream, has_audio_stream);
    if (audio_failure.failed) {
        return fail_open(audio_failure.code, audio_failure.message, audio_failure.reason);
    }

    // Decoder init is required for playback; fail fast if it cannot be set up.
    if (!initDecoders(open_plan)) {
        return fail_open(ErrorCode::DecoderInitFailed, "failed to initialize decoders", "open decoder init failed");
    }

    finishOpen(info, has_video_stream, has_audio_stream);
    return true;
}

/// 清空上一会话遗留的打开请求与输入源，并把状态机切到 Opening。
void PlayerCore::resetOpenRequestState() {
    {
        std::lock_guard<std::mutex> lock(open_file_request_mutex_);
        open_file_requested_ = false;
        open_file_path_.clear();
    }
    playback_input_source_ = nullptr;
    render_overlay_sink_ = nullptr;
    event_thread_id_ = std::this_thread::get_id();
    event_thread_violation_logged_.store(false);

    transitionSessionState(SessionState::Opening, "open requested");
    transitionRunState(RunState::Stopped, "open requested");
    transitionPipelinePhase(PipelinePhase::Idle, "open requested");
    setEofReached(false, "open requested");
    clearPendingSeekSerial("open requested");
    setDeferredStopPending(false, "open requested");
    clearDeferredFailSession("open requested");
    setEndedReason(EndedReason::None, "open requested");
    publishPlaybackStateFromInternalState("open requested");
}

/// 探测平台能力并结合用户偏好生成打开计划。
PlaybackOpenPlan PlayerCore::buildOpenPlan(const MediaInfo& info, platform::PlatformCapabilities& platform_capabilities) {
    platform_capabilities = platform::PlatformCapabilitiesProbe::detect();
    PlaybackPreferences preferences{};
    preferences.prefer_hardware_decode = preferHardwareDecode();
    preferences.preferred_renderer = preferredRenderer();
    preferences.renderer_override = rendererOverride();
    if (preferences.renderer_override.has_value()) {
        LOG_INFO("[播放核心][渲染偏好] 使用显式渲染器覆盖；renderer="
                 << render::RendererFactory::rendererName(*preferences.renderer_override));
    }
    PlaybackOpenRequest open_request{};
    open_request.media_info = info;
    open_request.video_codec_name = demuxer_->videoCodecName();
    open_request.preferences = preferences;
    open_request.platform_capabilities = platform_capabilities;
    return PlaybackStrategy::buildOpenPlan(open_request);
}

/// 打开成功后的收尾：建队列、复位会话状态、重新应用音量/倍速、选择主时钟并切到 Ready。
void PlayerCore::finishOpen(const MediaInfo& info, bool has_video_stream, bool has_audio_stream) {
    configureFrameQueues(info);

    // Create packet queues only for streams we can actually decode/output.
    if (has_video_stream) {
        video_packet_queue_ = std::make_unique<PacketQueue>(kPacketQueueSize);
    } else {
        video_packet_queue_.reset();
    }
    if (audio_decoder_.isOpen() && audio_player_ && audio_player_->isInitialized()) {
        audio_packet_queue_ = std::make_unique<PacketQueue>(kPacketQueueSize);
    } else {
        audio_packet_queue_.reset();
    }
    opened_.store(true);
    position_.store(0.0);
    quit_requested_.store(false);
    next_item_requested_.store(false);
    previous_item_requested_.store(false);
    clearABRepeat();
    screenshot_requested_.store(false);
    last_video_frame_duration_.store(0.0);
    {
        std::lock_guard<std::mutex> lock(screenshot_mutex_);
        last_screenshot_path_.clear();
        screenshot_path_pending_ = false;
    }
    clearLastRenderedFrame();
    clock_.reset();
    // New AudioPlayer starts at full volume and clock_.reset() sets speed 1.0; re-apply saved preferences.
    setVolume(volume_.load());
    setPlaybackSpeed(speed_.load());
    LOG_INFO("[播放核心][打开媒体] 已重新应用播放偏好；volume=" << volume_.load()
             << "；speed=" << speed_.load() << "；subtitle_enabled=" << (isSubtitleEnabled() ? "true" : "false"));
    const bool has_audio_clock = audio_decoder_.isOpen() && audio_player_ && audio_player_->isInitialized();
    const ClockSource clock_source =
        has_audio_clock ? ClockSource::Audio : (has_video_stream ? ClockSource::Video : ClockSource::System);
    clock_.setSource(clock_source);
    activateTimelineSerial(allocateNextTimelineSerial("open ready"), "open ready");
    LOG_INFO("Playback opened with clock source " << clockSourceName(clock_source)
             << " (video_stream=" << (has_video_stream ? "true" : "false")
             << ", audio_stream=" << (has_audio_stream ? "true" : "false")
             << ", audio_output=" << (has_audio_clock ? "true" : "false") << ")");
    transitionSessionState(SessionState::Ready, "open ready");
    transitionRunState(RunState::Stopped, "open ready");
    transitionPipelinePhase(PipelinePhase::Idle, "open ready");
    setEofReached(false, "open ready");
    clearPendingSeekSerial("open ready");
    setDeferredStopPending(false, "open ready");
    setEndedReason(EndedReason::None, "open ready");
    publishPlaybackStateFromInternalState("open ready");
    resetDiagnostics();
}

/// 注册媒体附件字体，并按偏好或策略选择初始内嵌字幕轨。
void PlayerCore::selectInitialSubtitleTrack() {
    const subtitle::SubtitleFontRegistrationSummary attachment_font_summary =
        subtitle::ensureMediaAttachmentFontsRegistered(current_media_source_path_, demuxer_->getFormatContext());
    LOG_INFO("Subtitle attachment font session: media=" << current_media_source_path_
             << ", attachment_streams=" << attachment_font_summary.discovered_attachment_stream_count
             << ", extracted=" << attachment_font_summary.extracted_file_count
             << ", registered=" << attachment_font_summary.registered_file_count
             << ", invalid=" << attachment_font_summary.invalid_attachment_stream_count
             << ", cache="
             << (attachment_font_summary.extraction_cache_path.empty()
                     ? std::string("none")
                     : attachment_font_summary.extraction_cache_path));
    const std::vector<subtitle::EmbeddedSubtitleTrackInfo> embedded_tracks =
        subtitle::listEmbeddedSubtitleTracks(current_media_source_path_);
    {
        std::lock_guard<std::mutex> lock(subtitle_mutex_);
        embedded_subtitle_tracks_ = embedded_tracks;
        embedded_subtitle_selected_stream_index_ = -1;
    }
    clearEmbeddedSubtitles();
    int target_embedded_stream = -1;
    subtitle::EmbeddedSubtitleSelectionPolicy embedded_policy{};
    {
        std::lock_guard<std::mutex> lock(subtitle_mutex_);
        embedded_policy = embedded_subtitle_selection_policy_;
    }
    if (preferred_embedded_subtitle_stream_index_ >= 0) {
        const auto preferred_it = std::find_if(embedded_tracks.begin(),
                                               embedded_tracks.end(),
                                               [this](const subtitle::EmbeddedSubtitleTrackInfo& track) {
                                                   return track.stream_index == preferred_embedded_subtitle_stream_index_ &&
                                                          track.supported_codec;
                                               });
        if (preferred_it != embedded_tracks.end()) {
            target_embedded_stream = preferred_embedded_subtitle_stream_index_;
        } else {
            LOG_WARNING("Preferred embedded subtitle stream is unavailable: stream_index="
                        << preferred_embedded_subtitle_stream_index_);
        }
    }
    if (target_embedded_stream < 0) {
        target_embedded_stream = subtitle::selectBestEmbeddedSubtitleStream(embedded_tracks, embedded_policy);
    }
    if (target_embedded_stream >= 0 && !selectEmbeddedSubtitleStream(target_embedded_stream)) {
        LOG_WARNING("Failed to load selected embedded subtitle stream: stream_index=" << target_embedded_stream);
    }
}

/// 记录启动阶段的平台能力与渲染/解码候选计划，供诊断快照读取。
void PlayerCore::recordStartupPlan(const platform::PlatformCapabilities& platform_capabilities,
                                   const PlaybackOpenPlan& open_plan) {
    startup_platform_ = platform::platformKindName(platform_capabilities.platform);
    startup_renderer_capabilities_ = rendererSupportToString(platform_capabilities.renderer_support);
    startup_decoder_capabilities_ = decoderSupportToString(platform_capabilities.decoder_support);
    startup_renderer_compiled_set_ = rendererAvailabilitySetToString(platform_capabilities.renderer_support, false);
    startup_renderer_runtime_set_ = rendererAvailabilitySetToString(platform_capabilities.renderer_support, true);
    startup_decoder_compiled_set_ = decoderAvailabilitySetToString(platform_capabilities.decoder_support, false);
    startup_decoder_runtime_set_ = decoderAvailabilitySetToString(platform_capabilities.decoder_support, true);
    startup_renderer_candidates_ = rendererOrderToString(open_plan.renderer_candidates);
    startup_decoder_candidates_ = backendOrderToString(open_plan.video_decoder_candidates);
    startup_renderer_plan_reason_ = open_plan.renderer_plan_reason;
    startup_decoder_plan_reason_ = open_plan.decoder_plan_reason;
    startup_selected_renderer_ = "None";
    startup_selected_decoder_ = "Unknown";
    startup_renderer_fallback_reason_ = "none";
    startup_decoder_fallback_reason_ = "none";
    LOG_INFO("Startup strategy capabilities: platform=" << startup_platform_
             << " renderer_support=[" << startup_renderer_capabilities_ << "]"
             << " decoder_support=[" << startup_decoder_capabilities_ << "]");
    LOG_INFO("Startup strategy availability sets: renderer_compiled=[" << startup_renderer_compiled_set_
             << "] renderer_runtime=[" << startup_renderer_runtime_set_
             << "] decoder_compiled=[" << startup_decoder_compiled_set_
             << "] decoder_runtime=[" << startup_decoder_runtime_set_ << "]");
    LOG_INFO("Startup strategy plan: renderer_candidates=[" << startup_renderer_candidates_
             << "] decoder_candidates=[" << startup_decoder_candidates_
             << "] renderer_reason=" << open_plan.renderer_plan_reason
             << " decoder_reason=" << open_plan.decoder_plan_reason);
}

/// 按候选顺序初始化视频渲染器，并绑定输入源与叠加层接口；失败时返回 open 需要上报的错误。
PlayerCore::OpenStepFailure PlayerCore::initVideoRenderer(const MediaInfo& info,
                                                          const PlaybackOpenPlan& open_plan,
                                                          const platform::PlatformCapabilities& platform_capabilities) {
    if (open_plan.renderer_candidates.empty()) {
        startup_renderer_fallback_reason_ = "no-renderer-candidates";
        return {true,
                ErrorCode::DisplayInitFailed,
                "failed to initialize video renderer",
                "open renderer candidates empty"};
    }
    render::VideoRendererConfig renderer_config{};
    renderer_config.width = info.width;
    renderer_config.height = info.height;
    renderer_config.title = "Video Player";
    bool renderer_initialized = false;
    bool renderer_fallback_triggered = false;
    for (render::VideoRendererType type : open_plan.renderer_candidates) {
        if (!render::RendererFactory::isSupported(type, platform_capabilities)) {
            LOG_WARNING("Renderer candidate unsupported at runtime: " << render::RendererFactory::rendererName(type));
            renderer_fallback_triggered = true;
            continue;
        }
        video_renderer_ = render::RendererFactory::create(type);
        if (!video_renderer_) {
            LOG_WARNING("Renderer candidate creation failed: " << render::RendererFactory::rendererName(type));
            renderer_fallback_triggered = true;
            continue;
        }
        if (!video_renderer_->init(renderer_config)) {
            LOG_WARNING("Renderer candidate init failed: " << render::RendererFactory::rendererName(type));
            video_renderer_.reset();
            renderer_fallback_triggered = true;
            continue;
        }
        startup_selected_renderer_ = render::RendererFactory::rendererName(type);
        renderer_initialized = true;
        break;
    }
    if (!renderer_initialized) {
        startup_renderer_fallback_reason_ = "all-renderer-candidates-failed";
        return {true,
                ErrorCode::DisplayInitFailed,
                "failed to initialize video renderer",
                "open renderer failed"};
    }
    if (renderer_fallback_triggered) {
        startup_renderer_fallback_reason_ = "fallback-after-renderer-failure";
    }
    playback_input_source_ = dynamic_cast<input::IPlaybackInputSource*>(video_renderer_.get());
    render_overlay_sink_ = dynamic_cast<render::IRenderOverlaySink*>(video_renderer_.get());
    if (!playback_input_source_) {
        LOG_WARNING("Selected renderer does not implement playback input source: " << startup_selected_renderer_);
    }
    if (!render_overlay_sink_) {
        LOG_WARNING("Selected renderer does not implement overlay sink: " << startup_selected_renderer_);
    }
    if (playback_input_source_) {
        playback_input_source_->setHotkeyManager(hotkey_manager_);
    }
    event_thread_id_ = std::this_thread::get_id();
    event_thread_violation_logged_.store(false);
    updateSubtitleTrackOverlayState();
    return {};
}

/// 初始化音频输出；有视频时音频失败可降级为纯视频，纯音频时失败则返回 open 需要上报的错误。
PlayerCore::OpenStepFailure PlayerCore::initAudioOutput(const MediaInfo& info,
                                                        bool has_video_stream,
                                                        bool has_audio_stream) {
    const bool disable_audio_output = platform::envFlagEnabled("MVP_DISABLE_AUDIO_OUTPUT");
    audio_device_open_attempted_ = false;
    audio_init_latency_ms_ = 0;
    audio_init_strategy_ = has_audio_stream ? "not-started" : "no-audio-stream";
    audio_init_detail_.clear();

    // Audio output is optional when video playback can continue independently.
    if (has_audio_stream && !disable_audio_output) {
        audio_player_ = std::make_unique<AudioPlayer>();
        const AudioInitReport audio_init = audio_player_->init(info.sample_rate, info.channels);
        audio_device_open_attempted_ = audio_init.device_open_attempted;
        audio_init_latency_ms_ = audio_init.elapsed_ms;
        audio_init_strategy_ = audio_init.strategy;
        audio_init_detail_ = audio_init.detail;
        if (!audio_init.initialized) {
            if (!has_video_stream) {
                audio_player_.reset();
                return {true, ErrorCode::AudioInitFailed, "failed to initialize audio", "open audio init failed"};
            }
            LOG_WARNING("Audio output init failed, continuing with video-only playback"
                        << " strategy=" << audio_init_strategy_
                        << " elapsed_ms=" << audio_init_latency_ms_
                        << " device_open_attempted=" << (audio_device_open_attempted_ ? "true" : "false")
                        << " detail=" << audio_init_detail_);
            audio_player_.reset();
        }
    } else if (has_audio_stream && disable_audio_output) {
        audio_init_strategy_ = "disabled-by-env";
        audio_init_detail_ = "MVP_DISABLE_AUDIO_OUTPUT=1";
        LOG_INFO("Audio output disabled by MVP_DISABLE_AUDIO_OUTPUT, continuing with video-only playback");
    }
    return {};
}

/// 停止全链路线程，并释放解码、渲染、字幕和截图缓存资源。
void PlayerCore::close() {
    {
        std::lock_guard<std::mutex> lock(open_file_request_mutex_);
        open_file_requested_ = false;
        open_file_path_.clear();
    }
    const CoreStateSnapshot snapshot = getCoreStateSnapshot();
    if (snapshot.session_state == SessionState::Closed &&
        !opened_.load() &&
        !demuxer_ &&
        !video_renderer_ &&
        !audio_player_ &&
        !video_packet_queue_ &&
        !audio_packet_queue_) {
        return;
    }

    const bool stop_would_early_return = snapshot.run_state == RunState::Stopped &&
                                         !demux_worker_.isRunning() &&
                                         !audio_consumer_worker_.isRunning() &&
                                         !demux_worker_.isJoinable() &&
                                         !audio_consumer_worker_.isJoinable();

    transitionSessionState(SessionState::Closing, "close requested");
    if (stop_would_early_return && snapshot.timeline_serial != kInvalidTimelineSerial) {
        activateTimelineSerial(allocateNextTimelineSerial("close requested"), "close requested");
        clearPendingSeekSerial("close requested");
    }
    setEndedReason(EndedReason::None, "close requested");
    publishPlaybackStateFromInternalState("close requested");
    stop();
    clearDeferredFailSession("close completed");
    applySessionReleaseSideEffects("close completed");
    setEofReached(false, "close completed");
    clearPendingSeekSerial("close completed");
    setDeferredStopPending(false, "close completed");
    setEndedReason(EndedReason::None, "close completed");
    transitionPipelinePhase(PipelinePhase::Idle, "close completed");
    transitionRunState(RunState::Stopped, "close completed");
    transitionSessionState(SessionState::Closed, "close completed");
    publishPlaybackStateFromInternalState("close completed");
}

/// 从停止态启动线程，或从暂停态恢复调度、时钟和音频设备。
void PlayerCore::play() {
    if (!opened_.load()) {
        return;
    }
    serviceDeferredStop();

    CoreStateSnapshot snapshot = getCoreStateSnapshot();
    if (snapshot.session_state != SessionState::Ready) {
        return;
    }
    if (snapshot.run_state == RunState::Ended) {
        seek(0.0);
        snapshot = getCoreStateSnapshot();
        if (snapshot.session_state != SessionState::Ready) {
            return;
        }
    }
    if (snapshot.run_state == RunState::Paused) {
        transitionRunState(RunState::Running, "play resume");
        applyResumePlaybackSideEffects("play resume");
        publishPlaybackStateFromInternalState("play resume");
        if (render_overlay_sink_ && demuxer_) {
            render_overlay_sink_->setOverlayState(position_.load(), demuxer_->getMediaInfo().duration,
                                                  volume_.load(), false);
        }
        return;
    }
    if (snapshot.run_state == RunState::Running || snapshot.run_state == RunState::Starting) {
        return;
    }

    // Transition from Stopped/Ended -> Playing: start the pipeline threads.
    transitionRunState(RunState::Starting, "play requested");
    transitionPipelinePhase(PipelinePhase::Normal, "play requested");
    setEofReached(false, "play requested");
    setEndedReason(EndedReason::None, "play requested");
    applyStartPlaybackSideEffects("play requested");
    transitionRunState(RunState::Running, "play started");
    publishPlaybackStateFromInternalState("play started");
}

/// 暂停调度器与主时钟，但保留当前解码器和缓冲队列状态。
void PlayerCore::pause() {
    const CoreStateSnapshot snapshot = getCoreStateSnapshot();
    if (snapshot.run_state != RunState::Running) {
        return;
    }
    transitionRunState(RunState::Pausing, "pause requested");
    applyPausePlaybackSideEffects("pause requested");
    transitionRunState(RunState::Paused, "pause completed");
    publishPlaybackStateFromInternalState("pause completed");
    // Renderers learn the paused flag per frame; no frame follows a pause, so push it now.
    if (render_overlay_sink_ && demuxer_) {
        render_overlay_sink_->setOverlayState(position_.load(), demuxer_->getMediaInfo().duration,
                                              volume_.load(), true);
    }
}

/// 停止生产/消费线程并清空管线，同时把媒体位置复位到开头。
void PlayerCore::stop() {
    if (getCoreStateSnapshot().deferred_stop_pending) {
        serviceDeferredStop();
        return;
    }

    const CoreStateSnapshot snapshot = getCoreStateSnapshot();
    if (snapshot.run_state == RunState::Stopped &&
        !demux_worker_.isRunning() &&
        !audio_consumer_worker_.isRunning() &&
        !demux_worker_.isJoinable() &&
        !audio_consumer_worker_.isJoinable()) {
        return;
    }

    transitionRunState(RunState::Stopping, "stop requested");
    transitionPipelinePhase(PipelinePhase::Flushing, "stop requested");
    applyStopRequestSideEffects("stop requested");
    applyStopCompletionSideEffects("stop completed", true, true);
    transitionRunState(RunState::Stopped, "stop completed");
    transitionPipelinePhase(PipelinePhase::Idle, "stop completed");
    publishPlaybackStateFromInternalState("stop completed");
}

/// 执行一次带 flush 的时间线切换，确保旧包、旧帧和旧音频缓冲全部失效。
void PlayerCore::seek(double timestamp) {
    if (!opened_.load() || !demuxer_) {
        return;
    }
    serviceDeferredStop();
    const double duration = demuxer_->getMediaInfo().duration;
    if (duration > 0.0) {
        timestamp = std::max(0.0, std::min(duration, timestamp));
    } else {
        timestamp = std::max(0.0, timestamp);
    }
    LOG_INFO("Seek request: target=" << timestamp << "s");
    CoreStateSnapshot snapshot = getCoreStateSnapshot();
    if (snapshot.run_state == RunState::Ended) {
        transitionRunState(RunState::Stopped, "seek requested from ended");
        snapshot = getCoreStateSnapshot();
    }
    const bool was_playing = snapshot.run_state == RunState::Running;
    const bool demux_was_running = demux_worker_.isRunning();
    // The demux thread exits on EOF while playback continues, so its liveness cannot decide the restart.
    const bool restart_demux =
        was_playing || snapshot.run_state == RunState::Paused || demux_was_running;
    LOG_INFO("[播放核心][seek] 解复用重启判定；目标=" << timestamp << "s；运行态="
             << (was_playing ? "播放中" : (snapshot.run_state == RunState::Paused ? "暂停" : "其他"))
             << "；EOF=" << (snapshot.eof_reached ? "是" : "否")
             << "；解复用线程存活=" << (demux_was_running ? "是" : "否")
             << "；结果=" << (restart_demux ? "重启" : "跳过")
             << (restart_demux ? "" : "；原因=未处于播放或暂停"));
    const TimelineSerial pending_seek_serial = allocateNextTimelineSerial("seek requested");
    setPendingSeekSerial(pending_seek_serial, "seek requested");
    transitionPipelinePhase(PipelinePhase::Seeking, "seek requested");
    setEofReached(false, "seek requested");
    const bool seek_ok =
        applySeekSideEffects(timestamp, was_playing, restart_demux, pending_seek_serial, "seek requested");
    publishPlaybackStateFromInternalState(seek_ok ? "seek completed" : "seek failed");
}

PlaybackState PlayerCore::getState() const {
    return state_.load();
}

PlaybackInfo PlayerCore::getInfo() const {
    PlaybackInfo info;
    if (demuxer_) {
        const MediaInfo& mi = demuxer_->getMediaInfo();
        info.duration = mi.duration;
        info.position = position_.load();
        info.video_width = mi.width;
        info.video_height = mi.height;
        if (audio_player_ && audio_player_->isInitialized()) {
            info.audio_sample_rate = audio_player_->outputSampleRate();
            info.audio_channels = audio_player_->outputChannels();
        } else {
            info.audio_sample_rate = mi.sample_rate;
            info.audio_channels = mi.channels;
        }
    }
    return info;
}

void PlayerCore::setVolume(float volume) {
    const float clamped = std::max(0.0f, std::min(1.0f, volume));
    volume_.store(clamped);
    if (audio_player_) {
        audio_player_->setVolume(clamped);
    }
}

float PlayerCore::getVolume() const {
    return volume_.load();
}

void PlayerCore::setPlaybackSpeed(double speed) {
    const double clamped = std::max(0.5, std::min(2.0, speed));
    speed_.store(clamped);
    clock_.setSpeed(clamped);
}

double PlayerCore::getPlaybackSpeed() const {
    return speed_.load();
}

void PlayerCore::setAudioDelay(double delay_seconds) {
    const double clamped = std::max(-kMaxMediaDelaySeconds, std::min(kMaxMediaDelaySeconds, delay_seconds));
    const double previous = audio_delay_seconds_.exchange(clamped);
    if (std::abs(previous - clamped) >= 1e-9) {
        LOG_INFO("Audio delay set to " << std::lround(clamped * 1000.0) << " ms");
    }
}

double PlayerCore::getAudioDelay() const {
    return audio_delay_seconds_.load();
}

void PlayerCore::setSubtitleDelay(double delay_seconds) {
    const double clamped = std::max(-kMaxMediaDelaySeconds, std::min(kMaxMediaDelaySeconds, delay_seconds));
    const double previous = subtitle_delay_seconds_.exchange(clamped);
    if (std::abs(previous - clamped) >= 1e-9) {
        updateSubtitleOverlay(position_.load());
        LOG_INFO("Subtitle delay set to " << std::lround(clamped * 1000.0) << " ms");
    }
}

double PlayerCore::getSubtitleDelay() const {
    return subtitle_delay_seconds_.load();
}

void PlayerCore::setPreferHardwareDecode(bool prefer_hardware_decode) {
    prefer_hardware_decode_.store(prefer_hardware_decode);
}

bool PlayerCore::preferHardwareDecode() const {
    return prefer_hardware_decode_.load();
}
void PlayerCore::setPreferredRenderer(render::VideoRendererType renderer_type) {
    preferred_renderer_.store(renderer_type);
}

render::VideoRendererType PlayerCore::preferredRenderer() const {
    return preferred_renderer_.load();
}
void PlayerCore::setRendererOverride(std::optional<render::VideoRendererType> value) {
    std::lock_guard<std::mutex> lock(preference_mutex_);
    renderer_override_ = value;
}
std::optional<render::VideoRendererType> PlayerCore::rendererOverride() const {
    std::lock_guard<std::mutex> lock(preference_mutex_);
    return renderer_override_;
}

decoder::DecoderBackend PlayerCore::videoDecoderBackend() const {
    return video_decoder_.backend();
}

std::string PlayerCore::videoRendererBackendName() const {
    if (!video_renderer_) {
        return "None";
    }
    const char* name = video_renderer_->rendererBackendName();
    if (!name || name[0] == '\0') {
        return "Unknown";
    }
    return name;
}
void PlayerCore::setHotkeyManager(const input::HotkeyManager& hotkey_manager) {
    hotkey_manager_ = hotkey_manager;
    if (playback_input_source_) {
        playback_input_source_->setHotkeyManager(hotkey_manager_);
    }
}

const input::HotkeyManager& PlayerCore::hotkeyManager() const {
    return hotkey_manager_;
}

void PlayerCore::onStateChanged(StateCallback callback) {
    std::lock_guard<std::mutex> lock(callback_mutex_);
    state_callbacks_.push_back(std::move(callback));
}

void PlayerCore::onPositionChanged(PositionCallback callback) {
    std::lock_guard<std::mutex> lock(callback_mutex_);
    position_callbacks_.push_back(std::move(callback));
}

void PlayerCore::onError(ErrorCallback callback) {
    std::lock_guard<std::mutex> lock(callback_mutex_);
    error_callbacks_.push_back(std::move(callback));
}

void PlayerCore::onFrameRendered(FrameCallback callback) {
    std::lock_guard<std::mutex> lock(callback_mutex_);
    frame_callbacks_.push_back(std::move(callback));
}

/// 初始化音视频解码器，并按配置选择硬解或软解后端。
bool PlayerCore::initDecoders(const PlaybackOpenPlan& plan) {
    if (!demuxer_) {
        return false;
    }
    const MediaInfo& info = demuxer_->getMediaInfo();

    if (info.video_stream_idx >= 0) {
        VideoDecoderOpenRequest video_request;
        video_request.codec_params = demuxer_->codecParameters(info.video_stream_idx);
        video_request.info = &info;
        video_request.backend_candidates = plan.video_decoder_candidates;
        video_request.renderer = video_renderer_.get();
        video_request.prefer_hardware_decode = preferHardwareDecode();
        VideoDecoderOpenResult video_result;
        const bool video_opened = video_decoder_.open(video_request, video_result);
        if (!video_result.candidates.empty()) {
            startup_decoder_candidates_ = video_result.candidates;
        }
        if (!video_opened) {
            return false;
        }
        startup_selected_decoder_ = video_result.selected;
        startup_decoder_fallback_reason_ = video_result.fallback_reason;
    }
    if (info.video_stream_idx < 0) {
        startup_selected_decoder_ = "None";
        startup_decoder_fallback_reason_ = "no-video-stream";
    }

    const bool enable_audio = audio_player_ && audio_player_->isInitialized();
    if (info.audio_stream_idx >= 0 && enable_audio) {
        if (!audio_decoder_.open(demuxer_->codecParameters(info.audio_stream_idx), info.audio_time_base)) {
            return false;
        }
    }

    return true;
}

/// 释放解码器、硬件设备上下文以及音视频格式转换资源。
void PlayerCore::releaseDecoders() {
    std::scoped_lock codec_lock(video_codec_mutex_, audio_codec_mutex_);
    video_decoder_.release();
    audio_decoder_.release();
}

void PlayerCore::applyStartPlaybackSideEffects(const char* reason) {
    startDemuxThread();
    startAudioConsumer();
    scheduler_.start();
    resetDiagnostics();
    LOG_INFO("PlayerCore applied start playback side effects"
             << " reason=" << (reason ? reason : "unspecified"));
}

void PlayerCore::applyResumePlaybackSideEffects(const char* reason) {
    scheduler_.resume();
    clock_.resume();
    if (audio_player_) {
        audio_player_->resume();
    }
    LOG_INFO("PlayerCore applied resume playback side effects"
             << " reason=" << (reason ? reason : "unspecified"));
}

void PlayerCore::applyPausePlaybackSideEffects(const char* reason) {
    scheduler_.pause();
    clock_.pause();
    if (audio_player_) {
        audio_player_->pause();
    }
    LOG_INFO("PlayerCore applied pause playback side effects"
             << " reason=" << (reason ? reason : "unspecified"));
}

void PlayerCore::applyStopRequestSideEffects(const char* reason) {
    activateTimelineSerial(allocateNextTimelineSerial(reason), reason);
    clearPendingSeekSerial(reason);
    setDeferredStopPending(true, reason);
    setEofReached(false, reason);
    setEndedReason(EndedReason::None, reason);
    demux_worker_.requestStop();
    audio_consumer_worker_.requestStop();
    scheduler_.requestStopAsync();
    if (video_packet_queue_) {
        video_packet_queue_->stop();
    }
    if (audio_packet_queue_) {
        audio_packet_queue_->stop();
    }
    if (audio_player_) {
        audio_player_->pause();
    }
    LOG_INFO("PlayerCore applied stop-request side effects"
             << " reason=" << (reason ? reason : "unspecified"));
}

void PlayerCore::applyStopCompletionSideEffects(const char* reason, bool rewind_demux, bool reset_position) {
    reapCompletedWorkers();
    stopDemuxThread();
    scheduler_.stop();
    stopAudioConsumer();
    flushPipelines();
    if (audio_player_) {
        audio_player_->stop();
    }
    if (rewind_demux && demuxer_ && demuxer_->isOpen()) {
        demuxer_->seek(0.0);
    }
    if (reset_position) {
        position_.store(0.0);
        clock_.reset();
    }
    setDeferredStopPending(false, reason);
    LOG_INFO("PlayerCore applied stop-completion side effects"
             << " reason=" << (reason ? reason : "unspecified")
             << " rewind_demux=" << (rewind_demux ? "true" : "false")
             << " reset_position=" << (reset_position ? "true" : "false"));
}

bool PlayerCore::applySeekSideEffects(double timestamp,
                                      bool was_playing,
                                      bool restart_demux,
                                      TimelineSerial pending_seek_serial,
                                      const char* reason) {
    if (was_playing) {
        scheduler_.pause();
    }
    if (demux_worker_.isRunning()) {
        stopDemuxThread();
    }
    transitionPipelinePhase(PipelinePhase::Flushing, "seek flushing");
    flushPipelines();
    // A decoder waiting on the codec lock must not see the old EOF and drain the freshly flushed codec.
    if (video_packet_queue_) {
        video_packet_queue_->setEof(false);
    }
    if (audio_packet_queue_) {
        audio_packet_queue_->setEof(false);
    }
    const bool seek_ok = demuxer_->seek(timestamp);
    {
        std::scoped_lock codec_lock(video_codec_mutex_, audio_codec_mutex_);
        video_decoder_.flushForSeek();
        audio_decoder_.flushForSeek();
    }
    if (!seek_ok) {
        handleRuntimeFailure(ErrorCode::SeekFailed, "seek failed", reason, FailureRecoveryPolicy::EmitOnly);
    }
    if (audio_player_) {
        audio_player_->stop();
    }
    flushPipelines();
    position_.store(timestamp);
    clock_.setTime(timestamp);
    clock_.setAudioClock(timestamp);
    clock_.setVideoClock(timestamp);
    updateSubtitleOverlay(timestamp);
    emitPositionChanged(timestamp);
    if (seek_ok) {
        armSeekDrop(timestamp, pending_seek_serial);
        activateTimelineSerial(pending_seek_serial, "seek completed");
    } else {
        clearPendingSeekSerial("seek failed");
    }
    if (restart_demux) {
        startDemuxThread();
    }
    if (was_playing) {
        if (audio_player_) {
            audio_player_->resume();
        }
        scheduler_.resume();
    }
    transitionPipelinePhase(restart_demux ? PipelinePhase::Normal : PipelinePhase::Idle,
                            seek_ok ? "seek completed" : "seek failed");
    LOG_INFO("PlayerCore applied seek side effects"
             << " reason=" << (reason ? reason : "unspecified")
             << " target=" << timestamp
             << " seek_ok=" << (seek_ok ? "true" : "false"));
    return seek_ok;
}

void PlayerCore::applySessionReleaseSideEffects(const char* reason) {
    if (audio_player_) {
        audio_player_->close();
    }
    // Release cached native frames and stop the renderer before tearing down
    // decoder-backed hardware surfaces and shared device state.
    clearLastRenderedFrame();
    if (video_renderer_) {
        video_renderer_->close();
    }
    if (!current_media_source_path_.empty()) {
        subtitle::releaseMediaAttachmentFonts(current_media_source_path_);
        current_media_source_path_.clear();
    }
    releaseDecoders();
    audio_player_.reset();
    video_renderer_.reset();
    playback_input_source_ = nullptr;
    render_overlay_sink_ = nullptr;
    if (demuxer_) {
        demuxer_->close();
    }
    demuxer_.reset();
    video_packet_queue_.reset();
    audio_packet_queue_.reset();
    clearEmbeddedSubtitles();
    clearExternalSubtitles();
    {
        std::lock_guard<std::mutex> lock(subtitle_mutex_);
        embedded_subtitle_tracks_.clear();
        embedded_subtitle_selected_stream_index_ = -1;
    }
    chapter_points_.clear();
    clearABRepeat();
    screenshot_requested_.store(false);
    last_video_frame_duration_.store(0.0);
    {
        std::lock_guard<std::mutex> lock(screenshot_mutex_);
        last_screenshot_path_.clear();
        screenshot_path_pending_ = false;
    }
    opened_.store(false);
    event_thread_id_ = std::thread::id{};
    event_thread_violation_logged_.store(false);
    startup_platform_ = "Unknown";
    startup_renderer_capabilities_ = "none";
    startup_decoder_capabilities_ = "none";
    startup_renderer_compiled_set_ = "none";
    startup_renderer_runtime_set_ = "none";
    startup_decoder_compiled_set_ = "none";
    startup_decoder_runtime_set_ = "none";
    startup_renderer_candidates_ = "none";
    startup_decoder_candidates_ = "none";
    startup_renderer_plan_reason_ = "none";
    startup_decoder_plan_reason_ = "none";
    startup_selected_renderer_ = "None";
    startup_selected_decoder_ = "Unknown";
    startup_renderer_fallback_reason_ = "none";
    startup_decoder_fallback_reason_ = "none";
    LOG_INFO("PlayerCore applied session-release side effects"
             << " reason=" << (reason ? reason : "unspecified"));
}

bool PlayerCore::handleRuntimeFailure(ErrorCode code,
                                      const char* message,
                                      const char* reason,
                                      FailureRecoveryPolicy policy) {
    switch (policy) {
    case FailureRecoveryPolicy::EmitOnly:
        emitError(code, message ? message : "runtime failure");
        return false;
    case FailureRecoveryPolicy::StopPlayback: {
        CoreStateSnapshot snapshot = getCoreStateSnapshot();
        if (snapshot.run_state != RunState::Stopped && snapshot.run_state != RunState::Stopping) {
            transitionRunState(RunState::Stopping, reason);
            transitionPipelinePhase(PipelinePhase::Flushing, reason);
        }
        if (snapshot.run_state != RunState::Stopped && !snapshot.deferred_stop_pending) {
            applyStopRequestSideEffects(reason);
            counters_.runtime_failure_stop_requests.fetch_add(1);
        }
        publishPlaybackStateFromInternalState(reason);
        emitError(code, message ? message : "runtime failure");
        return false;
    }
    case FailureRecoveryPolicy::FailSession: {
        counters_.runtime_failure_fail_sessions.fetch_add(1);
        armDeferredFailSession(code, message, reason);
        CoreStateSnapshot snapshot = getCoreStateSnapshot();
        if (snapshot.run_state != RunState::Stopped && snapshot.run_state != RunState::Stopping) {
            transitionRunState(RunState::Stopping, reason);
            transitionPipelinePhase(PipelinePhase::Flushing, reason);
        }
        if (snapshot.run_state != RunState::Stopped && !snapshot.deferred_stop_pending) {
            applyStopRequestSideEffects(reason);
            counters_.runtime_failure_stop_requests.fetch_add(1);
        }
        publishPlaybackStateFromInternalState(reason);
        return false;
    }
    }
    return false;
}

void PlayerCore::requestDeferredStop() {
    transitionRunState(RunState::Stopping, "deferred stop requested");
    transitionPipelinePhase(PipelinePhase::Flushing, "deferred stop requested");
    applyStopRequestSideEffects("deferred stop requested");
    publishPlaybackStateFromInternalState("deferred stop requested");
}

void PlayerCore::serviceDeferredStop() {
    reapCompletedWorkers();
    if (!consumeDeferredStopPending("service deferred stop")) {
        return;
    }

    ErrorCode deferred_fail_code = ErrorCode::None;
    std::string deferred_fail_message;
    std::string deferred_fail_reason;
    applyStopCompletionSideEffects("service deferred stop", true, true);
    const bool fail_session_pending =
        consumeDeferredFailSession(deferred_fail_code, deferred_fail_message, deferred_fail_reason);
    if (fail_session_pending) {
        applySessionReleaseSideEffects(deferred_fail_reason.c_str());
        setEofReached(false, deferred_fail_reason.c_str());
        clearPendingSeekSerial(deferred_fail_reason.c_str());
        setEndedReason(EndedReason::None, deferred_fail_reason.c_str());
        transitionRunState(RunState::Stopped, deferred_fail_reason.c_str());
        transitionPipelinePhase(PipelinePhase::Idle, deferred_fail_reason.c_str());
        transitionSessionState(SessionState::Failed, deferred_fail_reason.c_str());
        publishPlaybackStateFromInternalState(deferred_fail_reason.c_str());
        emitError(deferred_fail_code,
                  deferred_fail_message.empty() ? std::string("runtime failure") : deferred_fail_message);
        return;
    }
    transitionRunState(RunState::Stopped, "service deferred stop");
    transitionPipelinePhase(PipelinePhase::Idle, "service deferred stop");
    publishPlaybackStateFromInternalState("service deferred stop");
}

/// 提交一帧视频到渲染器，并同步字幕、OSD、截图和视频时钟。
bool PlayerCore::renderFrame(VideoFrame&& frame) {
    if (!video_renderer_ || !frame.valid || !frame.frame) {
        return false;
    }
    if (!isAcceptedTimelineSerial(frame.serial)) {
        counters_.stale_render_frames_dropped.fetch_add(1);
        maybeLogDiagnostics("render-stale");
        return false;
    }
    const double duration = demuxer_ ? demuxer_->getMediaInfo().duration : 0.0;
    // Maintain a fixed renderer order: subtitle state, overlay state, filters, submit, present.
    updateSubtitleOverlay(frame.pts);
    if (render_overlay_sink_) {
        render_overlay_sink_->setOverlayState(position_.load(), duration, volume_.load(), state_.load() == PlaybackState::Paused);
    }
    if (!isHardwarePixelFormat(frame.getFormat())) {
        filter_pipeline_.processVideo(frame);
    }
    video_renderer_->renderFrame(frame);
    video_renderer_->present();
    std::string device_lost_detail;
    if (video_renderer_->deviceLost(&device_lost_detail)) {
        {
            // 失败会话已挂起时不重复上报，避免计数膨胀。
            std::lock_guard<std::mutex> lock(deferred_fail_session_mutex_);
            if (deferred_fail_session_.pending) {
                return false;
            }
        }
        LOG_ERROR("[播放核心][设备丢失] 渲染设备失效，转入会话失败；渲染器=" << startup_selected_renderer_
                  << "；详情=" << device_lost_detail << "；结果=失败");
        return handleRuntimeFailure(ErrorCode::DisplayInitFailed,
                                    ("render device lost: " + device_lost_detail).c_str(),
                                    "render device lost",
                                    FailureRecoveryPolicy::FailSession);
    }
    updateLastRenderedFrame(frame);
    if (frame.duration > 0.0) {
        last_video_frame_duration_.store(frame.duration);
    }
    if (screenshot_requested_.exchange(false)) {
        if (!captureScreenshotFromCachedFrame()) {
            LOG_WARNING("Screenshot request failed");
        }
    }

    if (frame.is_seek_preview) {
        counters_.render_frames.fetch_add(1);
        emitFrameRendered();
        return true;
    }
    clock_.setVideoClock(frame.pts);
    counters_.render_frames.fetch_add(1);
    // When audio is not the master clock, drive position from video PTS.
    if (clock_.getSource() != ClockSource::Audio) {
        position_.store(frame.pts);
        emitPositionChanged(frame.pts);
    }
    maybeLogDiagnostics("render");
    emitFrameRendered();
    return true;
}

/// 在渲染空闲期检查 EOF 收尾条件，必要时自动切到停止态。
void PlayerCore::onRenderIdle() {
    const CoreStateSnapshot snapshot = getCoreStateSnapshot();
    if (snapshot.run_state != RunState::Running || !demuxer_ || !demuxer_->isEof()) {
        return;
    }

    setEofReached(true, "render idle observed EOF");
    transitionPipelinePhase(PipelinePhase::Draining, "render idle observed EOF");

    const bool video_done = (!video_packet_queue_ || (video_packet_queue_->isEof() && video_packet_queue_->empty())) &&
                            video_queue_.empty();
    const bool audio_done = (!audio_packet_queue_ || (audio_packet_queue_->isEof() && audio_packet_queue_->empty())) &&
                            audio_queue_.empty();
    const bool audio_device_drained = !audio_player_ || audio_player_->getBufferedSeconds() <= 0.001;
    if (!video_done || !audio_done || !audio_device_drained) {
        return;
    }

    demux_worker_.requestStop();
    audio_consumer_worker_.requestStop();
    scheduler_.requestStopAsync();
    if (audio_player_) {
        audio_player_->pause();
    }
    setDeferredStopPending(false, "render idle EOF ended");
    clearPendingSeekSerial("render idle EOF ended");
    setEndedReason(EndedReason::Eof, "render idle EOF ended");
    transitionRunState(RunState::Ended, "render idle EOF ended");
    transitionPipelinePhase(PipelinePhase::Idle, "render idle EOF ended");
    publishPlaybackStateFromInternalState("render idle EOF ended");
    LOG_INFO("Playback reached EOF, entering Ended state");
}

/// 向外分发状态回调；先复制回调列表以缩短持锁时间。
void PlayerCore::emitStateChanged(PlaybackState state) {
    std::vector<StateCallback> callbacks;
    {
        std::lock_guard<std::mutex> lock(callback_mutex_);
        callbacks = state_callbacks_;
    }
    for (const auto& cb : callbacks) {
        cb(state);
    }
}

/// 节流分发位置回调，避免高频渲染推进直接压垮 UI 层。
void PlayerCore::emitPositionChanged(double position) {
    const int64_t now_ms = nowSteadyMs();
    // Throttle position callbacks to avoid hammering the UI thread.
    int64_t last_ms = last_position_emit_ms_.load();
    if (now_ms - last_ms < 100) {
        return;
    }
    if (!last_position_emit_ms_.compare_exchange_strong(last_ms, now_ms)) {
        return;
    }

    std::vector<PositionCallback> callbacks;
    {
        std::lock_guard<std::mutex> lock(callback_mutex_);
        callbacks = position_callbacks_;
    }
    for (const auto& cb : callbacks) {
        cb(position);
    }
}

/// 广播一次帧渲染完成事件。
void PlayerCore::emitFrameRendered() {
    std::vector<FrameCallback> callbacks;
    {
        std::lock_guard<std::mutex> lock(callback_mutex_);
        callbacks = frame_callbacks_;
    }
    for (const auto& cb : callbacks) {
        cb();
    }
}

/// 记录错误日志，并向外广播错误码与说明文本。
void PlayerCore::emitError(ErrorCode code, const std::string& message) {
    LOG_ERROR("PlayerCore error: " << message);
    std::vector<ErrorCallback> callbacks;
    {
        std::lock_guard<std::mutex> lock(callback_mutex_);
        callbacks = error_callbacks_;
    }
    for (const auto& cb : callbacks) {
        cb(code, message);
    }
}

}  // namespace vp::core
