#include "core/video_decoder_resources.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/buffer.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

namespace vp::core {

void AvCodecContextDeleter::operator()(AVCodecContext* p) const noexcept {
    avcodec_free_context(&p);
}

void AvBufferRefDeleter::operator()(AVBufferRef* p) const noexcept {
    av_buffer_unref(&p);
}

void SwsContextDeleter::operator()(SwsContext* p) const noexcept {
    sws_freeContext(p);
}

void SwrContextDeleter::operator()(SwrContext* p) const noexcept {
    swr_free(&p);
}

}  // namespace vp::core