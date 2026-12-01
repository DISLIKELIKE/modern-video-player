#include "app/playlist_inputs.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <utility>

namespace vp::app {

playlist::PlaylistManager buildPlaylistFromInputs(const std::vector<std::string>& media_inputs) {
    playlist::PlaylistManager manager;
    if (media_inputs.size() == 1) {
        const auto& single_arg = media_inputs.front();
        std::string extension = std::filesystem::path(single_arg).extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
        if (extension == ".m3u8" && manager.loadM3U8(single_arg)) {
            return manager;
        }
    }
    for (const auto& media_input : media_inputs) {
        playlist::PlaylistItem item{};
        item.uri = media_input;
        const auto title = std::filesystem::path(item.uri).filename().string();
        item.title = title.empty() ? item.uri : title;
        manager.addItem(std::move(item));
    }
    return manager;
}

}