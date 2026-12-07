#include "config/settings_manager.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

using vp::config::SettingsManager;

void expect(bool condition, const std::string& what) {
    if (!condition) {
        throw std::runtime_error(what);
    }
}

std::filesystem::path tempPath(const std::string& name) {
    return std::filesystem::temp_directory_path() / ("mvp_settings_manager_tests_" + name + ".ini");
}

std::filesystem::path writeFile(const std::string& name, const std::string& content) {
    const std::filesystem::path path = tempPath(name);
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << content;
    return path;
}

std::string readFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    std::ostringstream buffer;
    buffer << input.rdbuf();
    std::string text = buffer.str();
    // saveIni 以文本模式写出，Windows 下为 CRLF。
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    return text;
}

bool hasValue(const SettingsManager& manager, const std::string& key, const std::string& expected) {
    const auto value = manager.getString(key);
    return value.has_value() && *value == expected;
}

void testSectionPrefix() {
    const auto path = writeFile("section", "\xEF\xBB\xBFtop=1\n[player]\nvolume_percent = 40\n; 注释\n[ hotkey ]\nquit=Q\n");
    SettingsManager manager;
    expect(manager.loadIni(path.string()), "加载应成功");
    expect(hasValue(manager, "top", "1"), "首个节头之前的键应保持原名");
    expect(hasValue(manager, "player.volume_percent", "40"), "[player] 下的键应带前缀");
    expect(hasValue(manager, "hotkey.quit", "Q"), "节名两端空白应去除");
    expect(!manager.getString("volume_percent").has_value(), "节内键不应以裸键名存在");
    std::filesystem::remove(path);
}

void testEmptySectionResets() {
    const auto path = writeFile("empty_section", "[player]\na=1\n[]\nb=2\n");
    SettingsManager manager;
    expect(manager.loadIni(path.string()), "加载应成功");
    expect(hasValue(manager, "player.a", "1"), "[player] 下 a 应带前缀");
    expect(hasValue(manager, "b", "2"), "[] 之后应回到无节状态");
    std::filesystem::remove(path);
}

void testInvalidHeaderSkipped() {
    const auto path = writeFile("invalid_header", "[player]\na=1\n[broken\nb=2\n[x]]\nc=3\nnoequals\n=4\n");
    SettingsManager manager;
    expect(manager.loadIni(path.string()), "加载应成功");
    expect(hasValue(manager, "player.b", "2"), "无效节头应跳过，后续键沿用上一有效节");
    expect(hasValue(manager, "player.c", "3"), "含多余括号的节头应跳过");
    expect(!manager.getString("").has_value(), "空键名应跳过");
    std::filesystem::remove(path);
}

void testDuplicateLastWins() {
    const auto path = writeFile("duplicate", "player.volume_percent=10\n[player]\nvolume_percent=20\nvolume_percent=30\n");
    SettingsManager manager;
    expect(manager.loadIni(path.string()), "加载应成功");
    expect(hasValue(manager, "player.volume_percent", "30"), "重复键应由最后一次出现覆盖");
    std::filesystem::remove(path);
}

void testFlatFileCompatible() {
    const auto path = writeFile("flat", "decoder.prefer_hardware_decode=true\r\nplayer.volume_percent=100\r\n");
    SettingsManager manager;
    expect(manager.loadIni(path.string()), "加载应成功");
    expect(hasValue(manager, "decoder.prefer_hardware_decode", "true"), "扁平格式应保持可读（CRLF）");
    expect(hasValue(manager, "player.volume_percent", "100"), "扁平格式应保持可读");
    std::filesystem::remove(path);
}

void testSaveWritesSectionsAndRoundTrips() {
    const auto path = tempPath("roundtrip");
    SettingsManager writer;
    writer.setString("plain", "x");
    writer.setInt("player.volume_percent", 55);
    writer.setString("player.a.b", "deep");
    writer.setBool("decoder.prefer_hardware_decode", false);
    writer.setString("hotkey.quit", "Q");
    expect(writer.saveIni(path.string()), "保存应成功");

    const std::string expected =
        "plain=x\n"
        "\n[decoder]\nprefer_hardware_decode=false\n"
        "\n[hotkey]\nquit=Q\n"
        "\n[player]\na.b=deep\nvolume_percent=55\n";
    expect(readFile(path) == expected, "保存内容应按节分组排序：\n" + readFile(path));

    SettingsManager reader;
    expect(reader.loadIni(path.string()), "读回应成功");
    expect(hasValue(reader, "plain", "x"), "无节键读回应一致");
    expect(hasValue(reader, "player.volume_percent", "55"), "节内键读回应一致");
    expect(hasValue(reader, "player.a.b", "deep"), "多级键读回应一致");
    expect(hasValue(reader, "decoder.prefer_hardware_decode", "false"), "布尔键读回应一致");
    expect(hasValue(reader, "hotkey.quit", "Q"), "热键读回应一致");
    std::filesystem::remove(path);
}

void testMissingFile() {
    SettingsManager manager;
    expect(!manager.loadIni(tempPath("missing_never_created").string()), "文件不存在应返回 false");
}

}  // namespace

int main() {
    int cases = 0;
    try {
        std::cout << "[配置测试][开始]" << std::endl;
        testSectionPrefix();
        ++cases;
        testEmptySectionResets();
        ++cases;
        testInvalidHeaderSkipped();
        ++cases;
        testDuplicateLastWins();
        ++cases;
        testFlatFileCompatible();
        ++cases;
        testSaveWritesSectionsAndRoundTrips();
        ++cases;
        testMissingFile();
        ++cases;
    } catch (const std::exception& ex) {
        std::cerr << "[配置测试][失败] 已通过用例=" << cases << "；原因=" << ex.what() << std::endl;
        return 1;
    }
    std::cout << "[配置测试][完成] 结果=通过；用例数=" << cases << std::endl;
    return 0;
}
