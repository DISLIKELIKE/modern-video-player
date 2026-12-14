// PlayerCore：字幕加载、轨道选择与叠加。
#include "player_core_internal.h"

namespace vp::core {

void PlayerCore::refreshActiveSubtitleTrackLocked() {
    if (!external_subtitle_items_.empty()) {
        subtitle_items_ = external_subtitle_items_;
        subtitle_source_path_ = external_subtitle_source_path_;
    } else {
        subtitle_items_ = embedded_subtitle_items_;
        subtitle_source_path_ = embedded_subtitle_source_path_;
    }
    subtitle_active_indices_.clear();
}
int PlayerCore::selectedEmbeddedSubtitleTrackOrdinalLocked() const {
    if (embedded_subtitle_selected_stream_index_ < 0 || embedded_subtitle_tracks_.empty()) {
        return 0;
    }
    int ordinal = 0;
    for (const auto& track : embedded_subtitle_tracks_) {
        if (!track.supported_codec) {
            continue;
        }
        ++ordinal;
        if (track.stream_index == embedded_subtitle_selected_stream_index_) {
            return ordinal;
        }
    }
    return 0;
}
void PlayerCore::updateSubtitleTrackOverlayState() {
    if (!render_overlay_sink_) {
        return;
    }
    int current_ordinal = 0;
    int track_count = 0;
    std::vector<std::string> track_labels;
    {
        std::lock_guard<std::mutex> lock(subtitle_mutex_);
        track_labels.reserve(embedded_subtitle_tracks_.size());
        for (const auto& track : embedded_subtitle_tracks_) {
            if (!track.supported_codec) {
                continue;
            }
            std::ostringstream label;
            label << (track.language.empty() ? std::string("und") : track.language);
            if (!track.title.empty()) {
                label << " " << track.title;
            }
            if (track.is_forced) {
                label << " [forced]";
            }
            if (track.is_hearing_impaired) {
                label << " [sdh]";
            }
            track_labels.push_back(label.str());
        }
        track_count = static_cast<int>(track_labels.size());
        current_ordinal = selectedEmbeddedSubtitleTrackOrdinalLocked();
    }
    render_overlay_sink_->setSubtitleTrackState(current_ordinal, track_count);
    render_overlay_sink_->setSubtitleTrackCatalog(track_labels, current_ordinal);
}
bool PlayerCore::applyEmbeddedSubtitleTrackSelectionLocked(int stream_index, bool force_reload) {
    std::string media_source_path;
    bool track_found = false;
    bool track_supported = false;
    bool requires_reload = force_reload;
    {
        std::lock_guard<std::mutex> lock(subtitle_mutex_);
        const auto it = std::find_if(embedded_subtitle_tracks_.begin(),
                                     embedded_subtitle_tracks_.end(),
                                     [stream_index](const subtitle::EmbeddedSubtitleTrackInfo& track) {
                                         return track.stream_index == stream_index;
                                     });
        if (it != embedded_subtitle_tracks_.end()) {
            track_found = true;
            track_supported = it->supported_codec;
        }
        if (!track_found || !track_supported) {
            return false;
        }
        requires_reload = requires_reload || embedded_subtitle_selected_stream_index_ != stream_index ||
                          embedded_subtitle_items_.empty();
        media_source_path = current_media_source_path_;
    }
    if (!requires_reload) {
        updateSubtitleTrackOverlayState();
        return true;
    }
    if (media_source_path.empty()) {
        return false;
    }
    const subtitle::EmbeddedSubtitleLoadResult result =
        subtitle::loadEmbeddedSubtitleTrack(media_source_path, stream_index);
    {
        std::lock_guard<std::mutex> lock(subtitle_mutex_);
        if (current_media_source_path_ != media_source_path) {
            return false;
        }
        if (!result.subtitle_stream_found || !result.supported_stream_found) {
            return false;
        }
        embedded_subtitle_selected_stream_index_ = stream_index;
    }
    if (result.loaded) {
        setEmbeddedSubtitles(result.items, result.source_label);
    } else {
        clearEmbeddedSubtitles();
    }
    updateSubtitleTrackOverlayState();
    return result.loaded;
}
void PlayerCore::setEmbeddedSubtitles(std::vector<subtitle::SubtitleItem> subtitles, const std::string& source_path) {
    std::sort(subtitles.begin(), subtitles.end(), [](const subtitle::SubtitleItem& lhs, const subtitle::SubtitleItem& rhs) {
        if (lhs.start_seconds != rhs.start_seconds) {
            return lhs.start_seconds < rhs.start_seconds;
        }
        if (lhs.layer != rhs.layer) {
            return lhs.layer < rhs.layer;
        }
        if (lhs.end_seconds != rhs.end_seconds) {
            return lhs.end_seconds < rhs.end_seconds;
        }
        return lhs.index < rhs.index;
    });

    size_t subtitle_count = 0;
    std::string subtitle_path;
    {
        std::lock_guard<std::mutex> lock(subtitle_mutex_);
        embedded_subtitle_items_ = std::move(subtitles);
        embedded_subtitle_source_path_ = source_path;
        refreshActiveSubtitleTrackLocked();
        subtitle_count = embedded_subtitle_items_.size();
        subtitle_path = embedded_subtitle_source_path_;
    }

    if (render_overlay_sink_) {
        render_overlay_sink_->setSubtitleItems({});
    }
    // Recompute now: while paused no new frame arrives to refresh the overlay.
    updateSubtitleOverlay(position_.load());
    updateSubtitleTrackOverlayState();
    LOG_INFO("Embedded subtitle track attached: path=" << subtitle_path << ", entries=" << subtitle_count);
}
void PlayerCore::clearEmbeddedSubtitles() {
    {
        std::lock_guard<std::mutex> lock(subtitle_mutex_);
        embedded_subtitle_items_.clear();
        embedded_subtitle_source_path_.clear();
        refreshActiveSubtitleTrackLocked();
    }

    if (render_overlay_sink_) {
        render_overlay_sink_->setSubtitleItems({});
    }
    updateSubtitleTrackOverlayState();
}

void PlayerCore::setExternalSubtitles(std::vector<subtitle::SubtitleItem> subtitles, const std::string& source_path) {
    std::sort(subtitles.begin(), subtitles.end(), [](const subtitle::SubtitleItem& lhs, const subtitle::SubtitleItem& rhs) {
        if (lhs.start_seconds != rhs.start_seconds) {
            return lhs.start_seconds < rhs.start_seconds;
        }
        if (lhs.layer != rhs.layer) {
            return lhs.layer < rhs.layer;
        }
        if (lhs.end_seconds != rhs.end_seconds) {
            return lhs.end_seconds < rhs.end_seconds;
        }
        return lhs.index < rhs.index;
    });

    size_t subtitle_count = 0;
    std::string subtitle_path;
    {
        std::lock_guard<std::mutex> lock(subtitle_mutex_);
        external_subtitle_items_ = std::move(subtitles);
        external_subtitle_source_path_ = source_path;
        refreshActiveSubtitleTrackLocked();
        subtitle_count = external_subtitle_items_.size();
        subtitle_path = external_subtitle_source_path_;
    }

    if (render_overlay_sink_) {
        render_overlay_sink_->setSubtitleItems({});
    }
    updateSubtitleOverlay(position_.load());
    LOG_INFO("Subtitle track attached: path=" << subtitle_path << ", entries=" << subtitle_count);
}

void PlayerCore::clearExternalSubtitles() {
    {
        std::lock_guard<std::mutex> lock(subtitle_mutex_);
        external_subtitle_items_.clear();
        external_subtitle_source_path_.clear();
        refreshActiveSubtitleTrackLocked();
    }

    if (render_overlay_sink_) {
        render_overlay_sink_->setSubtitleItems({});
    }
}

bool PlayerCore::hasExternalSubtitles() const {
    std::lock_guard<std::mutex> lock(subtitle_mutex_);
    return !external_subtitle_items_.empty();
}
std::vector<subtitle::EmbeddedSubtitleTrackInfo> PlayerCore::embeddedSubtitleTracks() const {
    std::lock_guard<std::mutex> lock(subtitle_mutex_);
    return embedded_subtitle_tracks_;
}
int PlayerCore::selectedEmbeddedSubtitleStreamIndex() const {
    std::lock_guard<std::mutex> lock(subtitle_mutex_);
    return embedded_subtitle_selected_stream_index_;
}
bool PlayerCore::selectEmbeddedSubtitleStream(int stream_index) {
    return applyEmbeddedSubtitleTrackSelectionLocked(stream_index, true);
}
bool PlayerCore::cycleEmbeddedSubtitleTrack(int direction) {
    if (direction == 0) {
        return false;
    }
    int target_stream = -1;
    {
        std::lock_guard<std::mutex> lock(subtitle_mutex_);
        if (embedded_subtitle_tracks_.empty()) {
            return false;
        }
        std::vector<int> supported_streams;
        supported_streams.reserve(embedded_subtitle_tracks_.size());
        for (const auto& track : embedded_subtitle_tracks_) {
            if (track.supported_codec) {
                supported_streams.push_back(track.stream_index);
            }
        }
        if (supported_streams.empty()) {
            return false;
        }
        int current_index = -1;
        for (size_t i = 0; i < supported_streams.size(); ++i) {
            if (supported_streams[i] == embedded_subtitle_selected_stream_index_) {
                current_index = static_cast<int>(i);
                break;
            }
        }
        if (current_index < 0) {
            target_stream = direction > 0 ? supported_streams.front() : supported_streams.back();
        } else {
            const int step = direction > 0 ? 1 : -1;
            const int next_index = (current_index + step + static_cast<int>(supported_streams.size())) %
                                   static_cast<int>(supported_streams.size());
            target_stream = supported_streams[static_cast<size_t>(next_index)];
        }
    }
    if (target_stream < 0) {
        return false;
    }
    return applyEmbeddedSubtitleTrackSelectionLocked(target_stream, true);
}
void PlayerCore::setPreferredEmbeddedSubtitleStreamIndex(int stream_index) {
    std::lock_guard<std::mutex> lock(subtitle_mutex_);
    preferred_embedded_subtitle_stream_index_ = stream_index;
}
int PlayerCore::preferredEmbeddedSubtitleStreamIndex() const {
    std::lock_guard<std::mutex> lock(subtitle_mutex_);
    return preferred_embedded_subtitle_stream_index_;
}
void PlayerCore::setEmbeddedSubtitleSelectionPolicy(const subtitle::EmbeddedSubtitleSelectionPolicy& policy) {
    std::lock_guard<std::mutex> lock(subtitle_mutex_);
    embedded_subtitle_selection_policy_ = policy;
}
subtitle::EmbeddedSubtitleSelectionPolicy PlayerCore::embeddedSubtitleSelectionPolicy() const {
    std::lock_guard<std::mutex> lock(subtitle_mutex_);
    return embedded_subtitle_selection_policy_;
}
std::string PlayerCore::activeSubtitleSourcePath() const {
    std::lock_guard<std::mutex> lock(subtitle_mutex_);
    return subtitle_source_path_;
}
size_t PlayerCore::activeSubtitleItemCount() const {
    std::lock_guard<std::mutex> lock(subtitle_mutex_);
    return subtitle_items_.size();
}

void PlayerCore::setSubtitleEnabled(bool enabled) {
    bool changed = false;
    bool has_subtitle_track = false;
    {
        std::lock_guard<std::mutex> lock(subtitle_mutex_);
        has_subtitle_track = !subtitle_items_.empty();
        if (subtitle_enabled_ == enabled) {
            return;
        }
        subtitle_enabled_ = enabled;
        subtitle_active_indices_.clear();
        changed = true;
    }

    if (!changed) {
        return;
    }

    if (render_overlay_sink_) {
        if (!enabled) {
            render_overlay_sink_->setSubtitleItems({});
        } else {
            updateSubtitleOverlay(position_.load());
        }
    }

    LOG_INFO("Subtitle display " << (enabled ? "enabled" : "disabled"));
    if (enabled && !has_subtitle_track) {
        LOG_WARNING("Subtitle display enabled, but no subtitle track is loaded");
    }
}

bool PlayerCore::isSubtitleEnabled() const {
    std::lock_guard<std::mutex> lock(subtitle_mutex_);
    return subtitle_enabled_;
}

bool PlayerCore::toggleSubtitleEnabled() {
    const bool next_enabled = !isSubtitleEnabled();
    setSubtitleEnabled(next_enabled);
    return next_enabled;
}

/// 根据当前位置和字幕延迟，计算当前应显示的字幕条目。
void PlayerCore::updateSubtitleOverlay(double position_seconds) {
    if (!render_overlay_sink_) {
        return;
    }

    const double adjusted_position = std::max(0.0, position_seconds - subtitle_delay_seconds_.load());
    render_overlay_sink_->setSubtitleClock(adjusted_position);

    std::vector<subtitle::SubtitleItem> active_items;
    bool subtitle_changed = false;
    {
        std::lock_guard<std::mutex> lock(subtitle_mutex_);
        std::vector<int> next_active_indices;
        if (subtitle_enabled_ && !subtitle_items_.empty()) {
            next_active_indices = subtitle::collectActiveSubtitleIndices(subtitle_items_, adjusted_position);
            if (next_active_indices != subtitle_active_indices_) {
                subtitle_active_indices_ = next_active_indices;
                subtitle_changed = true;
            }
            if (subtitle_changed) {
                active_items.reserve(subtitle_active_indices_.size());
                for (int index : subtitle_active_indices_) {
                    if (index >= 0 && index < static_cast<int>(subtitle_items_.size())) {
                        active_items.push_back(subtitle_items_[static_cast<size_t>(index)]);
                    }
                }
            }
        } else if (!subtitle_active_indices_.empty()) {
            subtitle_active_indices_.clear();
            subtitle_changed = true;
        }
    }

    if (subtitle_changed) {
        render_overlay_sink_->setSubtitleItems(active_items);
    }
}

}  // namespace vp::core
