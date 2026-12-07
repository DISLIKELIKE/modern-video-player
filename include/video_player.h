#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "core/control_mailbox.h"
#include "core/player_core.h"
#include "subtitle/subtitle_parser.h"

namespace vp {

struct ControlSubmission {
    core::ControlSubmitResult result;
    uint64_t command_id;
};

class VideoPlayer {
public:
    VideoPlayer();
    ~VideoPlayer();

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

    // 异步控制：任意线程提交，在调用 pumpEvents() 的线程上按序执行。
    ControlSubmission submitOpen(const std::string& path);
    ControlSubmission submitPlay();
    ControlSubmission submitPause();
    ControlSubmission submitSeek(double seconds);
    ControlSubmission submitStop();
    ControlSubmission submitClose();
    std::vector<core::ControlResult> consumeControlResults();
    uint64_t controlSessionId() const;
    // 关闭邮箱，未执行命令回执 Cancelled；之后的提交均被拒绝。
    void shutdownControl();

    bool isPlaying() const;
    bool isPaused() const;
    bool hasEnded() const;
    bool hasFailed() const;
    // 最近一次 PlayerCore 上报的错误；下一次 open() 时清空。
    std::string lastErrorMessage() const;
    double getDuration() const;
    double getCurrentTime() const;
    core::PlaybackInfo getInfo() const;
    core::DiagnosticsSnapshot getDiagnosticsSnapshot() const;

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
    std::string videoRendererBackendName() const;
    const char* videoDecoderBackendName() const;
    void setHotkeyManager(const input::HotkeyManager& hotkey_manager);
    const input::HotkeyManager& hotkeyManager() const;

    bool loadExternalSubtitle(const std::string& subtitle_file);
    void clearExternalSubtitle();
    bool hasExternalSubtitle() const;
    const std::string& externalSubtitlePath() const;
    size_t externalSubtitleCount() const;
    std::vector<subtitle::EmbeddedSubtitleTrackInfo> embeddedSubtitleTracks() const {
        return core_player_->embeddedSubtitleTracks();
    }
    int selectedEmbeddedSubtitleStreamIndex() const {
        return core_player_->selectedEmbeddedSubtitleStreamIndex();
    }
    bool selectEmbeddedSubtitleStream(int stream_index) {
        return core_player_->selectEmbeddedSubtitleStream(stream_index);
    }
    bool cycleEmbeddedSubtitleTrack(int direction) {
        return core_player_->cycleEmbeddedSubtitleTrack(direction);
    }
    void setPreferredEmbeddedSubtitleStreamIndex(int stream_index) {
        core_player_->setPreferredEmbeddedSubtitleStreamIndex(stream_index);
    }
    int preferredEmbeddedSubtitleStreamIndex() const {
        return core_player_->preferredEmbeddedSubtitleStreamIndex();
    }
    void setEmbeddedSubtitleSelectionPolicy(const subtitle::EmbeddedSubtitleSelectionPolicy& policy) {
        core_player_->setEmbeddedSubtitleSelectionPolicy(policy);
    }
    subtitle::EmbeddedSubtitleSelectionPolicy embeddedSubtitleSelectionPolicy() const {
        return core_player_->embeddedSubtitleSelectionPolicy();
    }
    std::string activeSubtitleSourcePath() const {
        return core_player_->activeSubtitleSourcePath();
    }
    size_t activeSubtitleItemCount() const {
        return core_player_->activeSubtitleItemCount();
    }
    void setSubtitleEnabled(bool enabled);
    bool isSubtitleEnabled() const;
    bool toggleSubtitleEnabled();

private:
    ControlSubmission submitControl(core::ControlCommandType type, double seek_seconds, std::string path);
    void executeControlCommand(const core::ControlCommand& command);
    void pushControlResult(const core::ControlResult& result);
    void drainControlCommands();

    const std::unique_ptr<core::PlayerCore> core_player_;
    core::ControlMailbox control_mailbox_{32};
    std::atomic<uint64_t> next_command_id_{1};
    std::atomic<uint64_t> issued_session_{0};
    std::atomic<uint64_t> control_session_{0};
    std::mutex control_results_mutex_;
    std::vector<core::ControlResult> control_results_;
    mutable std::mutex last_error_mutex_;
    std::string last_error_message_;
    std::atomic<bool> failed_{false};
    std::atomic<bool> playing_{false};
    std::atomic<bool> paused_{false};
    std::atomic<double> current_time_{0.0};
    std::string subtitle_path_;
    std::vector<subtitle::SubtitleItem> subtitle_items_;
};

}  // namespace vp
