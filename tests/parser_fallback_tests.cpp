#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

#include "playlist/playlist_manager.h"
#include "streaming/dash_manifest_parser.h"
#include "streaming/hls_manifest_parser.h"
#include "subtitle/ass_parser.h"
#include "subtitle/srt_parser.h"

namespace {

using vp::subtitle::SubtitleColor;

void expect(bool condition, const std::string& what) {
    if (!condition) {
        throw std::runtime_error(what);
    }
}

std::string colorText(const SubtitleColor& c) {
    return std::to_string(c.r) + "," + std::to_string(c.g) + "," + std::to_string(c.b) + "," + std::to_string(c.a);
}

const std::string kAssHeader =
    "[Script Info]\nScriptType: v4.00+\n\n"
    "[V4+ Styles]\nFormat: Name, PrimaryColour\n"
    "Style: Green,&H0000FF00&\n"
    "Style: BadHex,&Hzz&\n"
    "Style: Overflow,&HFFFFFFFFFFFFFFFFFFFF&\n\n"
    "[Events]\nFormat: Layer, Start, End, Style, Text\n";

vp::subtitle::SubtitleStyle parseAssCueStyle(const std::string& style_name, const std::string& text) {
    vp::subtitle::AssParser parser;
    const std::string content = kAssHeader + "Dialogue: 0,0:00:01.00,0:00:02.00," + style_name + "," + text + "\n";
    expect(parser.parseText(content, "inline.ass"), "ASS 解析应成功：" + text);
    expect(parser.items().size() == 1, "ASS 应得到 1 条字幕：" + text);
    return parser.items().front().style;
}

void testAssColorFallback() {
    const SubtitleColor green = parseAssCueStyle("Green", "x").primary_color;
    expect(green == SubtitleColor(0, 255, 0, 255), "有效 PrimaryColour 应解析为绿色，实际=" + colorText(green));

    const SubtitleColor defaults = parseAssCueStyle("Missing", "x").primary_color;
    const SubtitleColor bad_hex = parseAssCueStyle("BadHex", "x").primary_color;
    expect(bad_hex == defaults, "非法十六进制样式色应回退默认色，实际=" + colorText(bad_hex));
    const SubtitleColor overflow = parseAssCueStyle("Overflow", "x").primary_color;
    expect(overflow == defaults, "溢出样式色应回退默认色，实际=" + colorText(overflow));

    const SubtitleColor tag_bad = parseAssCueStyle("Green", "{\\c&Hzz&}x").primary_color;
    expect(tag_bad == green, "非法 \\c 标签应保持原色，实际=" + colorText(tag_bad));
    const SubtitleColor tag_overflow = parseAssCueStyle("Green", "{\\1c&HFFFFFFFFFFFFFFFFFFFF&}x").primary_color;
    expect(tag_overflow == green, "溢出 \\1c 标签应保持原色，实际=" + colorText(tag_overflow));
    const SubtitleColor tag_ok = parseAssCueStyle("Green", "{\\1c&H0000FF&}x").primary_color;
    expect(tag_ok == SubtitleColor(255, 0, 0, 255), "有效 \\1c 标签应为红色，实际=" + colorText(tag_ok));
}

void testAssAlphaFallback() {
    const uint8_t base = parseAssCueStyle("Green", "x").primary_color.a;
    expect(parseAssCueStyle("Green", "{\\alpha&Hzz&}x").primary_color.a == base, "非法 \\alpha 应保持原透明度");
    expect(parseAssCueStyle("Green", "{\\alpha&HFFFFFFFFFFFFFFFFFFFF&}x").primary_color.a == base,
           "溢出 \\alpha 应保持原透明度");
    expect(parseAssCueStyle("Green", "{\\alpha&H80&}x").primary_color.a == 127, "有效 \\alpha&H80& 应为 127");
}

void testSrtIndexFallback() {
    vp::subtitle::SrtParser parser;
    const std::string content =
        "abc\n00:00:01,000 --> 00:00:02,000\nskipped\n\n"
        "99999999999\n00:00:02,000 --> 00:00:03,000\nskipped too\n\n"
        "7\n00:00:03,000 --> 00:00:04,000\nworld\n";
    expect(parser.parseText(content, "inline.srt"), "SRT 解析应成功");
    expect(parser.items().size() == 1, "非法/溢出序号行应被跳过，实际条数=" + std::to_string(parser.items().size()));
    expect(parser.items().front().index == 7 && parser.items().front().text == "world", "保留的应是序号 7 的字幕");
}

void testHlsBandwidthFallback() {
    vp::streaming::HlsManifest manifest;
    const std::string text =
        "#EXTM3U\n"
        "#EXT-X-STREAM-INF:BANDWIDTH=abc\nbad.m3u8\n"
        "#EXT-X-STREAM-INF:BANDWIDTH=99999999999\noverflow.m3u8\n"
        "#EXT-X-STREAM-INF:BANDWIDTH=12abc\nprefix.m3u8\n"
        "#EXT-X-STREAM-INF:BANDWIDTH=1280000\nok.m3u8\n";
    expect(vp::streaming::HlsManifestParser::parse(text, manifest), "HLS 解析应成功");
    expect(manifest.variants.size() == 4, "HLS 应保留 4 个变体");
    expect(manifest.variants[0].bandwidth == 0, "非法 BANDWIDTH 应回退 0");
    expect(manifest.variants[1].bandwidth == 0, "溢出 BANDWIDTH 应回退 0");
    expect(manifest.variants[2].bandwidth == 12, "前缀数字 BANDWIDTH 现有行为为 12");
    expect(manifest.variants[3].bandwidth == 1280000, "有效 BANDWIDTH 应为 1280000");
}

void testDashBandwidthFallback() {
    vp::streaming::DashManifest manifest;
    const std::string text =
        "<MPD><Period><AdaptationSet>"
        "<Representation id=\"bad\" bandwidth=\"abc\"><SegmentURL media=\"a.m4s\"/></Representation>"
        "<Representation id=\"overflow\" bandwidth=\"99999999999\"><SegmentURL media=\"b.m4s\"/></Representation>"
        "<Representation id=\"ok\" bandwidth=\"500\"><SegmentURL media=\"c.m4s\"/></Representation>"
        "</AdaptationSet></Period></MPD>";
    expect(vp::streaming::DashManifestParser::parse(text, manifest), "DASH 解析应成功");
    expect(manifest.representations.size() == 1, "带宽回退为 0 的表示应被丢弃");
    expect(manifest.representations.front().id == "ok" && manifest.representations.front().bandwidth == 500,
           "保留的应是 id=ok、bandwidth=500");
}

void testPlaylistDurationFallback() {
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "mvp_parser_fallback_tests.m3u8";
    {
        std::ofstream output(path, std::ios::trunc);
        output << "#EXTM3U\n#EXTINF:abc,Title A\na.mp4\n#EXTINF:1e999,Title B\nb.mp4\n#EXTINF:12.5,Title C\nc.mp4\n";
    }
    vp::playlist::PlaylistManager manager;
    expect(manager.loadM3U8(path.string()), "播放列表加载应成功");
    std::filesystem::remove(path);
    expect(manager.size() == 3, "播放列表应有 3 项");
    expect(manager.items()[0].duration_seconds == 0.0 && manager.items()[0].title == "Title A", "非法时长应回退 0");
    expect(manager.items()[1].duration_seconds == 0.0 && manager.items()[1].title == "Title B", "溢出时长应回退 0");
    expect(manager.items()[2].duration_seconds == 12.5, "有效时长应为 12.5");
}

}  // namespace

int main() {
    int cases = 0;
    try {
        std::cout << "[解析回退测试][开始]" << std::endl;
        testAssColorFallback();
        ++cases;
        testAssAlphaFallback();
        ++cases;
        testSrtIndexFallback();
        ++cases;
        testHlsBandwidthFallback();
        ++cases;
        testDashBandwidthFallback();
        ++cases;
        testPlaylistDurationFallback();
        ++cases;
    } catch (const std::exception& ex) {
        std::cerr << "[解析回退测试][失败] 已通过用例=" << cases << "；原因=" << ex.what() << std::endl;
        return 1;
    }
    std::cout << "[解析回退测试][完成] 结果=通过；用例数=" << cases << std::endl;
    return 0;
}
