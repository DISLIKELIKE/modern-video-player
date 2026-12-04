#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "playlist/playlist_manager.h"

namespace vp::app {

playlist::PlaylistManager buildPlaylistFromInputs(const std::vector<std::string>& media_inputs);

// Media paths are UTF-8 (SDL2main argv, SDL drop events, FFmpeg); never build paths from them with path(std::string).
std::filesystem::path pathFromUtf8(const std::string& utf8_path);

struct FolderPlaylist {
    playlist::PlaylistManager manager;
    size_t start_index{0};
};

// Lists media files next to a local UTF-8 file path (natural name order, no recursion).
std::optional<FolderPlaylist> buildFolderPlaylist(const std::string& utf8_media_path, std::string* failure_reason = nullptr);

}
