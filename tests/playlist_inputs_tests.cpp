#include "app/playlist_inputs.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace {

namespace fs = std::filesystem;

void expect(bool condition, const std::string& what) {
    if (!condition) {
        throw std::runtime_error(what);
    }
}

void touch(const fs::path& path) {
    std::ofstream(path, std::ios::binary) << "x";
}

std::vector<std::string> titles(const vp::playlist::PlaylistManager& manager) {
    std::vector<std::string> out;
    for (const auto& item : manager.items()) {
        out.push_back(item.title);
    }
    return out;
}

class TempDir {
public:
    TempDir() : path_(fs::temp_directory_path() / fs::u8path(u8"mvp_playlist_inputs_测试")) {
        std::error_code ec;
        fs::remove_all(path_, ec);
        fs::create_directories(path_);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

}  // namespace

int main() {
    int cases = 0;
    try {
        std::cout << "[播放列表输入测试][开始] 同目录展开与 UTF-8 路径" << std::endl;
        TempDir dir;
        for (const char* name : {"ep10.mp4", "ep2.MP4", "ep1.mkv", "notes.txt", "cover.jpg"}) {
            touch(dir.path() / name);
        }
        fs::create_directories(dir.path() / "sub");
        touch(dir.path() / "sub" / "ep0.mp4");
        const std::string utf8_dir = dir.path().u8string();

        {
            const auto folder = vp::app::buildFolderPlaylist(utf8_dir + "\\ep2.MP4");
            expect(folder.has_value(), "中文目录下同目录展开应成功");
            const std::vector<std::string> expected = {"ep1.mkv", "ep2.MP4", "ep10.mp4"};
            expect(titles(folder->manager) == expected, "应按自然顺序且只含视频扩展名、不递归子目录");
            expect(folder->start_index == 1, "起始序号应指向 ep2.MP4");
            ++cases;
        }
        {
            const std::string chinese_name = u8"巨人 - 副本.mp4";
            touch(dir.path() / fs::u8path(chinese_name));
            const std::string utf8_file = utf8_dir + "\\" + chinese_name;
            std::error_code ec;
            expect(fs::is_regular_file(vp::app::pathFromUtf8(utf8_file), ec) && !ec, "UTF-8 中文路径应能找到文件");
            const auto folder = vp::app::buildFolderPlaylist(utf8_file);
            expect(folder.has_value() && folder->manager.size() == 4, "含中文文件时应展开为 4 项");
            const auto& start_item = folder->manager.items()[folder->start_index];
            expect(start_item.title == chinese_name, "起始项标题应为 UTF-8 中文文件名");
            expect(fs::is_regular_file(vp::app::pathFromUtf8(start_item.uri), ec) && !ec, "播放列表项 uri 应为可用的 UTF-8 路径");
            ++cases;
        }
        {
            const auto manager = vp::app::buildPlaylistFromInputs({utf8_dir + u8"\\巨人 - 副本.mp4"});
            expect(manager.size() == 1 && manager.items().front().title == u8"巨人 - 副本.mp4", "单项标题应保持 UTF-8");
            ++cases;
        }
        std::string reason;
        expect(!vp::app::buildFolderPlaylist(utf8_dir + "\\missing.mp4", &reason).has_value() && !reason.empty(),
               "不存在的文件不应展开且应给出原因");
        ++cases;
        expect(!vp::app::buildFolderPlaylist(utf8_dir + "\\notes.txt").has_value(), "非视频扩展名的文件不应展开");
        ++cases;
        expect(!vp::app::buildFolderPlaylist("http://127.0.0.1/a.mp4").has_value(), "URL 不应展开");
        ++cases;
    } catch (const std::exception& ex) {
        std::cerr << "[播放列表输入测试][失败] 已通过用例=" << cases << "；原因=" << ex.what() << std::endl;
        return 1;
    }
    std::cout << "[播放列表输入测试][完成] 结果=通过；用例数=" << cases << std::endl;
    return 0;
}
