#pragma once

#include <string>

#if __has_include(<SDL2/SDL.h>)
#include <SDL2/SDL.h>
#elif __has_include(<SDL.h>)
#include <SDL.h>
#else
#error "SDL2 headers not found"
#endif

namespace vp::platform {

// Holds one SDL reference count for the requested subsystems; released on destruction or reassignment.
class SdlSubsystemGuard {
public:
    SdlSubsystemGuard() = default;
    explicit SdlSubsystemGuard(Uint32 flags);
    ~SdlSubsystemGuard();
    SdlSubsystemGuard(SdlSubsystemGuard&& other) noexcept;
    SdlSubsystemGuard& operator=(SdlSubsystemGuard&& other) noexcept;
    SdlSubsystemGuard(const SdlSubsystemGuard&) = delete;
    SdlSubsystemGuard& operator=(const SdlSubsystemGuard&) = delete;

    bool ok() const { return ok_; }
    const char* lastError() const { return error_.c_str(); }

private:
    void release() noexcept;

    Uint32 owned_{0};
    bool ok_{false};
    std::string error_;
};

}  // namespace vp::platform