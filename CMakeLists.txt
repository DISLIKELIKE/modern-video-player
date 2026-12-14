cmake_minimum_required(VERSION 3.15)
project(modern-video-player VERSION 1.1.0 LANGUAGES C CXX)
if(POLICY CMP0144)
    cmake_policy(SET CMP0144 NEW)
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(MVP_BUILD_PLAYER "Build the player and its media dependencies" ON)
include(CTest)
add_subdirectory(cmake/abr)
add_subdirectory(cmake/playlist)
if(NOT MVP_BUILD_PLAYER)
    message(STATUS "[基础库][配置完成] 构建播放列表与ABR；跳过播放器、媒体依赖和平台后端")
    return()
endif()

if(WIN32)
    set(CMAKE_SYSTEM_VERSION "10.0.26100.0")
endif()

set(MVP_VERSION_PRERELEASE "" CACHE STRING "Prerelease suffix without leading dash")
set(MVP_VERSION_BUILD 0 CACHE STRING "Fourth component for Windows file version")
set(MVP_PRODUCT_NAME "Modern Video Player")
set(MVP_PACKAGE_VENDOR "modern-video-player")

set(MVP_VERSION_SUFFIX "")
set(MVP_VERSION_RESOURCE_FILEFLAGS "0x0L")
if(MVP_VERSION_PRERELEASE)
    set(MVP_VERSION_SUFFIX "-${MVP_VERSION_PRERELEASE}")
    set(MVP_VERSION_RESOURCE_FILEFLAGS "VS_FF_PRERELEASE")
endif()

set(MVP_VERSION_SEMVER "${PROJECT_VERSION}${MVP_VERSION_SUFFIX}")
set(MVP_VERSION_FILE_DOTTED
    "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH}.${MVP_VERSION_BUILD}"
)
set(MVP_VERSION_FILE_COMMA
    "${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},${MVP_VERSION_BUILD}"
)

if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(MVP_PACKAGE_ARCH "x64")
else()
    set(MVP_PACKAGE_ARCH "x86")
endif()

if(WIN32)
    set(MVP_PACKAGE_PLATFORM "windows")
elseif(APPLE)
    set(MVP_PACKAGE_PLATFORM "macos")
else()
    set(MVP_PACKAGE_PLATFORM "linux")
endif()

file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/generated")
configure_file("${CMAKE_SOURCE_DIR}/cmake/mvp_version.h.in"
               "${CMAKE_BINARY_DIR}/generated/mvp_version.h" @ONLY)
if(WIN32)
    configure_file("${CMAKE_SOURCE_DIR}/cmake/version_info.rc.in"
                   "${CMAKE_BINARY_DIR}/generated/version_info.rc" @ONLY)
    set(MVP_WIN32_RESOURCE "${CMAKE_BINARY_DIR}/generated/version_info.rc")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(DEBUG_MODE "Enable debug logging" ON)

if(WIN32)
    option(ENABLE_D3D11_RENDERER "Build D3D11 renderer backend" ON)
    option(ENABLE_D3D11VA "Enable D3D11VA decode backend capability" ON)
    option(ENABLE_DXVA2 "Enable DXVA2 decode backend capability (reserved switch)" OFF)
else()
    option(ENABLE_D3D11_RENDERER "Build D3D11 renderer backend" OFF)
    option(ENABLE_D3D11VA "Enable D3D11VA decode backend capability" OFF)
    option(ENABLE_DXVA2 "Enable DXVA2 decode backend capability (reserved switch)" OFF)
endif()
option(ENABLE_OPENGL_RENDERER "Build OpenGL renderer backend" ON)
option(ENABLE_SDL_RENDERER "Build SDL software renderer backend" ON)
if((UNIX AND NOT APPLE) OR WIN32)
    option(ENABLE_VULKAN_RENDERER "Build Vulkan renderer backend (Linux-first)" ON)
else()
    option(ENABLE_VULKAN_RENDERER "Build Vulkan renderer backend (Linux-first)" OFF)
endif()
if(APPLE)
    option(ENABLE_VIDEOTOOLBOX "Enable VideoToolbox decode backend capability (reserved switch)" ON)
else()
    option(ENABLE_VIDEOTOOLBOX "Enable VideoToolbox decode backend capability (reserved switch)" OFF)
endif()
if(UNIX AND NOT APPLE)
    option(ENABLE_VAAPI "Enable VAAPI decode backend capability (reserved switch)" ON)
else()
    option(ENABLE_VAAPI "Enable VAAPI decode backend capability (reserved switch)" OFF)
endif()

set(MVP_ENABLE_D3D11_RENDERER ${ENABLE_D3D11_RENDERER})
if(MVP_ENABLE_D3D11_RENDERER AND NOT WIN32)
    message(WARNING "ENABLE_D3D11_RENDERER requires WIN32; forcing OFF")
    set(MVP_ENABLE_D3D11_RENDERER OFF)
endif()

set(MVP_ENABLE_D3D11VA ${ENABLE_D3D11VA})
if(MVP_ENABLE_D3D11VA AND NOT WIN32)
    message(WARNING "ENABLE_D3D11VA requires WIN32; forcing OFF")
    set(MVP_ENABLE_D3D11VA OFF)
endif()

set(MVP_ENABLE_DXVA2 ${ENABLE_DXVA2})
if(MVP_ENABLE_DXVA2 AND NOT WIN32)
    message(WARNING "ENABLE_DXVA2 requires WIN32; forcing OFF")
    set(MVP_ENABLE_DXVA2 OFF)
endif()

set(MVP_ENABLE_VAAPI ${ENABLE_VAAPI})
if(MVP_ENABLE_VAAPI AND (WIN32 OR APPLE))
    message(WARNING "ENABLE_VAAPI requires Linux/Unix non-Apple; forcing OFF")
    set(MVP_ENABLE_VAAPI OFF)
endif()

set(MVP_ENABLE_VIDEOTOOLBOX ${ENABLE_VIDEOTOOLBOX})
if(MVP_ENABLE_VIDEOTOOLBOX AND NOT APPLE)
    message(WARNING "ENABLE_VIDEOTOOLBOX requires APPLE; forcing OFF")
    set(MVP_ENABLE_VIDEOTOOLBOX OFF)
endif()

set(MVP_ENABLE_OPENGL_RENDERER ${ENABLE_OPENGL_RENDERER})
set(MVP_ENABLE_SDL_RENDERER ${ENABLE_SDL_RENDERER})
set(MVP_ENABLE_VULKAN_RENDERER ${ENABLE_VULKAN_RENDERER})
if(MVP_ENABLE_VULKAN_RENDERER AND APPLE)
    message(WARNING "ENABLE_VULKAN_RENDERER requires Windows or Linux/Unix non-Apple; forcing OFF on Apple")
    set(MVP_ENABLE_VULKAN_RENDERER OFF)
endif()

set(MVP_HAVE_SOFTWARE_SDL_RENDERER 0)
if(MVP_ENABLE_SDL_RENDERER)
    set(MVP_HAVE_SOFTWARE_SDL_RENDERER 1)
endif()
set(MVP_HAVE_OPENGL_RENDERER 0)
if(MVP_ENABLE_OPENGL_RENDERER)
    set(MVP_HAVE_OPENGL_RENDERER 1)
endif()
set(MVP_HAVE_D3D11_RENDERER 0)
if(MVP_ENABLE_D3D11_RENDERER)
    set(MVP_HAVE_D3D11_RENDERER 1)
endif()
set(MVP_HAVE_D3D11VA_DECODER 0)
if(MVP_ENABLE_D3D11VA)
    set(MVP_HAVE_D3D11VA_DECODER 1)
endif()
set(MVP_HAVE_DXVA2_DECODER 0)
if(MVP_ENABLE_DXVA2)
    set(MVP_HAVE_DXVA2_DECODER 1)
endif()
set(MVP_HAVE_VAAPI_DECODER 0)
if(MVP_ENABLE_VAAPI)
    set(MVP_HAVE_VAAPI_DECODER 1)
endif()
set(MVP_HAVE_VIDEOTOOLBOX_DECODER 0)
if(MVP_ENABLE_VIDEOTOOLBOX)
    set(MVP_HAVE_VIDEOTOOLBOX_DECODER 1)
endif()
set(MVP_HAVE_VULKAN_RENDERER 0)
set(MVP_VULKAN_DEPENDENCY_SOURCE "disabled")

message(STATUS "Feature switches: D3D11_RENDERER=${MVP_ENABLE_D3D11_RENDERER} OPENGL_RENDERER=${MVP_ENABLE_OPENGL_RENDERER} SDL_RENDERER=${MVP_ENABLE_SDL_RENDERER} VULKAN_RENDERER=${MVP_ENABLE_VULKAN_RENDERER} D3D11VA=${MVP_ENABLE_D3D11VA} DXVA2=${MVP_ENABLE_DXVA2} VAAPI=${MVP_ENABLE_VAAPI} VIDEOTOOLBOX=${MVP_ENABLE_VIDEOTOOLBOX}")

set(PLATFORM_EXTRA_INCLUDE_DIRS "")
set(PLATFORM_EXTRA_LIBRARIES "")
set(PLATFORM_EXTRA_LINK_DIRS "")

if(WIN32)
    set(SDL2_EXTERNAL_DIR "")
    set(FFMPEG_EXTERNAL_DIR "")

    set(SDL2_LIBRARIES "")
    find_package(SDL2 CONFIG QUIET)
    if(SDL2_FOUND)
        if(TARGET SDL2::SDL2)
            list(APPEND SDL2_LIBRARIES SDL2::SDL2)
            if(TARGET SDL2::SDL2main)
                list(PREPEND SDL2_LIBRARIES SDL2::SDL2main)
            endif()
        endif()
    endif()

    if(NOT SDL2_FOUND OR NOT SDL2_LIBRARIES)
        set(SDL2_PATH "${CMAKE_SOURCE_DIR}/external/SDL2")
        if(EXISTS ${SDL2_PATH})
            list(APPEND PLATFORM_EXTRA_INCLUDE_DIRS ${SDL2_PATH}/include)
            list(APPEND PLATFORM_EXTRA_LINK_DIRS ${SDL2_PATH}/lib/x64)
            set(SDL2_LIBRARIES SDL2main SDL2 SDL2)
            set(SDL2_EXTERNAL_DIR ${SDL2_PATH})
            set(SDL2_FOUND TRUE)
        else()
            message(FATAL_ERROR "SDL2 not found at ${SDL2_PATH}. Please install SDL2 and set SDL2_DIR")
        endif()
    endif()

    set(FFMPEG_LIBRARIES "")
    find_package(FFMPEG CONFIG QUIET)
    if(FFMPEG_FOUND)
        if(TARGET FFMPEG::avformat)
            set(FFMPEG_LIBRARIES
                FFMPEG::avformat
                FFMPEG::avcodec
                FFMPEG::avutil
                FFMPEG::swscale
                FFMPEG::swresample
                FFMPEG::avfilter
            )
        endif()
    endif()

    if(NOT FFMPEG_FOUND OR NOT FFMPEG_LIBRARIES)
        find_package(unofficial-ffmpeg CONFIG QUIET)
        if(TARGET unofficial::ffmpeg::avformat)
            set(FFMPEG_LIBRARIES
                unofficial::ffmpeg::avformat
                unofficial::ffmpeg::avcodec
                unofficial::ffmpeg::avutil
                unofficial::ffmpeg::swscale
                unofficial::ffmpeg::swresample
                unofficial::ffmpeg::avfilter
            )
            set(FFMPEG_FOUND TRUE)
        endif()
    endif()

    if(NOT FFMPEG_FOUND OR NOT FFMPEG_LIBRARIES)
        set(FFMPEG_PATH "${CMAKE_SOURCE_DIR}/external/ffmpeg")
        if(EXISTS ${FFMPEG_PATH})
            set(FFMPEG_INCLUDE_DIRS ${FFMPEG_PATH}/include)

            find_library(AVFORMAT_LIBRARY avformat PATHS ${FFMPEG_PATH}/lib NO_DEFAULT_PATH)
            find_library(AVCODEC_LIBRARY avcodec PATHS ${FFMPEG_PATH}/lib NO_DEFAULT_PATH)
            find_library(AVUTIL_LIBRARY avutil PATHS ${FFMPEG_PATH}/lib NO_DEFAULT_PATH)
            find_library(SWSCALE_LIBRARY swscale PATHS ${FFMPEG_PATH}/lib NO_DEFAULT_PATH)
            find_library(SWRESAMPLE_LIBRARY swresample PATHS ${FFMPEG_PATH}/lib NO_DEFAULT_PATH)
            find_library(AVFILTER_LIBRARY avfilter PATHS ${FFMPEG_PATH}/lib NO_DEFAULT_PATH)

            if(AVFORMAT_LIBRARY AND AVCODEC_LIBRARY AND AVUTIL_LIBRARY AND SWSCALE_LIBRARY AND SWRESAMPLE_LIBRARY AND AVFILTER_LIBRARY)
                set(FFMPEG_LIBRARIES
                    ${AVFORMAT_LIBRARY}
                    ${AVCODEC_LIBRARY}
                    ${AVUTIL_LIBRARY}
                    ${SWSCALE_LIBRARY}
                    ${SWRESAMPLE_LIBRARY}
                    ${AVFILTER_LIBRARY}
                )
                set(FFMPEG_FOUND TRUE)
                set(FFMPEG_EXTERNAL_DIR ${FFMPEG_PATH})
            else()
                message(FATAL_ERROR "FFmpeg libraries not found in ${FFMPEG_PATH}/lib")
            endif()
        else()
            message(FATAL_ERROR "FFmpeg directory not found: ${FFMPEG_PATH}")
        endif()
    endif()

    set(QUILL_ROOT "${CMAKE_SOURCE_DIR}/external/quill" CACHE PATH "Quill installation directory")
    find_package(quill CONFIG QUIET PATHS ${QUILL_ROOT})
    if(quill_FOUND)
        set(QUILL_FOUND TRUE)
        if(TARGET quill::quill)
            set(QUILL_LIBRARIES quill::quill)
        else()
            set(QUILL_LIBRARIES "")
        endif()
    else()
        if(EXISTS ${QUILL_ROOT})
            set(QUILL_INCLUDE_DIRS ${QUILL_ROOT}/include)
            set(QUILL_LIBRARIES "")
            set(QUILL_FOUND TRUE)
        else()
            set(QUILL_FOUND FALSE)
        endif()
    endif()

    if(MSVC)
        set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} /SUBSYSTEM:CONSOLE")
    endif()
    if(MVP_ENABLE_VULKAN_RENDERER)
        set(VULKAN_PACKAGE_HAS_TARGET OFF)
        set(VULKAN_PACKAGE_HAS_LIBRARIES OFF)
        set(VULKAN_PACKAGE_HAS_INCLUDES OFF)
        set(VULKAN_PACKAGE_LIBRARIES "")
        set(VULKAN_PACKAGE_INCLUDE_DIRS "")
        find_package(Vulkan QUIET)
        if(Vulkan_FOUND)
            if(TARGET Vulkan::Vulkan)
                set(VULKAN_PACKAGE_HAS_TARGET ON)
                set(VULKAN_PACKAGE_HAS_LIBRARIES ON)
                set(VULKAN_PACKAGE_HAS_INCLUDES ON)
                list(APPEND VULKAN_PACKAGE_LIBRARIES Vulkan::Vulkan)
            elseif(Vulkan_LIBRARIES)
                set(VULKAN_PACKAGE_HAS_LIBRARIES ON)
                list(APPEND VULKAN_PACKAGE_LIBRARIES ${Vulkan_LIBRARIES})
            endif()
            if(Vulkan_INCLUDE_DIRS)
                set(VULKAN_PACKAGE_HAS_INCLUDES ON)
                list(APPEND VULKAN_PACKAGE_INCLUDE_DIRS ${Vulkan_INCLUDE_DIRS})
            elseif(Vulkan_INCLUDE_DIR)
                set(VULKAN_PACKAGE_HAS_INCLUDES ON)
                list(APPEND VULKAN_PACKAGE_INCLUDE_DIRS ${Vulkan_INCLUDE_DIR})
            endif()
        endif()

        if(Vulkan_FOUND AND VULKAN_PACKAGE_HAS_LIBRARIES AND VULKAN_PACKAGE_HAS_INCLUDES)
            list(APPEND PLATFORM_EXTRA_LIBRARIES ${VULKAN_PACKAGE_LIBRARIES})
            list(APPEND PLATFORM_EXTRA_INCLUDE_DIRS ${VULKAN_PACKAGE_INCLUDE_DIRS})
            set(MVP_VULKAN_DEPENDENCY_SOURCE "find_package")
        elseif(DEFINED ENV{VULKAN_SDK} AND NOT "$ENV{VULKAN_SDK}" STREQUAL "")
            set(VULKAN_SDK_ROOT "$ENV{VULKAN_SDK}")
            set(VULKAN_SDK_INCLUDE_DIR "${VULKAN_SDK_ROOT}/Include")
            set(VULKAN_SDK_LIBRARY "${VULKAN_SDK_ROOT}/Lib/vulkan-1.lib")
            if(EXISTS "${VULKAN_SDK_INCLUDE_DIR}/vulkan/vulkan.h" AND EXISTS "${VULKAN_SDK_LIBRARY}")
                list(APPEND PLATFORM_EXTRA_INCLUDE_DIRS "${VULKAN_SDK_INCLUDE_DIR}")
                list(APPEND PLATFORM_EXTRA_LIBRARIES "${VULKAN_SDK_LIBRARY}")
                set(MVP_VULKAN_DEPENDENCY_SOURCE "vulkan_sdk_fallback")
                if(Vulkan_FOUND)
                    message(WARNING "ENABLE_VULKAN_RENDERER requested on Windows and find_package(Vulkan) returned incomplete package info; using VULKAN_SDK fallback (${VULKAN_SDK_ROOT})")
                else()
                    message(STATUS "Vulkan fallback probe: using VULKAN_SDK=${VULKAN_SDK_ROOT}")
                endif()
            else()
                message(WARNING "ENABLE_VULKAN_RENDERER requested on Windows but find_package(Vulkan) failed or was incomplete and VULKAN_SDK fallback is incomplete (expected ${VULKAN_SDK_INCLUDE_DIR}/vulkan/vulkan.h and ${VULKAN_SDK_LIBRARY}); forcing OFF")
                set(MVP_ENABLE_VULKAN_RENDERER OFF)
                set(MVP_VULKAN_DEPENDENCY_SOURCE "disabled")
            endif()
        else()
            if(Vulkan_FOUND)
                message(WARNING "ENABLE_VULKAN_RENDERER requested on Windows but find_package(Vulkan) returned incomplete package info and no VULKAN_SDK fallback is available; forcing OFF")
            else()
                message(WARNING "ENABLE_VULKAN_RENDERER requested on Windows but Vulkan SDK/runtime package is missing (find_package(Vulkan)); forcing OFF")
            endif()
            set(MVP_ENABLE_VULKAN_RENDERER OFF)
            set(MVP_VULKAN_DEPENDENCY_SOURCE "disabled")
        endif()

        if(MVP_ENABLE_VULKAN_RENDERER)
            message(STATUS "Windows Vulkan dependency source: ${MVP_VULKAN_DEPENDENCY_SOURCE}")
        endif()
    endif()
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SDL2 REQUIRED sdl2)
    pkg_check_modules(FFMPEG REQUIRED
        libavformat
        libavcodec
        libavutil
        libswscale
        libswresample
        libavfilter
    )
    if(UNIX AND NOT APPLE)
        pkg_check_modules(LIBASS REQUIRED libass)
        pkg_check_modules(FONTCONFIG REQUIRED fontconfig)
        pkg_check_modules(FREETYPE2 REQUIRED freetype2)
        list(APPEND PLATFORM_EXTRA_INCLUDE_DIRS
            ${LIBASS_INCLUDE_DIRS}
            ${FONTCONFIG_INCLUDE_DIRS}
            ${FREETYPE2_INCLUDE_DIRS}
        )
        list(APPEND PLATFORM_EXTRA_LIBRARIES
            ${LIBASS_LIBRARIES}
            ${FONTCONFIG_LIBRARIES}
            ${FREETYPE2_LIBRARIES}
        )
        if(MVP_ENABLE_VULKAN_RENDERER)
            pkg_check_modules(VULKAN QUIET vulkan)
            if(VULKAN_FOUND)
                list(APPEND PLATFORM_EXTRA_INCLUDE_DIRS ${VULKAN_INCLUDE_DIRS})
                list(APPEND PLATFORM_EXTRA_LIBRARIES ${VULKAN_LIBRARIES})
            else()
                message(WARNING "ENABLE_VULKAN_RENDERER requested but Vulkan package is missing (pkg-config: vulkan); forcing OFF")
                set(MVP_ENABLE_VULKAN_RENDERER OFF)
            endif()
        endif()
    endif()

    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wextra -pedantic")
    set(FFMPEG_LIBRARIES
        ${FFMPEG_LIBAVFORMAT_LIBRARIES}
        ${FFMPEG_LIBAVCODEC_LIBRARIES}
        ${FFMPEG_LIBAVUTIL_LIBRARIES}
        ${FFMPEG_LIBSWSCALE_LIBRARIES}
        ${FFMPEG_LIBSWRESAMPLE_LIBRARIES}
        ${FFMPEG_LIBAVFILTER_LIBRARIES}
    )
endif()

if(MVP_ENABLE_VULKAN_RENDERER)
    set(MVP_HAVE_VULKAN_RENDERER 1)
endif()

if(NOT MVP_ENABLE_D3D11_RENDERER AND NOT MVP_ENABLE_OPENGL_RENDERER AND NOT MVP_ENABLE_SDL_RENDERER AND NOT MVP_ENABLE_VULKAN_RENDERER)
    message(FATAL_ERROR "At least one renderer must be enabled: ENABLE_D3D11_RENDERER / ENABLE_OPENGL_RENDERER / ENABLE_SDL_RENDERER / ENABLE_VULKAN_RENDERER")
endif()

set(MVP_PLAYER_SOURCES
    src/video_player.cpp
    src/demuxer.cpp
    src/display.cpp
    src/audio_player.cpp
    src/logger.cpp
    src/core/frame.cpp
    src/core/audio_tempo.cpp
    src/core/clock.cpp
    src/core/worker_thread.cpp
    src/core/scheduler.cpp
    src/core/playback_strategy.cpp
    src/core/player_core.cpp
    src/core/player_core_diagnostics.cpp
    src/core/player_core_input.cpp
    src/core/player_core_internal.h
    src/core/player_core_screenshot.cpp
    src/core/player_core_state.cpp
    src/core/player_core_subtitle.cpp
    src/core/player_core_workers.cpp
    src/core/video_decoder_resources.cpp
    src/core/video_decoder_session.cpp
    src/core/audio_decoder_session.cpp
    src/core/control_mailbox.cpp
    src/platform/env.cpp
    src/platform/platform_capabilities.cpp
    src/platform/hw_device_factory.cpp
    src/platform/scoped_env_override.cpp
    src/platform/sdl_subsystem.cpp
    src/render/renderer_factory.cpp
    src/render/renderer_common.h
    src/render/d2d_subtitle_geometry.h
    src/render/dxgi_helpers.h
    src/render/d2d_subtitle_painter.h
    src/render/d2d_subtitle_painter.cpp
    src/render/output_color_profile.cpp
    src/audio/audio_equalizer.cpp
    src/audio/audio_mixer.cpp
    src/decoder/decoder_factory.cpp
    src/subtitle/subtitle_parser.cpp
    src/subtitle/srt_parser.cpp
    src/subtitle/ass_parser.cpp
    src/subtitle/libass_probe.cpp
    src/subtitle/embedded_subtitle_loader.cpp
    src/subtitle/subtitle_font_registry.cpp
    src/subtitle/subtitle_timeline.cpp
    src/config/settings_manager.cpp
    src/input/hotkey_manager.cpp
    src/input/key_action_mapper.cpp
    src/input/playback_command.cpp
    src/media/format_support.cpp
    src/streaming/http_stream_downloader.cpp
    src/streaming/hls_manifest_parser.cpp
    src/streaming/dash_manifest_parser.cpp
    src/ui/skin_engine.cpp
    src/plugin/plugin_manager.cpp
    src/filters/filter_registry.cpp
    src/filters/filter_pipeline.cpp
    src/filters/brightness_filter.cpp
    src/filters/contrast_filter.cpp
    src/filters/saturation_filter.cpp
    src/filters/volume_balance_filter.cpp
    src/filters/builtin_filters.cpp
)
if(MVP_ENABLE_SDL_RENDERER)
    list(APPEND MVP_PLAYER_SOURCES src/render/sdl_video_renderer.cpp)
endif()
if(MVP_ENABLE_D3D11_RENDERER)
    list(APPEND MVP_PLAYER_SOURCES
        src/render/d3d11_video_renderer.cpp
        src/render/d3d11_input.cpp
        src/render/d3d11_renderer_internal.h
        src/render/d3d11_video_renderer_impl.h)
endif()
if(MVP_ENABLE_OPENGL_RENDERER)
    list(APPEND MVP_PLAYER_SOURCES
        src/render/opengl_video_renderer.cpp
        src/render/opengl_overlay.cpp
        src/render/opengl_input.cpp
        src/render/opengl_native_interop.cpp
        src/render/opengl_renderer_internal.h
        src/render/opengl_platform_support.h
        src/render/opengl_video_renderer_impl.h)
endif()
if(MVP_ENABLE_VULKAN_RENDERER)
    list(APPEND MVP_PLAYER_SOURCES src/render/vulkan_video_renderer.cpp)
endif()

file(GLOB_RECURSE MVP_PLAYER_HEADERS CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/include/*.h"
    "${CMAKE_SOURCE_DIR}/include/*.hpp"
)
list(SORT MVP_PLAYER_HEADERS)

source_group(TREE "${CMAKE_SOURCE_DIR}" PREFIX "" FILES
    ${MVP_PLAYER_SOURCES}
    ${MVP_PLAYER_HEADERS}
)

add_library(mvp_core STATIC
    ${MVP_PLAYER_SOURCES}
    ${MVP_PLAYER_HEADERS}
)
target_link_libraries(mvp_core PUBLIC MVP::playlist)
target_link_libraries(mvp_core PUBLIC MVP::abr)
target_include_directories(mvp_core PUBLIC
    ${CMAKE_BINARY_DIR}/generated
    ${CMAKE_SOURCE_DIR}/include
    ${SDL2_INCLUDE_DIRS}
    ${FFMPEG_INCLUDE_DIRS}
    ${QUILL_INCLUDE_DIRS}
    ${PLATFORM_EXTRA_INCLUDE_DIRS}
)
target_link_directories(mvp_core PUBLIC ${PLATFORM_EXTRA_LINK_DIRS})
target_compile_features(mvp_core PUBLIC cxx_std_17)

# Application layer (CLI, settings, playlist inputs, playback loop); must not depend on diagnostics.
add_library(mvp_app STATIC
    src/app/app_settings.cpp
    src/app/ascii_text.h
    src/app/cli_args.cpp
    src/app/playback_application.cpp
    src/app/playlist_inputs.cpp
    src/app/subtitle_policy_text.cpp
)
target_link_libraries(mvp_app PUBLIC mvp_core)
if(MSVC)
    target_compile_options(mvp_app PRIVATE /utf-8 /W4 /external:anglebrackets /external:W0)
endif()

add_executable(${PROJECT_NAME}
    src/main.cpp
    src/diagnostics/backend_checks.cpp
    src/diagnostics/backend_session.cpp
    src/diagnostics/diagnostic_support.cpp
    src/diagnostics/interaction_checks.cpp
    src/diagnostics/linux_checks.cpp
    src/diagnostics/output_color_checks.cpp
    src/diagnostics/performance_checks.cpp
    src/diagnostics/playback_checks.cpp
    src/diagnostics/plugin_check.cpp
    src/diagnostics/probe_report.cpp
    src/diagnostics/screenshot_check.cpp
    src/diagnostics/serial_checks.cpp
    src/diagnostics/settings_checks.cpp
    src/diagnostics/software_decode_checks.cpp
    src/diagnostics/streaming_checks.cpp
    src/diagnostics/subtitle_checks.cpp
    src/diagnostics/subtitle_timeline_checks.cpp
)
if(WIN32 AND MVP_WIN32_RESOURCE)
    target_sources(${PROJECT_NAME} PRIVATE ${MVP_WIN32_RESOURCE})
endif()
target_link_libraries(${PROJECT_NAME} PRIVATE mvp_app)
if(BUILD_TESTING)
    add_executable(mvp_cli_args_tests tests/cli_args_tests.cpp)
    target_link_libraries(mvp_cli_args_tests PRIVATE mvp_app)
    if(MSVC)
        target_compile_options(mvp_cli_args_tests PRIVATE /utf-8 /W4 /external:anglebrackets /external:W0)
    endif()
    add_test(NAME app_cli_args COMMAND mvp_cli_args_tests)
    set_tests_properties(app_cli_args PROPERTIES TIMEOUT 15)
    add_executable(mvp_playlist_inputs_tests tests/playlist_inputs_tests.cpp)
    target_link_libraries(mvp_playlist_inputs_tests PRIVATE mvp_app)
    if(MSVC)
        target_compile_options(mvp_playlist_inputs_tests PRIVATE /utf-8 /W4 /external:anglebrackets /external:W0)
    endif()
    add_test(NAME app_playlist_inputs COMMAND mvp_playlist_inputs_tests)
    set_tests_properties(app_playlist_inputs PROPERTIES TIMEOUT 15)
    add_executable(mvp_playback_strategy_tests tests/playback_strategy_tests.cpp)
    target_link_libraries(mvp_playback_strategy_tests PRIVATE mvp_core)
    if(MSVC)
        target_compile_options(mvp_playback_strategy_tests PRIVATE /utf-8 /W4 /external:anglebrackets /external:W0)
    endif()
    add_test(NAME core_playback_strategy COMMAND mvp_playback_strategy_tests)
    set_tests_properties(core_playback_strategy PROPERTIES TIMEOUT 15)
    add_executable(mvp_decoder_factory_tests tests/decoder_factory_tests.cpp)
    target_link_libraries(mvp_decoder_factory_tests PRIVATE mvp_core)
    if(MSVC)
        target_compile_options(mvp_decoder_factory_tests PRIVATE /utf-8 /W4 /external:anglebrackets /external:W0)
    endif()
    add_test(NAME core_decoder_order COMMAND mvp_decoder_factory_tests)
    set_tests_properties(core_decoder_order PROPERTIES TIMEOUT 15)
    add_executable(mvp_control_mailbox_tests tests/control_mailbox_tests.cpp)
    target_link_libraries(mvp_control_mailbox_tests PRIVATE mvp_core)
    if(MSVC)
        target_compile_options(mvp_control_mailbox_tests PRIVATE /utf-8 /W4 /external:anglebrackets /external:W0)
    endif()
    add_test(NAME core_control_mailbox COMMAND mvp_control_mailbox_tests)
    set_tests_properties(core_control_mailbox PROPERTIES TIMEOUT 30)
    add_executable(mvp_input_command_tests tests/input_command_tests.cpp)
    target_link_libraries(mvp_input_command_tests PRIVATE mvp_core)
    if(MSVC)
        target_compile_options(mvp_input_command_tests PRIVATE /utf-8 /W4 /external:anglebrackets /external:W0)
    endif()
    add_test(NAME input_command COMMAND mvp_input_command_tests)
    set_tests_properties(input_command PROPERTIES TIMEOUT 15)
    add_executable(mvp_settings_manager_tests tests/settings_manager_tests.cpp)
    target_link_libraries(mvp_settings_manager_tests PRIVATE mvp_core)
    if(MSVC)
        target_compile_options(mvp_settings_manager_tests PRIVATE /utf-8 /W4 /external:anglebrackets /external:W0)
    endif()
    add_test(NAME config_settings_manager COMMAND mvp_settings_manager_tests)
    set_tests_properties(config_settings_manager PROPERTIES TIMEOUT 15)
    add_executable(mvp_parser_fallback_tests tests/parser_fallback_tests.cpp)
    target_link_libraries(mvp_parser_fallback_tests PRIVATE mvp_core)
    if(MSVC)
        target_compile_options(mvp_parser_fallback_tests PRIVATE /utf-8 /W4 /external:anglebrackets /external:W0)
    endif()
    add_test(NAME core_parser_fallbacks COMMAND mvp_parser_fallback_tests)
    set_tests_properties(core_parser_fallbacks PROPERTIES TIMEOUT 15)
    add_executable(mvp_frame_queue_tests tests/frame_queue_tests.cpp)
    target_link_libraries(mvp_frame_queue_tests PRIVATE mvp_core)
    if(MSVC)
        target_compile_options(mvp_frame_queue_tests PRIVATE /utf-8 /W4 /external:anglebrackets /external:W0)
    endif()
    add_test(NAME core_frame_queue COMMAND mvp_frame_queue_tests)
    set_tests_properties(core_frame_queue PROPERTIES TIMEOUT 30)
    # Deliberately not linked to mvp_core: only the project include dir is visible, no FFmpeg headers.
    add_executable(mvp_public_header_check tests/public_header_check.cpp)
    target_include_directories(mvp_public_header_check PRIVATE ${CMAKE_SOURCE_DIR}/include)
    target_compile_features(mvp_public_header_check PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(mvp_public_header_check PRIVATE /utf-8 /W4)
    endif()
    add_executable(mvp_logger_shutdown_tests tests/logger_shutdown_tests.cpp)
    target_link_libraries(mvp_logger_shutdown_tests PRIVATE mvp_core)
    if(MSVC)
        target_compile_options(mvp_logger_shutdown_tests PRIVATE /utf-8 /W4 /external:anglebrackets /external:W0)
    endif()
    add_test(NAME core_logger_shutdown COMMAND mvp_logger_shutdown_tests)
    # The marker is logged after shutdown and must reach stdout through the fallback path.
    set_tests_properties(core_logger_shutdown PROPERTIES
        PASS_REGULAR_EXPRESSION "\\[INFO\\] \\[GENERAL\\] logger-shutdown-check\\.after_shutdown_marker"
        FAIL_REGULAR_EXPRESSION "logger-shutdown-check\\.result=FAIL"
        TIMEOUT 30)
    add_executable(mvp_video_player_control_tests tests/video_player_control_tests.cpp)
    target_link_libraries(mvp_video_player_control_tests PRIVATE mvp_core)
    if(MSVC)
        target_compile_options(mvp_video_player_control_tests PRIVATE /utf-8 /W4 /external:anglebrackets /external:W0)
    endif()
    add_test(NAME player_async_control
        COMMAND mvp_video_player_control_tests "${CMAKE_SOURCE_DIR}/juren-30s.mp4")
    set_tests_properties(player_async_control PROPERTIES TIMEOUT 60)
    add_test(NAME player_version COMMAND $<TARGET_FILE:${PROJECT_NAME}> --version)
    set_tests_properties(player_version PROPERTIES
        PASS_REGULAR_EXPRESSION "1\\.1\\.0" TIMEOUT 15)
    add_test(NAME player_probe_baseline
        COMMAND $<TARGET_FILE:${PROJECT_NAME}> --probe-file "${CMAKE_SOURCE_DIR}/juren-30s.mp4" --json)
    set_tests_properties(player_probe_baseline PROPERTIES
        PASS_REGULAR_EXPRESSION "\\\"overall\\\": \\\"PASS\\\"" TIMEOUT 30)
    add_test(NAME player_playlist_flow
        COMMAND $<TARGET_FILE:${PROJECT_NAME}>
                --playlist-flow-check
                "${CMAKE_SOURCE_DIR}/juren-30s.mp4"
                "${CMAKE_SOURCE_DIR}/juren-30s.mp4"
                "${CMAKE_SOURCE_DIR}/juren-30s.mp4"
                "${CMAKE_SOURCE_DIR}/juren-30s.mp4"
                "${CMAKE_SOURCE_DIR}/juren-30s.mp4")
    set_tests_properties(player_playlist_flow PROPERTIES
        PASS_REGULAR_EXPRESSION "playlist-flow-check\\.result=PASS" TIMEOUT 60)
    if(WIN32)
        add_test(NAME player_device_lost
            COMMAND $<TARGET_FILE:${PROJECT_NAME}> --device-lost-check "${CMAKE_SOURCE_DIR}/juren-30s.mp4")
        set_tests_properties(player_device_lost PROPERTIES
            PASS_REGULAR_EXPRESSION "device-lost-check\\.result=PASS" TIMEOUT 60)
    endif()
    add_test(NAME player_probe_missing_audio
        COMMAND $<TARGET_FILE:${PROJECT_NAME}> --probe-file "${CMAKE_SOURCE_DIR}/samples/source/base_h264_aac.mp4" --json)
    set_tests_properties(player_probe_missing_audio PROPERTIES
        PASS_REGULAR_EXPRESSION "\"audio\": \\{[^}]*\"stream\": -1,"
        TIMEOUT 30)
endif()
if(MSVC)
    target_compile_options(mvp_core PRIVATE /utf-8 /W4 /external:anglebrackets /external:W0)
    target_compile_options(${PROJECT_NAME} PRIVATE /utf-8 /W4 /external:anglebrackets /external:W0)
endif()
target_compile_definitions(mvp_core PUBLIC
    MVP_HAVE_SOFTWARE_SDL_RENDERER=${MVP_HAVE_SOFTWARE_SDL_RENDERER}
    MVP_HAVE_OPENGL_RENDERER=${MVP_HAVE_OPENGL_RENDERER}
    MVP_HAVE_D3D11_RENDERER=${MVP_HAVE_D3D11_RENDERER}
    MVP_HAVE_VULKAN_RENDERER=${MVP_HAVE_VULKAN_RENDERER}
    MVP_VULKAN_DEPENDENCY_SOURCE="${MVP_VULKAN_DEPENDENCY_SOURCE}"
    MVP_HAVE_D3D11VA_DECODER=${MVP_HAVE_D3D11VA_DECODER}
    MVP_HAVE_DXVA2_DECODER=${MVP_HAVE_DXVA2_DECODER}
    MVP_HAVE_VAAPI_DECODER=${MVP_HAVE_VAAPI_DECODER}
    MVP_HAVE_VIDEOTOOLBOX_DECODER=${MVP_HAVE_VIDEOTOOLBOX_DECODER}
)

set(MVP_SAMPLE_PLUGIN_SOURCES
    src/plugin/sample_logger_plugin.c
)
source_group("src\\plugin" FILES ${MVP_SAMPLE_PLUGIN_SOURCES})

# Pure C plugin: only include/plugin/plugin_api.h is visible, proving the ABI carries no C++ types.
add_library(sample_logger_plugin SHARED
    ${MVP_SAMPLE_PLUGIN_SOURCES}
)
if(MSVC)
    target_compile_options(sample_logger_plugin PRIVATE /utf-8 /W4)
endif()
target_include_directories(sample_logger_plugin PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_compile_definitions(sample_logger_plugin PRIVATE VP_PLUGIN_BUILD)

add_custom_command(TARGET sample_logger_plugin POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:${PROJECT_NAME}>/plugins
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:sample_logger_plugin>
            $<TARGET_FILE_DIR:${PROJECT_NAME}>/plugins/
)

if(BUILD_TESTING)
    add_library(mvp_plugin_v1_stub SHARED tests/plugin_v1_stub.c)
    target_include_directories(mvp_plugin_v1_stub PRIVATE ${CMAKE_SOURCE_DIR}/include)
    target_compile_definitions(mvp_plugin_v1_stub PRIVATE VP_PLUGIN_BUILD)
    if(MSVC)
        target_compile_options(mvp_plugin_v1_stub PRIVATE /utf-8 /W4)
    endif()
    add_executable(mvp_plugin_lifecycle_tests tests/plugin_lifecycle_tests.cpp)
    target_link_libraries(mvp_plugin_lifecycle_tests PRIVATE mvp_core)
    add_dependencies(mvp_plugin_lifecycle_tests sample_logger_plugin mvp_plugin_v1_stub)
    if(MSVC)
        target_compile_options(mvp_plugin_lifecycle_tests PRIVATE /utf-8 /W4 /external:anglebrackets /external:W0)
    endif()
    add_test(NAME plugin_lifecycle
        COMMAND mvp_plugin_lifecycle_tests $<TARGET_FILE:sample_logger_plugin> $<TARGET_FILE:mvp_plugin_v1_stub>)
    set_tests_properties(plugin_lifecycle PROPERTIES TIMEOUT 30)
endif()

if(WIN32)
    # C ABI SDK: only include/mvp_sdk/mvp_player.h is public; mvp_core is linked statically.
    add_library(mvp_player SHARED src/sdk/mvp_player_sdk.cpp include/mvp_sdk/mvp_player.h)
    target_link_libraries(mvp_player PRIVATE mvp_core)
    target_compile_definitions(mvp_player PRIVATE MVP_SDK_BUILD)
    if(MSVC)
        target_compile_options(mvp_player PRIVATE /utf-8 /W4 /external:anglebrackets /external:W0)
    endif()
    if(BUILD_TESTING)
        add_executable(mvp_sdk_c_api_tests tests/sdk_c_api_tests.c)
        target_include_directories(mvp_sdk_c_api_tests PRIVATE ${CMAKE_SOURCE_DIR}/include)
        target_link_libraries(mvp_sdk_c_api_tests PRIVATE mvp_player)
        if(MSVC)
            target_compile_options(mvp_sdk_c_api_tests PRIVATE /W4)
        endif()
        add_test(NAME sdk_c_api
            COMMAND mvp_sdk_c_api_tests "${CMAKE_SOURCE_DIR}/juren-30s.mp4")
        set_tests_properties(sdk_c_api PROPERTIES TIMEOUT 60)
    endif()
endif()

if(NOT WIN32 AND MVP_ENABLE_OPENGL_RENDERER)
    find_package(OpenGL REQUIRED)
endif()

if(WIN32)
    set(MVP_WIN32_EXTRA_LIBS
        dwrite
        ole32
    )
    if(MVP_ENABLE_D3D11_RENDERER OR MVP_ENABLE_OPENGL_RENDERER)
        list(APPEND MVP_WIN32_EXTRA_LIBS
            d3d11
            d2d1
            dxgi
            d3dcompiler
        )
    endif()
    if(MVP_ENABLE_OPENGL_RENDERER)
        list(APPEND MVP_WIN32_EXTRA_LIBS opengl32)
    endif()
    target_link_libraries(mvp_core PUBLIC
        ${SDL2_LIBRARIES}
        ${FFMPEG_LIBRARIES}
        ${QUILL_LIBRARIES}
        ${PLATFORM_EXTRA_LIBRARIES}
        ${MVP_WIN32_EXTRA_LIBS}
    )

    if(SDL2_EXTERNAL_DIR)
        add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${SDL2_EXTERNAL_DIR}/lib/x64/SDL2.dll
            $<TARGET_FILE_DIR:${PROJECT_NAME}>
        )
    endif()

    if(FFMPEG_EXTERNAL_DIR)
        file(GLOB_RECURSE FFMPEG_DLLS "${FFMPEG_EXTERNAL_DIR}/bin/*.dll")
        foreach(dll ${FFMPEG_DLLS})
            add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${dll}
                $<TARGET_FILE_DIR:${PROJECT_NAME}>
            )
        endforeach()
    endif()
else()
    set(MVP_UNIX_EXTRA_LIBS ${PLATFORM_EXTRA_LIBRARIES})
    if(MVP_ENABLE_OPENGL_RENDERER)
        list(APPEND MVP_UNIX_EXTRA_LIBS OpenGL::GL)
    endif()
    target_link_libraries(mvp_core PUBLIC
        ${SDL2_LIBRARIES}
        ${FFMPEG_LIBRARIES}
        ${QUILL_LIBRARIES}
        ${MVP_UNIX_EXTRA_LIBS}
        pthread
        m
    )
endif()

install(TARGETS ${PROJECT_NAME}
    RUNTIME DESTINATION .
    BUNDLE DESTINATION .
)
install(TARGETS sample_logger_plugin
    RUNTIME DESTINATION plugins
    LIBRARY DESTINATION plugins
)

if(SDL2_EXTERNAL_DIR AND EXISTS "${SDL2_EXTERNAL_DIR}/lib/x64/SDL2.dll")
    install(FILES "${SDL2_EXTERNAL_DIR}/lib/x64/SDL2.dll" DESTINATION .)
endif()

if(FFMPEG_DLLS)
    install(FILES ${FFMPEG_DLLS} DESTINATION .)
endif()

set(MVP_RELEASE_NOTES_SOURCE "${CMAKE_SOURCE_DIR}/docs/reports/V1_1_0_RELEASE_NOTES.md")
if(NOT EXISTS "${MVP_RELEASE_NOTES_SOURCE}")
    set(MVP_RELEASE_NOTES_SOURCE "${CMAKE_SOURCE_DIR}/docs/reports/V1_0_0_RC1_RELEASE_NOTES.md")
endif()
if(EXISTS "${MVP_RELEASE_NOTES_SOURCE}")
    install(FILES "${MVP_RELEASE_NOTES_SOURCE}"
            DESTINATION .
            RENAME RELEASE_NOTES.md)
endif()

set(CPACK_PACKAGE_NAME "${PROJECT_NAME}")
set(CPACK_PACKAGE_VENDOR "${MVP_PACKAGE_VENDOR}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Modern Video Player")
set(CPACK_PACKAGE_VERSION_MAJOR "${PROJECT_VERSION_MAJOR}")
set(CPACK_PACKAGE_VERSION_MINOR "${PROJECT_VERSION_MINOR}")
set(CPACK_PACKAGE_VERSION_PATCH "${PROJECT_VERSION_PATCH}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "${PROJECT_NAME}-${MVP_VERSION_SEMVER}")
set(CPACK_PACKAGE_FILE_NAME
    "${PROJECT_NAME}-${MVP_VERSION_SEMVER}-${MVP_PACKAGE_PLATFORM}-${MVP_PACKAGE_ARCH}"
)
if(WIN32)
    set(CPACK_GENERATOR "ZIP")
elseif(UNIX AND NOT APPLE)
    set(CPACK_GENERATOR "DEB;TGZ")
    set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "${MVP_PACKAGE_VENDOR}")
    set(CPACK_DEBIAN_PACKAGE_SECTION "video")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    set(CPACK_DEBIAN_PACKAGE_DEPENDS
        "libsdl2-2.0-0, libavformat60, libavcodec60, libavutil58, libswscale7, libswresample4, libass9, libfontconfig1, libfreetype6"
    )
endif()
set(CPACK_VERBATIM_VARIABLES YES)

if(QUILL_FOUND)
    target_compile_definitions(mvp_core PUBLIC USE_QUILL_LOGGING)
    target_compile_definitions(mvp_core PUBLIC QUILL_DISABLE_ASSERTIONS)
    file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/logs")
    message(STATUS "Quill: enabled")
else()
    message(STATUS "Quill: disabled (using std::cout)")
endif()

if(DEBUG_MODE)
    target_compile_definitions(mvp_core PUBLIC DEBUG_MODE)
    message(STATUS "Debug mode: ON")
else()
    message(STATUS "Debug mode: OFF")
endif()

message(STATUS "[构建架构][P1a] 业务目标=mvp_core；入口目标=${PROJECT_NAME}；资源与运行时部署归属=入口目标")
message(STATUS "Build type: ${CMAKE_BUILD_TYPE}")
message(STATUS "C++ standard: ${CMAKE_CXX_STANDARD}")
message(STATUS "Version: ${MVP_VERSION_SEMVER}")
message(STATUS "SDL2 found: ${SDL2_FOUND}")
message(STATUS "FFmpeg found: ${FFMPEG_FOUND}")

include(CPack)




