#include "mvp_sdk/mvp_player.h"

#include <exception>
#include <memory>
#include <new>
#include <string>
#include <thread>

#include "logger.h"
#include "video_player.h"

struct mvp_player {
    std::unique_ptr<vp::VideoPlayer> player;
    std::thread::id owner;
    std::string last_error;
    bool opened{false};
    bool stopped{false};
};

namespace {

int fail(mvp_player* handle, int code, const std::string& message) {
    if (handle) {
        handle->last_error = message;
    }
    LOG_WARNING("[SDK][调用失败] 错误码=" << code << "；原因=" << message);
    return code;
}

// 校验句柄与调用线程；通过时清空上一次错误。
int enter(mvp_player* handle, const char* api) {
    if (!handle || !handle->player) {
        return MVP_ERR_INVALID_ARGUMENT;
    }
    if (handle->owner != std::this_thread::get_id()) {
        return fail(handle, MVP_ERR_WRONG_THREAD, std::string(api) + ": called from a thread other than the creator");
    }
    handle->last_error.clear();
    return MVP_OK;
}

template <typename Fn>
int guarded(mvp_player* handle, const char* api, Fn&& fn) {
    const int entered = enter(handle, api);
    if (entered != MVP_OK) {
        return entered;
    }
    try {
        return fn(*handle);
    } catch (const std::bad_alloc&) {
        return fail(handle, MVP_ERR_OUT_OF_MEMORY, std::string(api) + ": out of memory");
    } catch (const std::exception& ex) {
        return fail(handle, MVP_ERR_INTERNAL, std::string(api) + ": " + ex.what());
    } catch (...) {
        return fail(handle, MVP_ERR_INTERNAL, std::string(api) + ": unknown exception");
    }
}

int requireOpen(mvp_player& h, const char* api) {
    if (!h.opened) {
        return fail(&h, MVP_ERR_NOT_OPEN, std::string(api) + ": no media is open");
    }
    return MVP_OK;
}

}  // namespace

extern "C" {

MVP_SDK_API int MVP_SDK_CALL mvp_get_abi_version(uint32_t* out_version) {
    if (!out_version) {
        return MVP_ERR_INVALID_ARGUMENT;
    }
    *out_version = MVP_ABI_VERSION;
    return MVP_OK;
}

MVP_SDK_API int MVP_SDK_CALL mvp_player_create(mvp_player** out_player) {
    if (!out_player) {
        return MVP_ERR_INVALID_ARGUMENT;
    }
    *out_player = nullptr;
    try {
        auto handle = std::make_unique<mvp_player>();
        handle->player = std::make_unique<vp::VideoPlayer>();
        handle->owner = std::this_thread::get_id();
        *out_player = handle.release();
        LOG_INFO("[SDK][创建] 播放器句柄已创建；结果=成功");
        return MVP_OK;
    } catch (const std::bad_alloc&) {
        return MVP_ERR_OUT_OF_MEMORY;
    } catch (...) {
        return MVP_ERR_INTERNAL;
    }
}

MVP_SDK_API int MVP_SDK_CALL mvp_player_destroy(mvp_player** player) {
    if (!player || !*player) {
        return MVP_ERR_INVALID_ARGUMENT;
    }
    const int rc = guarded(*player, "mvp_player_destroy", [](mvp_player& h) {
        if (h.opened) {
            return fail(&h, MVP_ERR_INVALID_STATE, "mvp_player_destroy: media is still open; call mvp_player_close first");
        }
        h.player->shutdownControl();
        h.player.reset();
        return MVP_OK;
    });
    if (rc == MVP_OK) {
        delete *player;
        *player = nullptr;
        LOG_INFO("[SDK][销毁] 播放器句柄已销毁；结果=成功");
    }
    return rc;
}

MVP_SDK_API int MVP_SDK_CALL mvp_player_open(mvp_player* player, const char* utf8_path) {
    return guarded(player, "mvp_player_open", [utf8_path](mvp_player& h) {
        if (!utf8_path || utf8_path[0] == '\0') {
            return fail(&h, MVP_ERR_INVALID_ARGUMENT, "mvp_player_open: path is empty");
        }
        h.opened = false;
        h.stopped = false;
        if (!h.player->open(utf8_path)) {
            const std::string detail = h.player->lastErrorMessage();
            return fail(&h, MVP_ERR_OPEN_FAILED,
                        "mvp_player_open: " + (detail.empty() ? std::string("failed to open media") : detail));
        }
        h.opened = true;
        LOG_INFO("[SDK][打开] 媒体已打开；结果=成功");
        return MVP_OK;
    });
}

MVP_SDK_API int MVP_SDK_CALL mvp_player_play(mvp_player* player) {
    return guarded(player, "mvp_player_play", [](mvp_player& h) {
        const int rc = requireOpen(h, "mvp_player_play");
        if (rc != MVP_OK) {
            return rc;
        }
        h.player->play();
        h.stopped = false;
        return MVP_OK;
    });
}

MVP_SDK_API int MVP_SDK_CALL mvp_player_pause(mvp_player* player) {
    return guarded(player, "mvp_player_pause", [](mvp_player& h) {
        const int rc = requireOpen(h, "mvp_player_pause");
        if (rc != MVP_OK) {
            return rc;
        }
        h.player->pause();
        return MVP_OK;
    });
}

MVP_SDK_API int MVP_SDK_CALL mvp_player_seek(mvp_player* player, double position_seconds) {
    return guarded(player, "mvp_player_seek", [position_seconds](mvp_player& h) {
        const int rc = requireOpen(h, "mvp_player_seek");
        if (rc != MVP_OK) {
            return rc;
        }
        if (!(position_seconds >= 0.0)) {
            return fail(&h, MVP_ERR_INVALID_ARGUMENT, "mvp_player_seek: position must be a non-negative number");
        }
        h.player->seek(position_seconds);
        return MVP_OK;
    });
}

MVP_SDK_API int MVP_SDK_CALL mvp_player_stop(mvp_player* player) {
    return guarded(player, "mvp_player_stop", [](mvp_player& h) {
        const int rc = requireOpen(h, "mvp_player_stop");
        if (rc != MVP_OK) {
            return rc;
        }
        h.player->stop();
        h.stopped = true;
        return MVP_OK;
    });
}

MVP_SDK_API int MVP_SDK_CALL mvp_player_close(mvp_player* player) {
    return guarded(player, "mvp_player_close", [](mvp_player& h) {
        h.player->close();
        h.opened = false;
        h.stopped = false;
        LOG_INFO("[SDK][关闭] 媒体已关闭；结果=成功");
        return MVP_OK;
    });
}

MVP_SDK_API int MVP_SDK_CALL mvp_player_pump_events(mvp_player* player) {
    return guarded(player, "mvp_player_pump_events", [](mvp_player& h) {
        h.player->pumpEvents();
        return MVP_OK;
    });
}

MVP_SDK_API int MVP_SDK_CALL mvp_player_get_state(mvp_player* player, int32_t* out_state) {
    return guarded(player, "mvp_player_get_state", [out_state](mvp_player& h) {
        if (!out_state) {
            return fail(&h, MVP_ERR_INVALID_ARGUMENT, "mvp_player_get_state: out_state is null");
        }
        int32_t state = MVP_STATE_IDLE;
        if (h.player->hasFailed()) {
            state = MVP_STATE_FAILED;
        } else if (!h.opened) {
            state = MVP_STATE_IDLE;
        } else if (h.player->hasEnded()) {
            state = MVP_STATE_ENDED;
        } else if (h.player->isPlaying()) {
            state = MVP_STATE_PLAYING;
        } else if (h.player->isPaused()) {
            state = MVP_STATE_PAUSED;
        } else if (h.stopped) {
            state = MVP_STATE_STOPPED;
        } else {
            state = MVP_STATE_OPENED;
        }
        *out_state = state;
        return MVP_OK;
    });
}

MVP_SDK_API int MVP_SDK_CALL mvp_player_last_error(mvp_player* player, const char** out_message) {
    if (!player || !player->player || !out_message) {
        return MVP_ERR_INVALID_ARGUMENT;
    }
    if (player->owner != std::this_thread::get_id()) {
        return MVP_ERR_WRONG_THREAD;
    }
    // 不经 enter()，否则会清掉要返回的错误。
    *out_message = player->last_error.c_str();
    return MVP_OK;
}

}  // extern "C"
