@echo off
setlocal EnableExtensions DisableDelayedExpansion
chcp 65001 >nul
if /i "%~1"=="--help" goto :help
if "%~1"=="" goto :help
set "CONFIG=Release"
if not "%~2"=="" set "CONFIG=%~2"
if /i "%CONFIG%"=="Release" goto :config_ok
if /i "%CONFIG%"=="Debug" goto :config_ok
exit /b 2
:config_ok
if not "%~3"=="" exit /b 2
set "SDK_PREFIX=%~f1"
if not exist "%SDK_PREFIX%\lib\cmake\MVP\MVPConfig.cmake" (
    echo [消费构建][参数] 未找到安装包；路径=%SDK_PREFIX%
    exit /b 2
)
set "CMAKE_EXE="
for /f "delims=" %%I in ('where cmake.exe 2^>nul') do if not defined CMAKE_EXE set "CMAKE_EXE=%%I"
if not defined CMAKE_EXE set "CMAKE_EXE=%ProgramFiles%\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
if not exist "%CMAKE_EXE%" exit /b 3
pushd "%~dp0"
if errorlevel 1 exit /b 1
echo [消费构建][开始] 配置=%CONFIG%；包路径=%SDK_PREFIX%
"%CMAKE_EXE%" -S . -B build -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=%SDK_PREFIX%" "-DMVP_DIR=%SDK_PREFIX%\lib\cmake\MVP"
if errorlevel 1 goto :failed
"%CMAKE_EXE%" --build build --config "%CONFIG%" --parallel
if errorlevel 1 goto :failed
"build\%CONFIG%\playlist_consumer.exe"
if errorlevel 1 goto :failed
"build\%CONFIG%\abr_consumer.exe"
if errorlevel 1 goto :failed
echo [消费构建][完成] 结果=成功
popd
exit /b 0
:failed
set "RESULT=%ERRORLEVEL%"
popd
exit /b %RESULT%
:help
echo Usage: build.bat SDK_INSTALL_PREFIX [Release^|Debug]
exit /b 0