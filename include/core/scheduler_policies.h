#pragma once

namespace vp::core {

enum class SchedulerEndedPolicy {
    StopOutput,
    HoldLastFrame,
    HoldLastFrameNoClockSync
};

enum class SchedulerClockPolicy {
    UseClockSource,
    AudioMaster,
    VideoMaster,
    SystemMonotonic
};

enum class SchedulerAudioMasterPolicy {
    Disabled,
    SoftWhenAudioReady,
    RequireBufferedAudio
};

}  // namespace vp::core
