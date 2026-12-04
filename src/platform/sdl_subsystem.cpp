#include "platform/sdl_subsystem.h"

#include <utility>

namespace vp::platform {

SdlSubsystemGuard::SdlSubsystemGuard(Uint32 flags) {
    if (flags == 0) {
        ok_ = true;
        return;
    }
    if (SDL_InitSubSystem(flags) != 0) {
        const char* sdl_error = SDL_GetError();
        error_ = (sdl_error && sdl_error[0] != '\0') ? sdl_error : "SDL_InitSubSystem failed";
        return;
    }
    owned_ = flags;
    ok_ = true;
}

SdlSubsystemGuard::~SdlSubsystemGuard() {
    release();
}

SdlSubsystemGuard::SdlSubsystemGuard(SdlSubsystemGuard&& other) noexcept
    : owned_(std::exchange(other.owned_, 0u)),
      ok_(std::exchange(other.ok_, false)),
      error_(std::move(other.error_)) {}

SdlSubsystemGuard& SdlSubsystemGuard::operator=(SdlSubsystemGuard&& other) noexcept {
    if (this != &other) {
        release();
        owned_ = std::exchange(other.owned_, 0u);
        ok_ = std::exchange(other.ok_, false);
        error_ = std::move(other.error_);
    }
    return *this;
}

void SdlSubsystemGuard::release() noexcept {
    if (owned_ != 0) {
        SDL_QuitSubSystem(owned_);
        owned_ = 0;
    }
    ok_ = false;
}

}  // namespace vp::platform