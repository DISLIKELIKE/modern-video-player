#pragma once

#include <cstdint>
#include <vector>

extern "C" {
#include <libavutil/samplefmt.h>
}

#include "core/frame.h"

struct AVFilterGraph;
struct AVFilterContext;

namespace vp::core {

// Time-stretches packed PCM with FFmpeg atempo (pitch preserved). Owned and used by a single thread.
class AudioTempo {
public:
    AudioTempo() = default;
    ~AudioTempo();
    AudioTempo(const AudioTempo&) = delete;
    AudioTempo& operator=(const AudioTempo&) = delete;

    // Appends stretched PCM to `out` (may stay empty while the filter buffers) and sets the media pts of its first sample.
    bool process(const AudioFrame& in, AVSampleFormat sample_fmt, double tempo, std::vector<uint8_t>& out, double& out_pts);

    void reset();

    bool active() const { return graph_ != nullptr; }

private:
    bool build(AVSampleFormat sample_fmt, int sample_rate, int channels, double tempo);

    AVFilterGraph* graph_{nullptr};
    AVFilterContext* source_{nullptr};
    AVFilterContext* sink_{nullptr};
    AVSampleFormat sample_fmt_{AV_SAMPLE_FMT_NONE};
    int sample_rate_{0};
    int channels_{0};
    double tempo_{1.0};
    double base_pts_{0.0};
    int64_t input_samples_{0};
    int64_t output_samples_{0};
    double failed_tempo_{0.0};
};

}  // namespace vp::core
