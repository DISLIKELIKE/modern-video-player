// Compile-only guard: built without FFmpeg include paths, so any FFmpeg leak into these headers fails the build.
#include "core/player_types.h"
#include "render/renderer_types.h"
#include "video_player.h"

int main() {
    return sizeof(vp::VideoPlayer) > 0 ? 0 : 1;
}
