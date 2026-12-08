#pragma once

// Shared by the player_core*.cpp translation units only; not a public interface.
#include "core/player_core.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <sstream>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

extern "C" {
#include <libavutil/hwcontext.h>
#include <libavutil/error.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <libswresample/version.h>
#include <libswscale/swscale.h>
}

#if defined(_WIN32)
#include <d3d11.h>
#include <libavutil/hwcontext_d3d11va.h>
#endif

#include "audio_player.h"
#include "core/audio_tempo.h"
#include "decoder/decoder_factory.h"
#include "filters/builtin_filters.h"
#include "logger.h"
#include "platform/env.h"
#include "platform/hw_device_factory.h"
#include "render/renderer_factory.h"
#include "media/ffmpeg_channel_layout_compat.h"
#include "subtitle/embedded_subtitle_loader.h"
#include "subtitle/subtitle_font_registry.h"
#include "subtitle/subtitle_timeline.h"

namespace vp::core::detail {

constexpr int kPacketQueueSize = 256;
constexpr double kMaxAudioBufferedSeconds = 0.35;
constexpr double kMaxMediaDelaySeconds = 5.0;
constexpr size_t kMinAudioFrameQueueCapacity = 32;
constexpr size_t kMaxAudioFrameQueueCapacity = 48;
constexpr int kVideoSendPacketRetNotSet = std::numeric_limits<int>::min();

inline int64_t nowSteadyMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

template <typename T>
inline T clampValue(T value, T min_value, T max_value) {
    return std::max(min_value, std::min(max_value, value));
}

inline size_t selectAudioFrameQueueCapacity(const MediaInfo& info) {
    const double sample_rate = info.sample_rate > 0 ? static_cast<double>(info.sample_rate) : 48000.0;
    double target_buffer_seconds = 0.72;
    if (info.channels >= 6) {
        target_buffer_seconds += 0.10;
    }
    if (info.fps >= 50.0) {
        target_buffer_seconds += 0.05;
    }

    const double estimated_frames_per_second = sample_rate / 1024.0;
    const size_t requested = static_cast<size_t>(std::ceil(estimated_frames_per_second * target_buffer_seconds));
    return clampValue<size_t>(requested, kMinAudioFrameQueueCapacity, kMaxAudioFrameQueueCapacity);
}

inline AVSampleFormat toAvSampleFormat(SDL_AudioFormat fmt) {
    switch (fmt) {
    case AUDIO_U8:
        return AV_SAMPLE_FMT_U8;
    case AUDIO_S16LSB:
    case AUDIO_S16MSB:
        return AV_SAMPLE_FMT_S16;
    case AUDIO_S32LSB:
    case AUDIO_S32MSB:
        return AV_SAMPLE_FMT_S32;
    case AUDIO_F32LSB:
    case AUDIO_F32MSB:
        return AV_SAMPLE_FMT_FLT;
    default:
        return AV_SAMPLE_FMT_NONE;
    }
}

inline const char* clockSourceName(ClockSource source) {
    switch (source) {
    case ClockSource::Audio:
        return "Audio";
    case ClockSource::Video:
        return "Video";
    case ClockSource::System:
        return "System";
    default:
        return "Unknown";
    }
}

inline const char* endedReasonName(EndedReason reason) {
    switch (reason) {
    case EndedReason::None:
        return "None";
    case EndedReason::Eof:
        return "Eof";
    default:
        return "Unknown";
    }
}
inline const char* schedulerClockPolicyName(SchedulerClockPolicy policy) {
    switch (policy) {
    case SchedulerClockPolicy::UseClockSource:
        return "UseClockSource";
    case SchedulerClockPolicy::AudioMaster:
        return "AudioMaster";
    case SchedulerClockPolicy::VideoMaster:
        return "VideoMaster";
    case SchedulerClockPolicy::SystemMonotonic:
        return "SystemMonotonic";
    default:
        return "Unknown";
    }
}
inline const char* schedulerAudioMasterPolicyName(SchedulerAudioMasterPolicy policy) {
    switch (policy) {
    case SchedulerAudioMasterPolicy::Disabled:
        return "Disabled";
    case SchedulerAudioMasterPolicy::SoftWhenAudioReady:
        return "SoftWhenAudioReady";
    case SchedulerAudioMasterPolicy::RequireBufferedAudio:
        return "RequireBufferedAudio";
    default:
        return "Unknown";
    }
}
inline const char* schedulerEndedPolicyName(SchedulerEndedPolicy policy) {
    switch (policy) {
    case SchedulerEndedPolicy::StopOutput:
        return "StopOutput";
    case SchedulerEndedPolicy::HoldLastFrame:
        return "HoldLastFrame";
    case SchedulerEndedPolicy::HoldLastFrameNoClockSync:
        return "HoldLastFrameNoClockSync";
    default:
        return "Unknown";
    }
}

inline bool isHardwarePixelFormat(AVPixelFormat format) {
    const AVPixFmtDescriptor* desc = av_pix_fmt_desc_get(format);
    return desc && (desc->flags & AV_PIX_FMT_FLAG_HWACCEL) != 0;
}

inline std::string avErrorToString(int error_code) {
    char buffer[AV_ERROR_MAX_STRING_SIZE] = {};
    if (av_strerror(error_code, buffer, sizeof(buffer)) == 0) {
        return std::string(buffer);
    }
    return "unknown";
}

inline std::string rendererOrderToString(const std::vector<render::VideoRendererType>& order) {
    if (order.empty()) {
        return "none";
    }
    std::string result;
    for (size_t i = 0; i < order.size(); ++i) {
        if (i > 0) {
            result += " -> ";
        }
        result += render::RendererFactory::rendererName(order[i]);
    }
    return result;
}
inline const char* boolName(bool value) {
    return value ? "true" : "false";
}
inline std::string rendererSupportToString(const std::vector<platform::RendererSupport>& support_list) {
    if (support_list.empty()) {
        return "none";
    }
    std::string result;
    for (size_t i = 0; i < support_list.size(); ++i) {
        if (i > 0) {
            result += ", ";
        }
        const platform::RendererSupport& support = support_list[i];
        result += render::RendererFactory::rendererName(support.type);
        result += "(compiled=";
        result += boolName(support.compiled_in);
        result += ",runtime=";
        result += boolName(support.runtime_available);
        result += ",priority=";
        result += std::to_string(support.default_priority);
        result += ")";
    }
    return result;
}
inline std::string decoderSupportToString(const std::vector<platform::DecoderBackendSupport>& support_list) {
    if (support_list.empty()) {
        return "none";
    }
    std::string result;
    for (size_t i = 0; i < support_list.size(); ++i) {
        if (i > 0) {
            result += ", ";
        }
        const platform::DecoderBackendSupport& support = support_list[i];
        result += decoder::DecoderFactory::backendName(support.backend);
        result += "(compiled=";
        result += boolName(support.compiled_in);
        result += ",runtime=";
        result += boolName(support.runtime_available);
        result += ",hw=";
        result += boolName(support.hardware_accelerated);
        result += ",priority=";
        result += std::to_string(support.default_priority);
        result += ")";
    }
    return result;
}
inline std::string rendererAvailabilitySetToString(const std::vector<platform::RendererSupport>& support_list, bool runtime) {
    std::string result;
    bool first = true;
    for (const platform::RendererSupport& support : support_list) {
        if (!support.compiled_in) {
            continue;
        }
        if (runtime && !support.runtime_available) {
            continue;
        }
        if (!first) {
            result += ", ";
        }
        result += render::RendererFactory::rendererName(support.type);
        first = false;
    }
    return first ? "none" : result;
}
inline std::string decoderAvailabilitySetToString(const std::vector<platform::DecoderBackendSupport>& support_list, bool runtime) {
    std::string result;
    bool first = true;
    for (const platform::DecoderBackendSupport& support : support_list) {
        if (!support.compiled_in) {
            continue;
        }
        if (runtime && !support.runtime_available) {
            continue;
        }
        if (!first) {
            result += ", ";
        }
        result += decoder::DecoderFactory::backendName(support.backend);
        first = false;
    }
    return first ? "none" : result;
}

}  // namespace vp::core::detail

namespace vp::core {
using namespace detail;
}  // namespace vp::core
