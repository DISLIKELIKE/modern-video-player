#pragma once

// Internal core types shared by PlayerCore and its decoder sessions (includes FFmpeg).
extern "C" {
#include <libavcodec/avcodec.h>
}

#include <memory>

#include "core/player_types.h"
#include "core/timeline_serial.h"
#include "thread_safe_queue.h"

namespace vp::core {

enum class FailureRecoveryPolicy {
    EmitOnly,
    StopPlayback,
    FailSession
};

// Failure captured under a codec lock; handled only after the lock is released.
struct PendingRuntimeFailure {
    bool pending{false};
    ErrorCode code{ErrorCode::None};
    const char* message{nullptr};
    const char* reason{nullptr};
    FailureRecoveryPolicy policy{FailureRecoveryPolicy::EmitOnly};
};

inline bool deferRuntimeFailure(PendingRuntimeFailure& failure,
                                ErrorCode code,
                                const char* message,
                                const char* reason,
                                FailureRecoveryPolicy policy) {
    failure.pending = true;
    failure.code = code;
    failure.message = message;
    failure.reason = reason;
    failure.policy = policy;
    return false;
}

struct AvPacketDeleter {
    void operator()(AVPacket* packet) const noexcept {
        if (packet) {
            av_packet_free(&packet);
        }
    }
};

using PacketPtr = std::unique_ptr<AVPacket, AvPacketDeleter>;

struct DemuxPacket {
    PacketPtr packet;
    TimelineSerial serial{kInvalidTimelineSerial};
};

using PacketQueue = ThreadSafeQueue<DemuxPacket>;

}  // namespace vp::core