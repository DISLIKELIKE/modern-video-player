add_library(mvp_playlist STATIC
    ../../src/playlist/playlist_manager.cpp
    ../../include/playlist/playlist_manager.h
)
add_library(MVP::playlist ALIAS mvp_playlist)
set_target_properties(mvp_playlist PROPERTIES EXPORT_NAME playlist)
include(GNUInstallDirs)
target_compile_features(mvp_playlist PUBLIC cxx_std_17)
target_include_directories(mvp_playlist PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/../../include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
if(MSVC)
    target_compile_options(mvp_playlist PRIVATE /utf-8 /W4)
else()
    target_compile_options(mvp_playlist PRIVATE -Wall -Wextra -pedantic)
endif()
message(STATUS "[基础库][播放列表] 目标=MVP::playlist；依赖=C++17标准库")

include(CMakePackageConfigHelpers)
set(MVP_PACKAGE_DIRECTORY "${CMAKE_INSTALL_LIBDIR}/cmake/MVP")
configure_package_config_file(
    "${CMAKE_CURRENT_LIST_DIR}/MVPConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/MVPConfig.cmake"
    INSTALL_DESTINATION "${MVP_PACKAGE_DIRECTORY}"
)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/MVPConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY SameMajorVersion
)
install(TARGETS mvp_playlist EXPORT MVPPlaylistTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}/$<CONFIG>" COMPONENT MVPDevelopment EXCLUDE_FROM_ALL
)
install(FILES "${CMAKE_CURRENT_LIST_DIR}/../../include/playlist/playlist_manager.h"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/playlist" COMPONENT MVPDevelopment EXCLUDE_FROM_ALL
)
install(EXPORT MVPPlaylistTargets NAMESPACE MVP::
    DESTINATION "${MVP_PACKAGE_DIRECTORY}" COMPONENT MVPDevelopment EXCLUDE_FROM_ALL
)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/MVPConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/MVPConfigVersion.cmake"
    DESTINATION "${MVP_PACKAGE_DIRECTORY}" COMPONENT MVPDevelopment EXCLUDE_FROM_ALL
)