#include "video_player.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <system_error>

#include "logger.h"
#include "decoder/decoder_factory.h"
#include "subtitle/subtitle_parser.h"

namespace vp {

/// 创建 facade，并把 PlayerCore 状态同步到本层缓存。
VideoPlayer::VideoPlayer() : core_player_(std::make_unique<core::PlayerCore>()) {
    core_player_->onStateChanged([this](core::PlaybackState state) {
        playing_.store(state == core::PlaybackState::Playing);
        paused_.store(state == core::PlaybackState::Paused);
    });
    core_player_->onPositionChanged([this](double pos) {
        current_time_.store(pos);
    });
}

VideoPlayer::~VideoPlayer() {
    close();
}

/// 打开媒体；播放偏好由 PlayerCore 自行保存，仅重新下发外部字幕。
bool VideoPlayer::open(const std::string& filename) {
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

