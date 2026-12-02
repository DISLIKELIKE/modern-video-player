#pragma once

#include "app/cli_args.h"

namespace vp::app {

// Runs normal playback (or the idle drop window when no input is given) and returns the process exit code.
int runPlaybackApplication(int argc, char* argv[], const PlaybackCliArgs& cli_args);

}  // namespace vp::app
