#pragma once

#include <string>
#include <vector>

#include "playlist/playlist_manager.h"

namespace vp::app {

playlist::PlaylistManager buildPlaylistFromInputs(const std::vector<std::string>& media_inputs);

}