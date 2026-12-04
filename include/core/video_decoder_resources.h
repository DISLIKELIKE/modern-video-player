#pragma once

#include <memory>

struct AVCodecContext;
struct AVBufferRef;
struct SwsContext;
struct SwrContext;

namespace vp::core {

struct AvCodecContextDeleter {
    void operator()(AVCodecContext* p) const noexcept;
};

struct AvBufferRefDeleter {
    void operator()(AVBufferRef* p) const noexcept;
};

struct SwsContextDeleter {
    void operator()(SwsContext* p) const noexcept;
};

struct SwrContextDeleter {
    void operator()(SwrContext* p) const noexcept;
};

using CodecContextPtr = std::unique_ptr<AVCodecContext, AvCodecContextDeleter>;
using BufferRefPtr = std::unique_ptr<AVBufferRef, AvBufferRefDeleter>;
using SwsContextPtr = std::unique_ptr<SwsContext, SwsContextDeleter>;
using SwrContextPtr = std::unique_ptr<SwrContext, SwrContextDeleter>;

}  // namespace vp::core