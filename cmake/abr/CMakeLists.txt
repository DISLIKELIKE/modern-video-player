add_library(mvp_abr STATIC ../../src/streaming/adaptive_bitrate_selector.cpp)
add_library(MVP::abr ALIAS mvp_abr)
set_target_properties(mvp_abr PROPERTIES EXPORT_NAME abr)
target_compile_features(mvp_abr PUBLIC cxx_std_17)
include(GNUInstallDirs)
target_include_directories(mvp_abr PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/../../include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
if(MSVC)
    target_compile_options(mvp_abr PRIVATE /utf-8 /W4)
else()
    target_compile_options(mvp_abr PRIVATE -Wall -Wextra -pedantic)
endif()
install(TARGETS mvp_abr EXPORT MVPABRTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}/$<CONFIG>" COMPONENT MVPDevelopment EXCLUDE_FROM_ALL)
install(FILES "${CMAKE_CURRENT_LIST_DIR}/../../include/streaming/adaptive_bitrate_selector.h"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/streaming" COMPONENT MVPDevelopment EXCLUDE_FROM_ALL)
install(EXPORT MVPABRTargets NAMESPACE MVP::
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/MVP" COMPONENT MVPDevelopment EXCLUDE_FROM_ALL)
if(BUILD_TESTING)
    add_executable(mvp_abr_tests ../../tests/abr_tests.cpp)
    target_link_libraries(mvp_abr_tests PRIVATE MVP::abr)
    if(MSVC)
        target_compile_options(mvp_abr_tests PRIVATE /utf-8)
    endif()
    add_test(NAME abr_boundaries COMMAND mvp_abr_tests)
    set_tests_properties(abr_boundaries PROPERTIES TIMEOUT 15)
endif()
message(STATUS "[基础库][ABR] 目标=MVP::abr；依赖=C++17标准库")