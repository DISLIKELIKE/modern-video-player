// PlayerCore：会话/运行/管线状态机与时间线序号。
#include "player_core_internal.h"

namespace vp::core {

PlayerCore::CoreStateSnapshot PlayerCore::getCoreStateSnapshot() const {
    std::lock_guard<std::mutex> lock(core_state_mutex_);
    return core_state_;
}

SchedulerControlSnapshot PlayerCore::makeSchedulerControlSnapshot() const {
    const CoreStateSnapshot snapshot = getCoreStateSnapshot();
    SchedulerControlSnapshot control;

    switch (snapshot.run_state) {
    case RunState::Stopped:
        control.run_state = SchedulerRunState::Stopped;
        break;
    case RunState::Starting:
        control.run_state = SchedulerRunState::Starting;
        break;
    case RunState::Running:
        control.run_state = SchedulerRunState::Running;
        break;
    case RunState::Pausing:
        control.run_state = SchedulerRunState::Pausing;
        break;
    case RunState::Paused:
        control.run_state = SchedulerRunState::Paused;
        break;
    case RunState::Stopping:
        control.run_state = SchedulerRunState::Stopping;
        break;
    case RunState::Ended:
        control.run_state = SchedulerRunState::Ended;
        break;
    }

    switch (snapshot.pipeline_phase) {
    case PipelinePhase::Idle:
        control.pipeline_phase = SchedulerPipelinePhase::Idle;
        break;
    case PipelinePhase::Normal:
        control.pipeline_phase = SchedulerPipelinePhase::Normal;
        break;
    case PipelinePhase::Seeking:
        control.pipeline_phase = SchedulerPipelinePhase::Seeking;
        break;
    case PipelinePhase::Draining:
        control.pipeline_phase = SchedulerPipelinePhase::Draining;
        break;
    case PipelinePhase::Flushing:
        control.pipeline_phase = SchedulerPipelinePhase::Flushing;
        break;
    }

    if (snapshot.pending_seek && snapshot.pending_seek_serial != kInvalidTimelineSerial) {
        control.accepted_timeline_serial = snapshot.pending_seek_serial;
    } else {
        control.accepted_timeline_serial = snapshot.timeline_serial;
    }
    control.clock_source = clock_.getSource();
    switch (control.clock_source) {
    case ClockSource::Audio:
        control.clock_policy = SchedulerClockPolicy::AudioMaster;
        break;
    case ClockSource::Video:
        control.clock_policy = SchedulerClockPolicy::VideoMaster;
        break;
    case ClockSource::System:
        control.clock_policy = SchedulerClockPolicy::SystemMonotonic;
        break;
    default:
        control.clock_policy = SchedulerClockPolicy::UseClockSource;
        break;
    }
    control.audio_output_initialized = audio_player_ && audio_player_->isInitialized();
    control.audio_buffered_seconds =
        (audio_player_ && control.audio_output_initialized) ? std::max(0.0, audio_player_->getBufferedSeconds()) : 0.0;
    if (control.clock_policy == SchedulerClockPolicy::AudioMaster) {
        control.audio_master_policy = snapshot.run_state == RunState::Starting
                                          ? SchedulerAudioMasterPolicy::SoftWhenAudioReady
                                          : SchedulerAudioMasterPolicy::RequireBufferedAudio;
    } else {
        control.audio_master_policy = SchedulerAudioMasterPolicy::Disabled;
    }
    control.audio_master_sync_active =
        control.audio_master_policy != SchedulerAudioMasterPolicy::Disabled && control.audio_output_initialized;
    if (snapshot.run_state == RunState::Ended) {
        control.ended_policy = snapshot.ended_reason == EndedReason::Eof
                                   ? SchedulerEndedPolicy::HoldLastFrameNoClockSync
                                   : SchedulerEndedPolicy::HoldLastFrame;
    } else {
        control.ended_policy = SchedulerEndedPolicy::StopOutput;
    }
    return control;
}

bool PlayerCore::transitionSessionState(SessionState next, const char* reason) {
    const auto state_name = [](SessionState state) {
        switch (state) {
        case SessionState::Closed:
            return "Closed";
        case SessionState::Opening:
            return "Opening";
        case SessionState::Ready:
            return "Ready";
        case SessionState::Closing:
            return "Closing";
        case SessionState::Failed:
            return "Failed";
        default:
            return "Unknown";
        }
    };
    const auto can_transition = [](SessionState from, SessionState to) {
        if (from == to) {
            return true;
        }
        switch (from) {
        case SessionState::Closed:
            return to == SessionState::Opening;
        case SessionState::Opening:
            return to == SessionState::Ready || to == SessionState::Closing || to == SessionState::Failed;
        case SessionState::Ready:
            return to == SessionState::Closing || to == SessionState::Failed;
        case SessionState::Closing:
            return to == SessionState::Closed || to == SessionState::Failed;
        case SessionState::Failed:
            return to == SessionState::Closing || to == SessionState::Opening || to == SessionState::Closed;
        default:
            return false;
        }
    };

    SessionState previous = SessionState::Closed;
    {
        std::lock_guard<std::mutex> lock(core_state_mutex_);
        previous = core_state_.session_state;
        if (previous == next) {
            return false;
        }
        if (!can_transition(previous, next)) {
            counters_.illegal_session_transitions.fetch_add(1);
            LOG_WARNING("PlayerCore illegal session transition: " << state_name(previous)
                        << " -> " << state_name(next)
                        << " reason=" << (reason ? reason : "unspecified"));
            return false;
        }
        core_state_.session_state = next;
    }

    LOG_INFO("PlayerCore session_state: " << state_name(previous)
             << " -> " << state_name(next)
             << " reason=" << (reason ? reason : "unspecified"));
    return true;
}

bool PlayerCore::transitionRunState(RunState next, const char* reason) {
    const auto state_name = [](RunState state) {
        switch (state) {
        case RunState::Stopped:
            return "Stopped";
        case RunState::Starting:
            return "Starting";
        case RunState::Running:
            return "Running";
        case RunState::Pausing:
            return "Pausing";
        case RunState::Paused:
            return "Paused";
        case RunState::Stopping:
            return "Stopping";
        case RunState::Ended:
            return "Ended";
        default:
            return "Unknown";
        }
    };
    const auto can_transition = [](RunState from, RunState to) {
        if (from == to) {
            return true;
        }
        switch (from) {
        case RunState::Stopped:
            return to == RunState::Starting || to == RunState::Stopping;
        case RunState::Starting:
            return to == RunState::Running || to == RunState::Stopping || to == RunState::Stopped;
        case RunState::Running:
            return to == RunState::Pausing || to == RunState::Stopping || to == RunState::Ended;
        case RunState::Pausing:
            return to == RunState::Paused || to == RunState::Running || to == RunState::Stopping;
        case RunState::Paused:
            return to == RunState::Running || to == RunState::Stopping || to == RunState::Ended;
        case RunState::Stopping:
            return to == RunState::Stopped;
        case RunState::Ended:
            return to == RunState::Starting || to == RunState::Stopping || to == RunState::Stopped;
        default:
            return false;
        }
    };

    RunState previous = RunState::Stopped;
    {
        std::lock_guard<std::mutex> lock(core_state_mutex_);
        previous = core_state_.run_state;
        if (previous == next) {
            return false;
        }
        if (!can_transition(previous, next)) {
            counters_.illegal_run_transitions.fetch_add(1);
            LOG_WARNING("PlayerCore illegal run transition: " << state_name(previous)
                        << " -> " << state_name(next)
                        << " reason=" << (reason ? reason : "unspecified"));
            return false;
        }
        core_state_.run_state = next;
    }

    LOG_INFO("PlayerCore run_state: " << state_name(previous)
             << " -> " << state_name(next)
             << " reason=" << (reason ? reason : "unspecified"));
    return true;
}

bool PlayerCore::transitionPipelinePhase(PipelinePhase next, const char* reason) {
    const auto phase_name = [](PipelinePhase phase) {
        switch (phase) {
        case PipelinePhase::Idle:
            return "Idle";
        case PipelinePhase::Normal:
            return "Normal";
        case PipelinePhase::Seeking:
            return "Seeking";
        case PipelinePhase::Draining:
            return "Draining";
        case PipelinePhase::Flushing:
            return "Flushing";
        default:
            return "Unknown";
        }
    };
    const auto can_transition = [](PipelinePhase from, PipelinePhase to) {
        if (from == to) {
            return true;
        }
        switch (from) {
        case PipelinePhase::Idle:
            return to == PipelinePhase::Normal || to == PipelinePhase::Seeking || to == PipelinePhase::Flushing;
        case PipelinePhase::Normal:
            return to == PipelinePhase::Idle || to == PipelinePhase::Seeking || to == PipelinePhase::Draining ||
                   to == PipelinePhase::Flushing;
        case PipelinePhase::Seeking:
            return to == PipelinePhase::Idle || to == PipelinePhase::Normal || to == PipelinePhase::Flushing;
        case PipelinePhase::Draining:
            return to == PipelinePhase::Idle || to == PipelinePhase::Normal ||
                   to == PipelinePhase::Seeking || to == PipelinePhase::Flushing;
        case PipelinePhase::Flushing:
            return to == PipelinePhase::Idle || to == PipelinePhase::Normal || to == PipelinePhase::Seeking;
        default:
            return false;
        }
    };

    PipelinePhase previous = PipelinePhase::Idle;
    {
        std::lock_guard<std::mutex> lock(core_state_mutex_);
        previous = core_state_.pipeline_phase;
        if (previous == next) {
            return false;
        }
        if (!can_transition(previous, next)) {
            counters_.illegal_pipeline_transitions.fetch_add(1);
            LOG_WARNING("PlayerCore illegal pipeline transition: " << phase_name(previous)
                        << " -> " << phase_name(next)
                        << " reason=" << (reason ? reason : "unspecified"));
            return false;
        }
        core_state_.pipeline_phase = next;
    }

    LOG_INFO("PlayerCore pipeline_phase: " << phase_name(previous)
             << " -> " << phase_name(next)
             << " reason=" << (reason ? reason : "unspecified"));
    return true;
}

TimelineSerial PlayerCore::allocateNextTimelineSerial(const char* reason) {
    const TimelineSerial serial = next_timeline_serial_.fetch_add(1);
    LOG_INFO("PlayerCore timeline_serial allocated: " << serial
             << " reason=" << (reason ? reason : "unspecified"));
    return serial;
}

void PlayerCore::activateTimelineSerial(TimelineSerial serial, const char* reason) {
    TimelineSerial previous = kInvalidTimelineSerial;
    TimelineSerial previous_pending = kInvalidTimelineSerial;
    {
        std::lock_guard<std::mutex> lock(core_state_mutex_);
        previous = core_state_.timeline_serial;
        previous_pending = core_state_.pending_seek_serial;
        if (previous == serial && previous_pending != serial) {
            return;
        }
        core_state_.timeline_serial = serial;
        if (core_state_.pending_seek_serial == serial) {
            core_state_.pending_seek_serial = kInvalidTimelineSerial;
            core_state_.pending_seek = false;
        }
    }

    audio_output_serial_.store(kInvalidTimelineSerial);
    LOG_INFO("PlayerCore timeline_serial: " << previous
             << " -> " << serial
             << " reason=" << (reason ? reason : "unspecified")
             << " pending_seek_serial_before=" << previous_pending);
}

void PlayerCore::setPendingSeekSerial(TimelineSerial serial, const char* reason) {
    TimelineSerial previous = kInvalidTimelineSerial;
    bool pending_seek = false;
    {
        std::lock_guard<std::mutex> lock(core_state_mutex_);
        previous = core_state_.pending_seek_serial;
        pending_seek = serial != kInvalidTimelineSerial;
        if (previous == serial && core_state_.pending_seek == pending_seek) {
            return;
        }
        core_state_.pending_seek_serial = serial;
        core_state_.pending_seek = pending_seek;
    }

    LOG_INFO("PlayerCore pending_seek_serial: " << previous
             << " -> " << serial
             << " reason=" << (reason ? reason : "unspecified"));
}

void PlayerCore::clearPendingSeekSerial(const char* reason) {
    setPendingSeekSerial(kInvalidTimelineSerial, reason);
}

TimelineSerial PlayerCore::currentTimelineSerial() const {
    return getCoreStateSnapshot().timeline_serial;
}

TimelineSerial PlayerCore::acceptedTimelineSerial() const {
    const CoreStateSnapshot snapshot = getCoreStateSnapshot();
    if (snapshot.pending_seek && snapshot.pending_seek_serial != kInvalidTimelineSerial) {
        return snapshot.pending_seek_serial;
    }
    return snapshot.timeline_serial;
}

bool PlayerCore::isCurrentTimelineSerial(TimelineSerial serial) const {
    return serial != kInvalidTimelineSerial && serial == currentTimelineSerial();
}

bool PlayerCore::isAcceptedTimelineSerial(TimelineSerial serial) const {
    const TimelineSerial accepted = acceptedTimelineSerial();
    return serial != kInvalidTimelineSerial && accepted != kInvalidTimelineSerial && serial == accepted;
}

void PlayerCore::setEofReached(bool eof_reached, const char* reason) {
    bool previous = false;
    {
        std::lock_guard<std::mutex> lock(core_state_mutex_);
        previous = core_state_.eof_reached;
        if (previous == eof_reached) {
            return;
        }
        core_state_.eof_reached = eof_reached;
    }

    LOG_INFO("PlayerCore eof_reached: " << (previous ? "true" : "false")
             << " -> " << (eof_reached ? "true" : "false")
             << " reason=" << (reason ? reason : "unspecified"));
}

void PlayerCore::setDeferredStopPending(bool deferred_stop_pending, const char* reason) {
    bool previous = false;
    {
        std::lock_guard<std::mutex> lock(core_state_mutex_);
        previous = core_state_.deferred_stop_pending;
        if (previous == deferred_stop_pending) {
            return;
        }
        core_state_.deferred_stop_pending = deferred_stop_pending;
    }

    LOG_INFO("PlayerCore deferred_stop_pending: " << (previous ? "true" : "false")
             << " -> " << (deferred_stop_pending ? "true" : "false")
             << " reason=" << (reason ? reason : "unspecified"));
}

void PlayerCore::setEndedReason(EndedReason ended_reason, const char* reason) {
    EndedReason previous = EndedReason::None;
    {
        std::lock_guard<std::mutex> lock(core_state_mutex_);
        previous = core_state_.ended_reason;
        if (previous == ended_reason) {
            return;
        }
        core_state_.ended_reason = ended_reason;
    }

    LOG_INFO("PlayerCore ended_reason: " << endedReasonName(previous)
             << " -> " << endedReasonName(ended_reason)
             << " reason=" << (reason ? reason : "unspecified"));
}

bool PlayerCore::consumeDeferredStopPending(const char* reason) {
    {
        std::lock_guard<std::mutex> lock(core_state_mutex_);
        if (!core_state_.deferred_stop_pending) {
            return false;
        }
        core_state_.deferred_stop_pending = false;
    }

    LOG_INFO("PlayerCore deferred_stop_pending: true -> false"
             << " reason=" << (reason ? reason : "unspecified"));
    return true;
}

void PlayerCore::armDeferredFailSession(ErrorCode code, const char* message, const char* reason) {
    bool armed = false;
    {
        std::lock_guard<std::mutex> lock(deferred_fail_session_mutex_);
        if (!deferred_fail_session_.pending) {
            deferred_fail_session_.pending = true;
            deferred_fail_session_.code = code;
            deferred_fail_session_.message = message ? message : "runtime failure";
            deferred_fail_session_.reason = reason ? reason : "unspecified";
            armed = true;
        }
    }

    if (armed) {
        LOG_INFO("PlayerCore deferred fail-session armed"
                 << " reason=" << (reason ? reason : "unspecified")
                 << " code=" << static_cast<int>(code)
                 << " message=" << (message ? message : "runtime failure"));
    }
}

bool PlayerCore::consumeDeferredFailSession(ErrorCode& code, std::string& message, std::string& reason) {
    {
        std::lock_guard<std::mutex> lock(deferred_fail_session_mutex_);
        if (!deferred_fail_session_.pending) {
            return false;
        }

        code = deferred_fail_session_.code;
        message = deferred_fail_session_.message;
        reason = deferred_fail_session_.reason;
        deferred_fail_session_.pending = false;
        deferred_fail_session_.code = ErrorCode::None;
        deferred_fail_session_.message.clear();
        deferred_fail_session_.reason = "unspecified";
    }

    LOG_INFO("PlayerCore deferred fail-session consumed"
             << " reason=" << reason
             << " code=" << static_cast<int>(code)
             << " message=" << message);
    return true;
}

void PlayerCore::clearDeferredFailSession(const char* reason) {
    bool cleared = false;
    {
        std::lock_guard<std::mutex> lock(deferred_fail_session_mutex_);
        if (!deferred_fail_session_.pending) {
            return;
        }

        deferred_fail_session_.pending = false;
        deferred_fail_session_.code = ErrorCode::None;
        deferred_fail_session_.message.clear();
        deferred_fail_session_.reason = "unspecified";
        cleared = true;
    }

    if (cleared) {
        LOG_INFO("PlayerCore deferred fail-session cleared"
                 << " reason=" << (reason ? reason : "unspecified"));
    }
}

void PlayerCore::publishPlaybackStateFromInternalState(const char* reason) {
    const auto playback_state_name = [](PlaybackState state) {
        switch (state) {
        case PlaybackState::Stopped:
            return "Stopped";
        case PlaybackState::Playing:
            return "Playing";
        case PlaybackState::Paused:
            return "Paused";
        default:
            return "Unknown";
        }
    };
    const auto session_state_name = [](SessionState state) {
        switch (state) {
        case SessionState::Closed:
            return "Closed";
        case SessionState::Opening:
            return "Opening";
        case SessionState::Ready:
            return "Ready";
        case SessionState::Closing:
            return "Closing";
        case SessionState::Failed:
            return "Failed";
        default:
            return "Unknown";
        }
    };
    const auto run_state_name = [](RunState state) {
        switch (state) {
        case RunState::Stopped:
            return "Stopped";
        case RunState::Starting:
            return "Starting";
        case RunState::Running:
            return "Running";
        case RunState::Pausing:
            return "Pausing";
        case RunState::Paused:
            return "Paused";
        case RunState::Stopping:
            return "Stopping";
        case RunState::Ended:
            return "Ended";
        default:
            return "Unknown";
        }
    };
    const auto pipeline_phase_name = [](PipelinePhase phase) {
        switch (phase) {
        case PipelinePhase::Idle:
            return "Idle";
        case PipelinePhase::Normal:
            return "Normal";
        case PipelinePhase::Seeking:
            return "Seeking";
        case PipelinePhase::Draining:
            return "Draining";
        case PipelinePhase::Flushing:
            return "Flushing";
        default:
            return "Unknown";
        }
    };
    const auto map_playback_state = [](const CoreStateSnapshot& snapshot) {
        if (snapshot.session_state != SessionState::Ready) {
            return PlaybackState::Stopped;
        }
        switch (snapshot.run_state) {
        case RunState::Starting:
        case RunState::Running:
            return PlaybackState::Playing;
        case RunState::Pausing:
        case RunState::Paused:
            return PlaybackState::Paused;
        case RunState::Stopped:
        case RunState::Stopping:
        case RunState::Ended:
        default:
            return PlaybackState::Stopped;
        }
    };

    const CoreStateSnapshot snapshot = getCoreStateSnapshot();
    const PlaybackState next = map_playback_state(snapshot);
    const PlaybackState previous = state_.exchange(next);
    if (previous == next) {
        return;
    }

    LOG_INFO("PlayerCore playback_state: " << playback_state_name(previous)
             << " -> " << playback_state_name(next)
             << " reason=" << (reason ? reason : "unspecified")
             << " session=" << session_state_name(snapshot.session_state)
             << " run=" << run_state_name(snapshot.run_state)
             << " pipeline=" << pipeline_phase_name(snapshot.pipeline_phase)
             << " eof=" << (snapshot.eof_reached ? "true" : "false")
             << " pending_seek=" << (snapshot.pending_seek ? "true" : "false")
             << " deferred_stop=" << (snapshot.deferred_stop_pending ? "true" : "false")
             << " ended_reason=" << endedReasonName(snapshot.ended_reason)
             << " timeline=" << snapshot.timeline_serial
             << " pending_seek_serial=" << snapshot.pending_seek_serial);
    emitStateChanged(next);
}

}  // namespace vp::core
