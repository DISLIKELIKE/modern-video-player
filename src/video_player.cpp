#include "video_player.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <system_error>
#include <utility>

#include "logger.h"
#include "core/player_core.h"
#include "decoder/decoder_factory.h"
#include "subtitle/subtitle_parser.h"

namespace vp {

std::vector<subtitle::EmbeddedSubtitleTrackInfo> VideoPlayer::embeddedSubtitleTracks() const {
    return core_player_->embeddedSubtitleTracks();
}

int VideoPlayer::selectedEmbeddedSubtitleStreamIndex() const {
    return core_player_->selectedEmbeddedSubtitleStreamIndex();
}

bool VideoPlayer::selectEmbeddedSubtitleStream(int stream_index) {
    return core_player_->selectEmbeddedSubtitleStream(stream_index);
}

bool VideoPlayer::cycleEmbeddedSubtitleTrack(int direction) {
    return core_player_->cycleEmbeddedSubtitleTrack(direction);
}

void VideoPlayer::setPreferredEmbeddedSubtitleStreamIndex(int stream_index) {
    core_player_->setPreferredEmbeddedSubtitleStreamIndex(stream_index);
}

int VideoPlayer::preferredEmbeddedSubtitleStreamIndex() const {
    return core_player_->preferredEmbeddedSubtitleStreamIndex();
}

void VideoPlayer::setEmbeddedSubtitleSelectionPolicy(const subtitle::EmbeddedSubtitleSelectionPolicy& policy) {
    core_player_->setEmbeddedSubtitleSelectionPolicy(policy);
}

subtitle::EmbeddedSubtitleSelectionPolicy VideoPlayer::embeddedSubtitleSelectionPolicy() const {
    return core_player_->embeddedSubtitleSelectionPolicy();
}

std::string VideoPlayer::activeSubtitleSourcePath() const {
    return core_player_->activeSubtitleSourcePath();
}

size_t VideoPlayer::activeSubtitleItemCount() const {
    return core_player_->activeSubtitleItemCount();
}

/// 创建 facade，并把 PlayerCore 状态同步到本层缓存。
VideoPlayer::VideoPlayer() : core_player_(std::make_unique<core::PlayerCore>()) {
    core_player_->onStateChanged([this](core::PlaybackState state) {
        playing_.store(state == core::PlaybackState::Playing);
        paused_.store(state == core::PlaybackState::Paused);
    });
    core_player_->onPositionChanged([this](double pos) {
        current_time_.store(pos);
    });
    core_player_->onError([this](core::ErrorCode, const std::string& message) {
        std::lock_guard<std::mutex> lock(last_error_mutex_);
        last_error_message_ = message;
        failed_.store(true);
    });
}

VideoPlayer::~VideoPlayer() {
    shutdownControl();
    close();
}

/// 打开媒体；播放偏好由 PlayerCore 自行保存，仅重新下发外部字幕。
bool VideoPlayer::open(const std::string& filename) {
    {
        std::lock_guard<std::mutex> lock(last_error_mutex_);
        last_error_message_.clear();
        failed_.store(false);
    }
    core_player_->clearExternalSubtitles();
    const bool ok = core_player_->open(filename);
    if (!ok) {
        LOG_ERROR("Failed to open file with PlayerCore");
        return false;
    }
    if (!subtitle_items_.empty()) {
        core_player_->setExternalSubtitles(subtitle_items_, subtitle_path_);
    }
    return true;
}

/// 关闭底层播放链路，并重置 facade 层缓存状态。
void VideoPlayer::close() {
    core_player_->close();
    clearExternalSubtitle();
    playing_.store(false);
    paused_.store(false);
    current_time_.store(0.0);
}

/// 转发播放请求到底层核心。
void VideoPlayer::play() {
    core_player_->play();
}

/// 转发暂停请求到底层核心。
void VideoPlayer::pause() {
    core_player_->pause();
}

/// 转发停止请求到底层核心。
void VideoPlayer::stop() {
    core_player_->stop();
}

/// 转发绝对 seek 请求；flush 和时间线同步由 PlayerCore 完成。
void VideoPlayer::seek(double timestamp) {
    core_player_->seek(timestamp);
}

bool VideoPlayer::seekToNextChapter() {
    return core_player_->seekToNextChapter();
}

bool VideoPlayer::seekToPreviousChapter() {
    return core_player_->seekToPreviousChapter();
}

size_t VideoPlayer::chapterCount() const {
    return core_player_->chapterCount();
}

bool VideoPlayer::setABRepeatStart() {
    return core_player_->setABRepeatStart();
}

bool VideoPlayer::setABRepeatEnd() {
    return core_player_->setABRepeatEnd();
}

void VideoPlayer::clearABRepeat() {
    core_player_->clearABRepeat();
}

bool VideoPlayer::isABRepeatEnabled() const {
    return core_player_->isABRepeatEnabled();
}

double VideoPlayer::abRepeatStart() const {
    return core_player_->abRepeatStart();
}

double VideoPlayer::abRepeatEnd() const {
    return core_player_->abRepeatEnd();
}

bool VideoPlayer::requestScreenshot() {
    return core_player_->requestScreenshot();
}

bool VideoPlayer::consumeLastScreenshotPath(std::string& path) {
    return core_player_->consumeLastScreenshotPath(path);
}

/// 在暂停态后退一帧，并刷新缓存的播放位置。
bool VideoPlayer::stepFrameBackward() {
    const bool ok = core_player_->stepFrameBackward();
    if (ok) {
        current_time_.store(core_player_->getInfo().position);
    }
    return ok;
}

/// 在暂停态前进一帧，并刷新缓存的播放位置。
bool VideoPlayer::stepFrameForward() {
    const bool ok = core_player_->stepFrameForward();
    if (ok) {
        current_time_.store(core_player_->getInfo().position);
    }
    return ok;
}

/// 驱动显示层事件泵，让输入和窗口请求传递到底层核心。
void VideoPlayer::pumpEvents() {
    core_player_->pumpEvents();
    drainControlCommands();
}

ControlSubmission VideoPlayer::submitOpen(const std::string& path) {
    return submitControl(core::ControlCommandType::Open, 0.0, path);
}

ControlSubmission VideoPlayer::submitPlay() {
    return submitControl(core::ControlCommandType::Play, 0.0, {});
}

ControlSubmission VideoPlayer::submitPause() {
    return submitControl(core::ControlCommandType::Pause, 0.0, {});
}

ControlSubmission VideoPlayer::submitSeek(double seconds) {
    return submitControl(core::ControlCommandType::Seek, seconds, {});
}

ControlSubmission VideoPlayer::submitStop() {
    return submitControl(core::ControlCommandType::Stop, 0.0, {});
}

ControlSubmission VideoPlayer::submitClose() {
    return submitControl(core::ControlCommandType::Close, 0.0, {});
}

std::vector<core::ControlResult> VideoPlayer::consumeControlResults() {
    std::lock_guard<std::mutex> lock(control_results_mutex_);
    std::vector<core::ControlResult> results;
    results.swap(control_results_);
    return results;
}

uint64_t VideoPlayer::controlSessionId() const {
    return control_session_.load();
}

void VideoPlayer::shutdownControl() {
    const std::vector<core::ControlCommand> pending = control_mailbox_.close();
    for (const auto& command : pending) {
        pushControlResult({command.command_id, command.session_id, core::ControlCompletion::Cancelled, 0});
    }
    if (!pending.empty()) {
        LOG_WARNING("[异步控制][关闭] 未执行命令已取消；数量=" << pending.size() << "；结果=Cancelled");
    }
}

/// Open 分配新会话；其余命令归属最近一次已提交的会话。
ControlSubmission VideoPlayer::submitControl(core::ControlCommandType type, double seek_seconds, std::string path) {
    const uint64_t command_id = next_command_id_.fetch_add(1);
    const uint64_t session_id = type == core::ControlCommandType::Open
                                    ? issued_session_.fetch_add(1) + 1
                                    : issued_session_.load();
    const core::ControlSubmitResult result =
        control_mailbox_.submit({command_id, session_id, type, seek_seconds, std::move(path)});
    if (result != core::ControlSubmitResult::Accepted) {
        pushControlResult({command_id, session_id, core::ControlCompletion::Rejected, static_cast<int>(result)});
    }
    return {result, command_id};
}

void VideoPlayer::drainControlCommands() {
    core::ControlCommand command{};
    while (control_mailbox_.waitPop(command, std::chrono::milliseconds(0))) {
        executeControlCommand(command);
    }
}

/// 在 pumpEvents 线程上执行单条命令；非 Open 命令只作用于已打开的同一会话。
void VideoPlayer::executeControlCommand(const core::ControlCommand& command) {
    const auto begin = std::chrono::steady_clock::now();
    const uint64_t active_session = control_session_.load();
    core::ControlCompletion completion = core::ControlCompletion::Completed;
    const char* reason = "";

    if (command.type != core::ControlCommandType::Open && active_session == 0) {
        completion = core::ControlCompletion::Rejected;
        reason = "尚未通过异步接口打开媒体";
    } else if (command.type != core::ControlCommandType::Open && command.session_id != active_session) {
        completion = core::ControlCompletion::Rejected;
        reason = "命令会话与当前已打开会话不一致";
    } else {
        switch (command.type) {
        case core::ControlCommandType::Open: {
            control_mailbox_.setCurrentSession(command.session_id);
            const bool opened = open(command.path);
            control_session_.store(opened ? command.session_id : 0);
            if (!opened) {
                completion = core::ControlCompletion::Failed;
                reason = "打开媒体失败";
            }
            break;
        }
        case core::ControlCommandType::Play:
            play();
            break;
        case core::ControlCommandType::Pause:
            pause();
            break;
        case core::ControlCommandType::Seek:
            seek(command.seek_seconds);
            break;
        case core::ControlCommandType::Stop:
            stop();
            break;
        case core::ControlCommandType::Close:
            close();
            control_session_.store(0);
            break;
        }
    }

    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();
    if (completion == core::ControlCompletion::Completed) {
        LOG_INFO("[异步控制][CommandId=" << command.command_id << "][执行] 命令完成；类型="
                 << core::controlCommandTypeName(command.type) << "；会话=" << command.session_id
                 << "；结果=成功；耗时=" << elapsed_ms << "ms");
    } else {
        LOG_WARNING("[异步控制][CommandId=" << command.command_id << "][执行] 命令未完成；类型="
                    << core::controlCommandTypeName(command.type) << "；会话=" << command.session_id
                    << "；当前会话=" << active_session << "；结果="
                    << (completion == core::ControlCompletion::Failed ? "失败" : "拒绝")
                    << "；原因=" << reason << "；耗时=" << elapsed_ms << "ms");
    }
    pushControlResult({command.command_id, command.session_id, completion, 0});
}

void VideoPlayer::pushControlResult(const core::ControlResult& result) {
    std::lock_guard<std::mutex> lock(control_results_mutex_);
    control_results_.push_back(result);
}

bool VideoPlayer::consumeQuitRequest() {
    return core_player_->consumeQuitRequest();
}

bool VideoPlayer::consumeNextItemRequest() {
    return core_player_->consumeNextItemRequest();
}

bool VideoPlayer::consumePreviousItemRequest() {
    return core_player_->consumePreviousItemRequest();
}

bool VideoPlayer::consumeOpenFileRequest(std::string& path) {
    return core_player_->consumeOpenFileRequest(path);
}

bool VideoPlayer::isPlaying() const {
    return playing_.load();
}

bool VideoPlayer::isPaused() const {
    return paused_.load();
}

bool VideoPlayer::hasEnded() const {
    return core_player_->getDiagnosticsSnapshot().ended_reason == core::EndedReason::Eof;
}

bool VideoPlayer::hasFailed() const {
    return failed_.load();
}

std::string VideoPlayer::lastErrorMessage() const {
    std::lock_guard<std::mutex> lock(last_error_mutex_);
    return last_error_message_;
}

double VideoPlayer::getDuration() const {
    return core_player_->getInfo().duration;
}

double VideoPlayer::getCurrentTime() const {
    return current_time_.load();
}

core::PlaybackInfo VideoPlayer::getInfo() const {
    return core_player_->getInfo();
}

core::DiagnosticsSnapshot VideoPlayer::getDiagnosticsSnapshot() const {
    return core_player_->getDiagnosticsSnapshot();
}

/// 音量由 PlayerCore 裁剪到 [0, 1] 并保存。
void VideoPlayer::setVolume(float volume) {
    core_player_->setVolume(volume);
}

float VideoPlayer::getVolume() const {
    return core_player_->getVolume();
}

/// 倍速由 PlayerCore 裁剪到 [0.5, 2.0] 并保存。
void VideoPlayer::setPlaybackSpeed(double speed) {
    core_player_->setPlaybackSpeed(speed);
}

double VideoPlayer::getPlaybackSpeed() const {
    return core_player_->getPlaybackSpeed();
}

/// 把音频延迟应用到底层播放时间线。
void VideoPlayer::setAudioDelay(double delay_seconds) {
    core_player_->setAudioDelay(delay_seconds);
}

double VideoPlayer::getAudioDelay() const {
    return core_player_->getAudioDelay();
}

/// 把字幕延迟应用到底层字幕时间线。
void VideoPlayer::setSubtitleDelay(double delay_seconds) {
    core_player_->setSubtitleDelay(delay_seconds);
}

double VideoPlayer::getSubtitleDelay() const {
    return core_player_->getSubtitleDelay();
}

/// 硬解偏好在下一次打开媒体时生效。
void VideoPlayer::setPreferHardwareDecode(bool prefer_hardware_decode) {
    core_player_->setPreferHardwareDecode(prefer_hardware_decode);
}

bool VideoPlayer::preferHardwareDecode() const {
    return core_player_->preferHardwareDecode();
}

void VideoPlayer::setPreferredRenderer(render::VideoRendererType renderer_type) {
    core_player_->setPreferredRenderer(renderer_type);
}

render::VideoRendererType VideoPlayer::preferredRenderer() const {
    return core_player_->preferredRenderer();
}

void VideoPlayer::setRendererOverride(std::optional<render::VideoRendererType> value) {
    core_player_->setRendererOverride(value);
}

std::optional<render::VideoRendererType> VideoPlayer::rendererOverride() const {
    return core_player_->rendererOverride();
}

std::string VideoPlayer::videoRendererBackendName() const {
    return core_player_->videoRendererBackendName();
}

const char* VideoPlayer::videoDecoderBackendName() const {
    return decoder::DecoderFactory::backendName(core_player_->videoDecoderBackend());
}

void VideoPlayer::setHotkeyManager(const input::HotkeyManager& hotkey_manager) {
    core_player_->setHotkeyManager(hotkey_manager);
}

const input::HotkeyManager& VideoPlayer::hotkeyManager() const {
    return core_player_->hotkeyManager();
}

/// 校验、解析并安装外部字幕文件。
bool VideoPlayer::loadExternalSubtitle(const std::string& subtitle_file) {
    clearExternalSubtitle();
    if (subtitle_file.empty()) {
        return false;
    }

    std::error_code ec;
    const std::filesystem::path path = std::filesystem::u8path(subtitle_file);
    std::string extension = path.extension().u8string();
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });

    if (!subtitle::isSupportedSubtitleExtension(extension)) {
        LOG_WARNING("Unsupported subtitle extension: " << subtitle_file);
        return false;
    }
    if (!std::filesystem::exists(path, ec) || ec || !std::filesystem::is_regular_file(path, ec) || ec) {
        LOG_WARNING("Subtitle file not found: " << subtitle_file);
        return false;
    }

    auto parser = subtitle::createParserForPath(subtitle_file);
    if (!parser) {
        LOG_WARNING("No subtitle parser available for: " << subtitle_file);
        return false;
    }

    bool parsed = false;
    try {
        parsed = parser->parseFile(subtitle_file);
    } catch (const std::exception& ex) {
        LOG_WARNING("Subtitle parser raised exception: " << ex.what());
        return false;
    } catch (...) {
        LOG_WARNING("Subtitle parser raised unknown exception");
        return false;
    }
    if (!parsed) {
        LOG_WARNING("Failed to parse subtitle file: " << subtitle_file);
        return false;
    }

    subtitle_path_ = subtitle_file;
    subtitle_items_ = parser->items();
    core_player_->setExternalSubtitles(subtitle_items_, subtitle_path_);
    LOG_INFO("Loaded external subtitle: " << subtitle_path_ << " entries=" << subtitle_items_.size());
    return true;
}

/// 清理外部字幕缓存，并从底层核心移除字幕。
void VideoPlayer::clearExternalSubtitle() {
    core_player_->clearExternalSubtitles();
    subtitle_path_.clear();
    subtitle_items_.clear();
}

bool VideoPlayer::hasExternalSubtitle() const {
    return !subtitle_items_.empty();
}

const std::string& VideoPlayer::externalSubtitlePath() const {
    return subtitle_path_;
}

size_t VideoPlayer::externalSubtitleCount() const {
    return subtitle_items_.size();
}

/// 设置字幕可见性，并转发到渲染链路。
void VideoPlayer::setSubtitleEnabled(bool enabled) {
    core_player_->setSubtitleEnabled(enabled);
}

bool VideoPlayer::isSubtitleEnabled() const {
    return core_player_->isSubtitleEnabled();
}

/// 切换字幕可见性，并返回新的状态。
bool VideoPlayer::toggleSubtitleEnabled() {
    return core_player_->toggleSubtitleEnabled();
}

}  // namespace vp

