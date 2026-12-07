/* Threading: every call on a handle must come from the thread that created it.
 * Lifetime: call mvp_player_close() before mvp_player_destroy().
 * Strings: all paths and messages are UTF-8.
 * Errors: every function returns MVP_OK (0) on success or a negative MVP_ERR_* code.
 */
#ifndef MVP_SDK_MVP_PLAYER_H
#define MVP_SDK_MVP_PLAYER_H

#include <stdint.h>

#if defined(_WIN32)
#  if defined(MVP_SDK_BUILD)
#    define MVP_SDK_API __declspec(dllexport)
#  else
#    define MVP_SDK_API __declspec(dllimport)
#  endif
#  define MVP_SDK_CALL __cdecl
#else
#  define MVP_SDK_API __attribute__((visibility("default")))
#  define MVP_SDK_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define MVP_ABI_VERSION 1u

#define MVP_OK 0
#define MVP_ERR_INVALID_ARGUMENT (-1)
#define MVP_ERR_INVALID_STATE (-2)
#define MVP_ERR_WRONG_THREAD (-3)
#define MVP_ERR_OPEN_FAILED (-4)
#define MVP_ERR_NOT_OPEN (-5)
#define MVP_ERR_OUT_OF_MEMORY (-6)
#define MVP_ERR_INTERNAL (-100)

#define MVP_STATE_IDLE 0
#define MVP_STATE_OPENED 1
#define MVP_STATE_PLAYING 2
#define MVP_STATE_PAUSED 3
#define MVP_STATE_STOPPED 4
#define MVP_STATE_ENDED 5
#define MVP_STATE_FAILED 6

typedef struct mvp_player mvp_player;

MVP_SDK_API int MVP_SDK_CALL mvp_get_abi_version(uint32_t* out_version);

MVP_SDK_API int MVP_SDK_CALL mvp_player_create(mvp_player** out_player);
/* Sets *player to NULL on success; fails with MVP_ERR_INVALID_STATE if media is still open. */
MVP_SDK_API int MVP_SDK_CALL mvp_player_destroy(mvp_player** player);

MVP_SDK_API int MVP_SDK_CALL mvp_player_open(mvp_player* player, const char* utf8_path);
MVP_SDK_API int MVP_SDK_CALL mvp_player_play(mvp_player* player);
MVP_SDK_API int MVP_SDK_CALL mvp_player_pause(mvp_player* player);
MVP_SDK_API int MVP_SDK_CALL mvp_player_seek(mvp_player* player, double position_seconds);
MVP_SDK_API int MVP_SDK_CALL mvp_player_stop(mvp_player* player);
MVP_SDK_API int MVP_SDK_CALL mvp_player_close(mvp_player* player);

/* Processes window/input events; the host must call this regularly while media is open. */
MVP_SDK_API int MVP_SDK_CALL mvp_player_pump_events(mvp_player* player);

/* *out_state receives one of MVP_STATE_*. */
MVP_SDK_API int MVP_SDK_CALL mvp_player_get_state(mvp_player* player, int32_t* out_state);

/* *out_message is owned by the DLL and stays valid until the next call on this handle; never NULL on success. */
MVP_SDK_API int MVP_SDK_CALL mvp_player_last_error(mvp_player* player, const char** out_message);

#ifdef __cplusplus
}
#endif

#endif /* MVP_SDK_MVP_PLAYER_H */
