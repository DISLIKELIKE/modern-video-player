# 播放列表基础库消费示例

本例使用安装后的 `MVP::playlist` 和 `MVP::abr`，不编译播放器源码，不需要FFmpeg、SDL、Quill或GPU SDK。
要求C++17及匹配的编译器、架构和C++运行库；静态库不是跨编译器ABI。

## Windows

仓库根目录执行：

```powershell
.\build.bat Debug playlist
.\build.bat Release playlist
```

开发包位于 `build-playlist-sdk/install`，头文件位于include/playlist，
静态库位于lib/Debug或lib/Release，CMake包位于lib/cmake/MVP。
可把该安装目录完整复制或移动到其他位置。不同配置不可混用。

进入本例目录，传入安装目录的绝对路径：

```powershell
.\build.bat 'D:\SDK\MVP' Release
```

脚本构建并运行添加、排序、删除边界、M3U8往返、清空检查，失败返回非零；
临时测试文件写入系统临时目录，成功后清理，不覆盖用户播放列表。

其他工程只需：

```cmake
find_package(MVP 1 CONFIG REQUIRED COMPONENTS playlist abr)
target_link_libraries(your_target PRIVATE MVP::playlist MVP::abr)
```

公开头为 `playlist/playlist_manager.h`。配置时提供CMAKE_PREFIX_PATH，
ABR公开头为 `streaming/adaptive_bitrate_selector.h`，独立消费者复用10项边界用例。
已配置工程切换SDK位置时同时更新MVP_DIR或使用独立构建目录，防止缓存继续选择旧包。
默认播放器安装不包含开发文件；显式安装组件名为MVPDevelopment。
Debug库需要Debug CRT，Release仍需要对应MSVC运行库，不声称单文件无运行库部署。