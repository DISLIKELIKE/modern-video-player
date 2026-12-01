#include <playlist/playlist_manager.h>

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

}

int main() {
    std::filesystem::path temporary_directory;
    try {
        std::cout << "[播放列表消费][开始] 验证安装包公开接口" << std::endl;
        vp::playlist::PlaylistManager playlist;
        require(playlist.empty(), "新播放列表必须为空");
        require(!playlist.removeItem(0), "空列表删除必须失败");
        playlist.addItem({"first.mp4", "Beta", 12.5});
        playlist.addItem({"second.mp4", "Alpha", 3.0});
        require(playlist.size() == 2, "添加数量不匹配");
        require(!playlist.removeItem(2), "越界删除必须失败");
        playlist.sortByTitle();
        require(playlist.items()[0].title == "Alpha", "标题排序失败");
        playlist.sortByDuration();
        require(playlist.items()[0].duration_seconds == 3.0, "时长排序失败");

        const auto identifier = std::chrono::steady_clock::now().time_since_epoch().count();
        temporary_directory = std::filesystem::temp_directory_path() /
            ("mvp-playlist-consumer-" + std::to_string(identifier));
        require(std::filesystem::create_directory(temporary_directory), "不能创建隔离测试目录");
        const auto playlist_path = temporary_directory / "roundtrip.m3u8";
        require(playlist.saveM3U8(playlist_path.string()), "保存失败");
        vp::playlist::PlaylistManager loaded;
        require(loaded.loadM3U8(playlist_path.string()), "加载失败");
        require(loaded.size() == playlist.size(), "往返数量不匹配");
        for (std::size_t index = 0; index < playlist.size(); ++index) {
            require(loaded.items()[index].uri == playlist.items()[index].uri, "往返URI不匹配");
            require(loaded.items()[index].title == playlist.items()[index].title, "往返标题不匹配");
            require(loaded.items()[index].duration_seconds == playlist.items()[index].duration_seconds,
                    "往返时长不匹配");
        }
        require(loaded.removeItem(0) && loaded.size() == 1, "删除失败");
        loaded.clear();
        require(loaded.empty(), "清空失败");
        std::filesystem::remove_all(temporary_directory);
        std::cout << "[播放列表消费][完成] 结果=成功；添加/排序/边界删除/M3U8往返/清空通过" << std::endl;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "[播放列表消费][失败] 原因=" << error.what()
                  << "；临时目录=" << temporary_directory.string() << std::endl;
        return 1;
    }
}