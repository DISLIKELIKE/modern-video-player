// Internal core header (includes FFmpeg). External code should use video_player.h or the C SDK.
#pragma once



extern "C" {

#include <libavcodec/avcodec.h>

#include <libavutil/channel_layout.h>

}



#include <atomic>

#include <chrono>

#include <cstddef>

#include <cstdint>

#include <functional>

#include <memory>

#include <mutex>

#include <limits>

#include <optional>

#include <string>

#include <thread>

#include <vector>



#include "core/clock.h"
#include "core/playback_strategy.h"
#include "core/audio_decoder_session.h"
#include "core/decode_types.h"
#include "core/player_types.h"
#include "core/runtime_counters.h"
#include "core/video_decoder_session.h"
#include "core/frame.h"
#include "core/frame_queue.h"
#include "core/scheduler.h"
#include "core/video_decoder_resources.h"
#include "core/worker_thread.h"

#include "decoder/decoder_capability.h"

#include "demuxer.h"

#include "filters/filter_pipeline.h"

#include "input/hotkey_manager.h"
#include "input/playback_input_source.h"

#include "render/render_overlay_sink.h"
#include "render/video_renderer.h"

#include "subtitle/embedded_subtitle_loader.h"

#include "subtitle/subtitle_parser.h"

#include "thread_safe_queue.h"



namespace vp {

class AudioPlayer;

}

struct SwrContext;

struct SwsContext;



namespace vp::core {



class PlayerCore {

public:

    PlayerCore();

    ~PlayerCore();



    bool open(const std::string& filename);

    void close();



    void play();

    void pause();

    void stop();

    void seek(double timestamp);

    bool seekToNextChapter();

    bool seekToPreviousChapter();

    size_t chapterCount() const;

    bool setABRepeatStart();

    bool setABRepeatEnd();

    void clearABRepeat();

    bool isABRepeatEnabled() const;

    double abRepeatStart() const;

    double abRepeatEnd() const;

    bool requestScreenshot();

    bool consumeLastScreenshotPath(std::string& path);

    bool stepFrameBackward();

    bool stepFrameForward();

    void pumpEvents();

    bool consumeQuitRequest();

    bool consumeNextItemRequest();

    bool consumePreviousItemRequest();

    bool consumeOpenFileRequest(std::string& path);



    PlaybackState getState() const;

    PlaybackInfo getInfo() const;

    DiagnosticsSnapshot getDiagnosticsSnapshot() const;



    void setVolume(float volume);

    float getVolume() const;



    void setPlaybackSpeed(double speed);

    double getPlaybackSpeed() const;

    void setAudioDelay(double delay_seconds);

    double getAudioDelay() const;

    void setSubtitleDelay(double delay_seconds);

    double getSubtitleDelay() const;

    void setPreferHardwareDecode(bool prefer_hardware_decode);

    bool preferHardwareDecode() const;

    void setPreferredRenderer(render::VideoRendererType renderer_type);

    render::VideoRendererType preferredRenderer() const;

    void setRendererOverride(std::optional<render::VideoRendererType> value);

    std::optional<render::VideoRendererType> rendererOverride() const;

    decoder::DecoderBackend videoDecoderBackend() const;

    std::string videoRendererBackendName() const;

    void setExternalSubtitles(std::vector<subtitle::SubtitleItem> subtitles, const std::string& source_path);

    void clearExternalSubtitles();

    bool hasExternalSubtitles() const;

    std::vector<subtitle::EmbeddedSubtitleTrackInfo> embeddedSubtitleTracks() const;

    int selectedEmbeddedSubtitleStreamIndex() const;

    bool selectEmbeddedSubtitleStream(int stream_index);

    bool cycleEmbeddedSubtitleTrack(int direction);

    void setPreferredEmbeddedSubtitleStreamIndex(int stream_index);

    int preferredEmbeddedSubtitleStreamIndex() const;

    void setEmbeddedSubtitleSelectionPolicy(const subtitle::EmbeddedSubtitleSelectionPolicy& policy);

    subtitle::EmbeddedSubtitleSelectionPolicy embeddedSubtitleSelectionPolicy() const;

    std::string activeSubtitleSourcePath() const;

    size_t activeSubtitleItemCount() const;

    void setSubtitleEnabled(bool enabled);

    bool isSubtitleEnabled() const;

    bool toggleSubtitleEnabled();

    void setHotkeyManager(const input::HotkeyManager& hotkey_manager);

    const input::HotkeyManager& hotkeyManager() const;



    using StateCallback = std::function<void(PlaybackState)>;

    using PositionCallback = std::function<void(double)>;

    using ErrorCallback = std::function<void(ErrorCode, const std::string&)>;

    using FrameCallback = std::function<void()>;



    // Callbacks may run on worker threads; they must not call back into PlayerCore control APIs.
    void onStateChanged(StateCallback callback);

    void onPositionChanged(PositionCallback callback);

    void onError(ErrorCallback callback);

    void onFrameRendered(FrameCallback callback);



private:

    enum class SessionState {

        Closed,

        Opening,

        Ready,

        Closing,

        Failed

    };



    enum class RunState {

        Stopped,

        Starting,

        Running,

        Pausing,

        Paused,

        Stopping,

        Ended

    };



    enum class PipelinePhase {

        Idle,

        Normal,

        Seeking,

        Draining,

        Flushing

    };



    struct CoreStateSnapshot {

        SessionState session_state{SessionState::Closed};

        RunState run_state{RunState::Stopped};

        PipelinePhase pipeline_phase{PipelinePhase::Idle};

        bool eof_reached{false};

        bool pending_seek{false};

        bool deferred_stop_pending{false};

        TimelineSerial timeline_serial{kInvalidTimelineSerial};

        TimelineSerial pending_seek_serial{kInvalidTimelineSerial};

        EndedReason ended_reason{EndedReason::None};

    };

    struct DeferredFailSessionState {

        bool pending{false};

        ErrorCode code{ErrorCode::None};

        std::string message;

        std::string reason{"unspecified"};

    };



    // failed=false means the step succeeded; otherwise open() reports these fields via fail_open.
    struct OpenStepFailure {
        bool failed{false};
        ErrorCode code{ErrorCode::None};
        const char* message{""};
        const char* reason{""};
    };

    void selectInitialSubtitleTrack();

    void recordStartupPlan(const platform::PlatformCapabilities& platform_capabilities,
                           const PlaybackOpenPlan& open_plan);

    OpenStepFailure initVideoRenderer(const MediaInfo& info,
                                      const PlaybackOpenPlan& open_plan,
                                      const platform::PlatformCapabilities& platform_capabilities);

    OpenStepFailure initAudioOutput(const MediaInfo& info, bool has_video_stream, bool has_audio_stream);

    void resetOpenRequestState();

    PlaybackOpenPlan buildOpenPlan(const MediaInfo& info, platform::PlatformCapabilities& platform_capabilities);

    void finishOpen(const MediaInfo& info, bool has_video_stream, bool has_audio_stream);

    void applyPlaybackCommand(const input::PlaybackCommand& command);

    void applySeekCommand(const input::PlaybackCommand& command);

    bool initDecoders(const PlaybackOpenPlan& plan);

    void releaseDecoders();

    void configureFrameQueues(const MediaInfo& info);

    void startDemuxThread();

    void stopDemuxThread();

    void startAudioConsumer();

    void stopAudioConsumer();

    void flushPipelines();

    void applyStartPlaybackSideEffects(const char* reason);

    void applyResumePlaybackSideEffects(const char* reason);

    void applyPausePlaybackSideEffects(const char* reason);

    void applyStopRequestSideEffects(const char* reason);

    void applyStopCompletionSideEffects(const char* reason, bool rewind_demux, bool reset_position);

    bool applySeekSideEffects(double timestamp,
                              bool was_playing,
                              bool restart_demux,
                              TimelineSerial pending_seek_serial,
                              const char* reason);

    void applySessionReleaseSideEffects(const char* reason);

    bool handleRuntimeFailure(ErrorCode code,
                              const char* message,
                              const char* reason,
                              FailureRecoveryPolicy policy);

    void requestDeferredStop();

    void serviceDeferredStop();

    void reapCompletedWorkers();



    struct SeekDropState {
        std::atomic<TimelineSerial> serial{kInvalidTimelineSerial};
        std::atomic<double> target{0.0};
        std::atomic<uint64_t> dropped{0};
        std::atomic<bool> preview_pending{false};
    };

    static constexpr double kSeekPreviewMinGapSeconds = 0.5;

    void armSeekDrop(double target_seconds, TimelineSerial serial);

    bool shouldDropBeforeSeekTarget(SeekDropState& state, TimelineSerial serial, double pts,
                                    double duration, const char* stream_tag);

    bool decodeVideoFrame(VideoFrame& out);

    bool decodeAudioFrame(AudioFrame& out);

    bool renderFrame(VideoFrame&& frame);

    void onRenderIdle();

    void rebuildChapterPoints();

    void handleABRepeatLoop();

    bool captureScreenshot(const VideoFrame& frame);

    bool captureScreenshotFrame(const AVFrame* frame);

    bool captureScreenshotFromCachedFrame();

    bool stepFrame(int direction);

    bool renderPausedFrameAtOrAfter(double target_seconds);

    double estimateFrameStepSeconds() const;

    void updateLastRenderedFrame(const VideoFrame& frame);

    void clearLastRenderedFrame();

    void updateSubtitleOverlay(double position_seconds);
    void setEmbeddedSubtitles(std::vector<subtitle::SubtitleItem> subtitles, const std::string& source_path);
    void clearEmbeddedSubtitles();
    void refreshActiveSubtitleTrackLocked();
    bool applyEmbeddedSubtitleTrackSelectionLocked(int stream_index, bool force_reload);
    int selectedEmbeddedSubtitleTrackOrdinalLocked() const;
    void updateSubtitleTrackOverlayState();

    bool transitionSessionState(SessionState next, const char* reason);

    bool transitionRunState(RunState next, const char* reason);

    bool transitionPipelinePhase(PipelinePhase next, const char* reason);

    TimelineSerial allocateNextTimelineSerial(const char* reason);

    void activateTimelineSerial(TimelineSerial serial, const char* reason);

    void setPendingSeekSerial(TimelineSerial serial, const char* reason);

    void clearPendingSeekSerial(const char* reason);

    TimelineSerial currentTimelineSerial() const;

    TimelineSerial acceptedTimelineSerial() const;

    bool isCurrentTimelineSerial(TimelineSerial serial) const;

    bool isAcceptedTimelineSerial(TimelineSerial serial) const;

    void setEofReached(bool eof_reached, const char* reason);

    void setDeferredStopPending(bool deferred_stop_pending, const char* reason);

    void setEndedReason(EndedReason ended_reason, const char* reason);

    bool consumeDeferredStopPending(const char* reason);

    void armDeferredFailSession(ErrorCode code, const char* message, const char* reason);

    bool consumeDeferredFailSession(ErrorCode& code, std::string& message, std::string& reason);

    void clearDeferredFailSession(const char* reason);

    CoreStateSnapshot getCoreStateSnapshot() const;

    SchedulerControlSnapshot makeSchedulerControlSnapshot() const;

    void publishPlaybackStateFromInternalState(const char* reason);



    void emitStateChanged(PlaybackState state);

    void emitPositionChanged(double position);

    void emitFrameRendered();

    void emitError(ErrorCode code, const std::string& message);

    void resetDiagnostics();

    void maybeLogDiagnostics(const char* source_tag);



    std::unique_ptr<Demuxer> demuxer_;

    render::VideoRendererPtr video_renderer_;
    input::IPlaybackInputSource* playback_input_source_{nullptr};
    render::IRenderOverlaySink* render_overlay_sink_{nullptr};

    std::unique_ptr<AudioPlayer> audio_player_;

    bool audio_device_open_attempted_{false};

    std::uint64_t audio_init_latency_ms_{0};

    std::string audio_init_strategy_{"not-run"};

    std::string audio_init_detail_;

    std::string startup_platform_{"Unknown"};

    std::string startup_renderer_capabilities_{"none"};

    std::string startup_decoder_capabilities_{"none"};
    std::string startup_renderer_compiled_set_{"none"};
    std::string startup_renderer_runtime_set_{"none"};
    std::string startup_decoder_compiled_set_{"none"};
    std::string startup_decoder_runtime_set_{"none"};

    std::string startup_renderer_candidates_{"none"};

    std::string startup_decoder_candidates_{"none"};

    std::string startup_renderer_plan_reason_{"none"};

    std::string startup_decoder_plan_reason_{"none"};

    std::string startup_selected_renderer_{"None"};

    std::string startup_selected_decoder_{"Unknown"};

    std::string startup_renderer_fallback_reason_{"none"};

    std::string startup_decoder_fallback_reason_{"none"};



    Scheduler scheduler_;

    Clock clock_;

    VideoFrameQueue video_queue_{16};

    AudioFrameQueue audio_queue_{32};

    std::unique_ptr<PacketQueue> video_packet_queue_;

    std::unique_ptr<PacketQueue> audio_packet_queue_;



    WorkerThread demux_worker_;

    WorkerThread audio_consumer_worker_;



    VideoDecoderSession video_decoder_;

    AudioDecoderSession audio_decoder_;



    std::atomic<PlaybackState> state_{PlaybackState::Stopped};

    std::atomic<TimelineSerial> next_timeline_serial_{1};

    std::atomic<TimelineSerial> audio_output_serial_{kInvalidTimelineSerial};

    SeekDropState video_seek_drop_{};

    SeekDropState audio_seek_drop_{};

    mutable std::mutex core_state_mutex_;

    CoreStateSnapshot core_state_{};

    mutable std::mutex deferred_fail_session_mutex_;

    DeferredFailSessionState deferred_fail_session_{};

    std::atomic<double> position_{0.0};

    std::atomic<float> volume_{1.0f};

    std::atomic<double> speed_{1.0};

    std::atomic<double> audio_delay_seconds_{0.0};

    std::atomic<double> subtitle_delay_seconds_{0.0};

    std::atomic<bool> prefer_hardware_decode_{true};

    std::atomic<render::VideoRendererType> preferred_renderer_{render::VideoRendererType::Auto};

    mutable std::mutex preference_mutex_;

    std::optional<render::VideoRendererType> renderer_override_;

    std::atomic<bool> opened_{false};

    std::atomic<bool> quit_requested_{false};

    std::atomic<bool> next_item_requested_{false};

    std::atomic<bool> previous_item_requested_{false};
    std::thread::id event_thread_id_{};
    std::atomic<bool> event_thread_violation_logged_{false};

    std::mutex open_file_request_mutex_;

    bool open_file_requested_{false};

    std::string open_file_path_;

    std::vector<double> chapter_points_;

    std::atomic<bool> ab_repeat_enabled_{false};

    std::atomic<double> ab_repeat_start_{-1.0};

    std::atomic<double> ab_repeat_end_{-1.0};

    std::atomic<int64_t> ab_repeat_last_loop_ms_{0};

    std::atomic<bool> screenshot_requested_{false};

    std::atomic<double> last_video_frame_duration_{0.0};

    filters::FilterPipeline filter_pipeline_;



    mutable std::mutex callback_mutex_;

    std::vector<StateCallback> state_callbacks_;

    std::vector<PositionCallback> position_callbacks_;

    std::vector<ErrorCallback> error_callbacks_;

    std::vector<FrameCallback> frame_callbacks_;

    std::atomic<int64_t> last_position_emit_ms_{0};

    RuntimeCounters counters_;

    std::atomic<int64_t> last_diag_log_ms_{0};

    std::mutex video_codec_mutex_;

    std::mutex audio_codec_mutex_;



    mutable std::mutex subtitle_mutex_;

    std::vector<subtitle::SubtitleItem> subtitle_items_;
    std::vector<subtitle::SubtitleItem> external_subtitle_items_;
    std::vector<subtitle::SubtitleItem> embedded_subtitle_items_;
    std::vector<subtitle::EmbeddedSubtitleTrackInfo> embedded_subtitle_tracks_;

    std::string current_media_source_path_;

    std::string subtitle_source_path_;
    std::string external_subtitle_source_path_;
    std::string embedded_subtitle_source_path_;
    int embedded_subtitle_selected_stream_index_{-1};
    int preferred_embedded_subtitle_stream_index_{-1};
    subtitle::EmbeddedSubtitleSelectionPolicy embedded_subtitle_selection_policy_{};

    std::vector<int> subtitle_active_indices_;

    bool subtitle_enabled_{true};

    input::HotkeyManager hotkey_manager_{};

    mutable std::mutex screenshot_mutex_;

    mutable std::mutex rendered_frame_mutex_;

    std::string last_screenshot_path_;

    bool screenshot_path_pending_{false};

    AVFrame* last_rendered_frame_{nullptr};

};



}  // namespace vp::core
