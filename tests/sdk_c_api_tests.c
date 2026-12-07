#include "mvp_sdk/mvp_player.h"

#include <stdio.h>
#include <string.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static int g_failures = 0;

#define EXPECT(cond, what)                                              \
    do {                                                                \
        if (!(cond)) {                                                  \
            fprintf(stderr, "[SDK C API test][FAIL] %s (line %d)\n", what, __LINE__); \
            ++g_failures;                                               \
        }                                                               \
    } while (0)

static void pump_for(mvp_player* player, DWORD ms) {
    const ULONGLONG deadline = GetTickCount64() + ms;
    do {
        mvp_player_pump_events(player);
        Sleep(10);
    } while (GetTickCount64() < deadline);
}

struct thread_probe {
    mvp_player* player;
    int rc;
};

static DWORD WINAPI call_from_other_thread(LPVOID arg) {
    struct thread_probe* probe = (struct thread_probe*)arg;
    probe->rc = mvp_player_play(probe->player);
    return 0;
}

static void test_version_and_arguments(void) {
    uint32_t version = 0;
    EXPECT(mvp_get_abi_version(&version) == MVP_OK && version == MVP_ABI_VERSION, "abi version");
    EXPECT(mvp_get_abi_version(NULL) == MVP_ERR_INVALID_ARGUMENT, "null version pointer");
    EXPECT(mvp_player_create(NULL) == MVP_ERR_INVALID_ARGUMENT, "null create pointer");
    EXPECT(mvp_player_play(NULL) == MVP_ERR_INVALID_ARGUMENT, "null handle");
    EXPECT(mvp_player_destroy(NULL) == MVP_ERR_INVALID_ARGUMENT, "null destroy pointer");
}

static void test_not_open_and_wrong_thread(void) {
    mvp_player* player = NULL;
    const char* message = NULL;
    int32_t state = -1;
    struct thread_probe probe;
    HANDLE thread;

    EXPECT(mvp_player_create(&player) == MVP_OK && player != NULL, "create");
    EXPECT(mvp_player_get_state(player, &state) == MVP_OK && state == MVP_STATE_IDLE, "initial state idle");
    EXPECT(mvp_player_play(player) == MVP_ERR_NOT_OPEN, "play before open");
    EXPECT(mvp_player_last_error(player, &message) == MVP_OK && message && message[0] != '\0', "last_error after NOT_OPEN");
    EXPECT(mvp_player_get_state(player, NULL) == MVP_ERR_INVALID_ARGUMENT, "null state pointer");
    EXPECT(mvp_player_open(player, "") == MVP_ERR_INVALID_ARGUMENT, "empty path");

    probe.player = player;
    probe.rc = 0;
    thread = CreateThread(NULL, 0, call_from_other_thread, &probe, 0, NULL);
    EXPECT(thread != NULL, "create probe thread");
    if (thread) {
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
    EXPECT(probe.rc == MVP_ERR_WRONG_THREAD, "call from other thread");

    EXPECT(mvp_player_destroy(&player) == MVP_OK && player == NULL, "destroy unopened handle");
}

static void test_open_failure(const char* missing) {
    mvp_player* player = NULL;
    const char* message = NULL;
    int32_t state = -1;

    EXPECT(mvp_player_create(&player) == MVP_OK, "create");
    EXPECT(mvp_player_open(player, missing) == MVP_ERR_OPEN_FAILED, "open missing file");
    EXPECT(mvp_player_last_error(player, &message) == MVP_OK && message && strstr(message, "mvp_player_open") != NULL,
           "last_error after open failure");
    EXPECT(mvp_player_get_state(player, &state) == MVP_OK && state == MVP_STATE_FAILED, "state failed after open failure");
    EXPECT(mvp_player_destroy(&player) == MVP_OK, "destroy after open failure");
}

static void test_playback_flow(const char* media) {
    mvp_player* player = NULL;
    const char* message = NULL;
    int32_t state = -1;

    EXPECT(mvp_player_create(&player) == MVP_OK, "create");
    EXPECT(mvp_player_open(player, media) == MVP_OK, "open media");
    EXPECT(mvp_player_get_state(player, &state) == MVP_OK && state == MVP_STATE_OPENED, "state opened");
    EXPECT(mvp_player_play(player) == MVP_OK, "play");
    pump_for(player, 300);
    EXPECT(mvp_player_get_state(player, &state) == MVP_OK && state == MVP_STATE_PLAYING, "state playing");
    EXPECT(mvp_player_seek(player, -1.0) == MVP_ERR_INVALID_ARGUMENT, "negative seek");
    EXPECT(mvp_player_seek(player, 5.0) == MVP_OK, "seek");
    pump_for(player, 200);
    EXPECT(mvp_player_pause(player) == MVP_OK, "pause");
    pump_for(player, 100);
    EXPECT(mvp_player_get_state(player, &state) == MVP_OK && state == MVP_STATE_PAUSED, "state paused");
    EXPECT(mvp_player_stop(player) == MVP_OK, "stop");
    pump_for(player, 100);
    EXPECT(mvp_player_get_state(player, &state) == MVP_OK && state == MVP_STATE_STOPPED, "state stopped");

    EXPECT(mvp_player_destroy(&player) == MVP_ERR_INVALID_STATE && player != NULL, "destroy while open is rejected");
    EXPECT(mvp_player_last_error(player, &message) == MVP_OK && message && message[0] != '\0', "last_error after rejected destroy");

    EXPECT(mvp_player_close(player) == MVP_OK, "close");
    EXPECT(mvp_player_get_state(player, &state) == MVP_OK && state == MVP_STATE_IDLE, "state idle after close");
    EXPECT(mvp_player_destroy(&player) == MVP_OK && player == NULL, "destroy after close");
}

int main(int argc, char** argv) {
    char missing[1024];
    if (argc < 2) {
        fprintf(stderr, "usage: mvp_sdk_c_api_tests <media file>\n");
        return 2;
    }
    snprintf(missing, sizeof(missing), "%s.missing", argv[1]);

    test_version_and_arguments();
    test_not_open_and_wrong_thread();
    test_open_failure(missing);
    test_playback_flow(argv[1]);

    if (g_failures != 0) {
        fprintf(stderr, "[SDK C API test][FAIL] failures=%d\n", g_failures);
        return 1;
    }
    printf("[SDK C API test][PASS] all checks passed\n");
    return 0;
}
