@echo off
setlocal EnableExtensions DisableDelayedExpansion
chcp 65001 >nul
if /i "%~1"=="--help" goto :help
if /i "%~1"=="/?" goto :help
set "CONFIG=Release"
if not "%~1"=="" set "CONFIG=%~1"
if /i "%CONFIG%"=="Release" goto :args_ok
if /i "%CONFIG%"=="Debug" goto :args_ok
echo [构建][参数] 不支持的配置；配置=%CONFIG%；允许=Release/Debug
exit /b 2
:args_ok
set "MODE=player"
if not "%~2"=="" set "MODE=%~2"
if /i "%MODE%"=="player" goto :mode_ok
if /i "%MODE%"=="playlist" goto :mode_ok
echo [构建][参数] 不支持的模式；模式=%MODE%；允许=player/playlist
exit /b 2
:mode_ok
if not "%~3"=="" (
    echo [构建][参数] 参数过多；请执行 build.bat --help
    exit /b 2
)
pushd "%~dp0"
if errorlevel 1 exit /b 1
set "CMAKE_EXE="
for /f "delims=" %%I in ('where cmake.exe 2^>nul') do if not defined CMAKE_EXE set "CMAKE_EXE=%%I"
if not defined CMAKE_EXE set "CMAKE_EXE=%ProgramFiles%\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
if not exist "%CMAKE_EXE%" (
    echo [构建][环境] 未找到 CMake；请安装 CMake 或将其加入 PATH；结果=失败
    popd
    exit /b 3
)
set "BUILD_DIR=%CD%\build-vs2022-x64"
set "PLAYER_OPTION=ON"
if /i "%MODE%"=="playlist" (
    set "BUILD_DIR=%CD%\build-playlist-sdk"
    set "PLAYER_OPTION=OFF"
)
echo [构建][配置开始] 生成器=VS2022；平台=x64；目录=%BUILD_DIR%；配置=%CONFIG%
"%CMAKE_EXE%" -S "%CD%" -B "%BUILD_DIR%" -G "Visual Studio 17 2022" -A x64 -DMVP_BUILD_PLAYER=%PLAYER_OPTION%
if errorlevel 1 goto :failed
echo [构建][编译开始] 配置=%CONFIG%；资源和依赖拷贝由现有 CMake 规则处理
"%CMAKE_EXE%" --build "%BUILD_DIR%" --config "%CONFIG%" --parallel
if errorlevel 1 goto :failed
if /i "%MODE%"=="playlist" goto :install_playlist
if not exist "%BUILD_DIR%\%CONFIG%\modern-video-player.exe" (
    echo [构建][产物检查] 未找到播放器；结果=失败
    popd
    exit /b 4
)
echo [构建][完成] 结果=成功；产物=%BUILD_DIR%\%CONFIG%\modern-video-player.exe
popd
exit /b 0
:install_playlist
echo [基础库][安装开始] 组件=MVPDevelopment；配置=%CONFIG%
"%CMAKE_EXE%" --install "%BUILD_DIR%" --config "%CONFIG%" --component MVPDevelopment --prefix "%BUILD_DIR%\install"
if errorlevel 1 goto :failed
echo [基础库][完成] 结果=成功；安装目录=%BUILD_DIR%\install
popd
exit /b 0
:failed
set "BUILD_EXIT=%ERRORLEVEL%"
echo [构建][结束] 结果=失败；退出码=%BUILD_EXIT%；请检查上方 CMake 日志
popd
exit /b %BUILD_EXIT%
:help
echo Usage: build.bat [Release^|Debug] [player^|playlist]
echo Default: Release. Generator: Visual Studio 2022 x64.
echo Output: build-vs2022-x64\CONFIG\modern-video-player.exe
echo Playlist SDK: build-playlist-sdk\install, component MVPDevelopment.
echo Existing caches are preserved. No automatic tests, cleanup or auto_version.
exit /b 0