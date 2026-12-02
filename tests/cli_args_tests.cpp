#include "app/cli_args.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

struct ParseOutcome {
    bool ok{false};
    vp::app::PlaybackCliArgs args;
    std::string error;
};

ParseOutcome parse(std::vector<std::string> tokens) {
    tokens.insert(tokens.begin(), "prog");
    std::vector<char*> argv;
    for (auto& token : tokens) {
        argv.push_back(token.data());
    }
    ParseOutcome outcome;
    outcome.ok = vp::app::parsePlaybackCliArgs(static_cast<int>(argv.size()), argv.data(), outcome.args, outcome.error);
    return outcome;
}

void expect(bool condition, const std::string& what) {
    if (!condition) {
        throw std::runtime_error(what);
    }
}

void expectError(const std::vector<std::string>& tokens, const std::string& expected) {
    const ParseOutcome outcome = parse(tokens);
    expect(!outcome.ok, "应解析失败但成功：" + expected);
    expect(outcome.error == expected, "错误信息不符；期望=" + expected + "；实际=" + outcome.error);
}

}  // namespace

int main() {
    using vp::subtitle::EmbeddedSubtitleForcedPolicy;
    int cases = 0;
    try {
        std::cout << "[CLI参数测试][开始] 播放模式参数解析" << std::endl;

        {
            const ParseOutcome outcome = parse({"a.mp4"});
            expect(outcome.ok && outcome.error.empty(), "单个媒体输入应成功");
            expect(outcome.args.media_inputs == std::vector<std::string>{"a.mp4"}, "media_inputs 应为 {a.mp4}");
            ++cases;
        }
        expectError({"--subtitle"}, "missing subtitle file path after --subtitle");
        ++cases;
        expectError({"--subtitle", "a.srt", "--subtitle", "b.srt"}, "duplicate --subtitle option");
        ++cases;
        expectError({"--subtitle-track", "abc"}, "invalid stream index for --subtitle-track");
        ++cases;
        {
            const ParseOutcome outcome = parse({"--subtitle-language", "none"});
            expect(outcome.ok, "--subtitle-language none 应成功");
            expect(outcome.args.preferred_subtitle_languages.empty(), "none 应得到空语言列表");
            expect(outcome.args.has_preferred_subtitle_languages, "none 也应标记已设置");
            ++cases;
        }
        {
            const ParseOutcome outcome = parse({"--subtitle-language", "ZH_cn,en,zh-cn"});
            expect(outcome.ok, "语言列表应成功");
            expect(outcome.args.preferred_subtitle_languages == std::vector<std::string>{"zh-cn", "en"},
                   "语言应归一化并去重为 {zh-cn,en}");
            ++cases;
        }
        {
            const ParseOutcome outcome = parse({"--subtitle-forced", "only"});
            expect(outcome.ok && outcome.args.subtitle_forced_policy == EmbeddedSubtitleForcedPolicy::OnlyForced,
                   "--subtitle-forced only 应为 OnlyForced");
            ++cases;
        }
        expectError({"--subtitle-sdh", "bad"}, "invalid policy for --subtitle-sdh (expected auto|prefer|avoid|only)");
        ++cases;
        expectError({"--unknown-flag"}, "unknown option in playback mode: --unknown-flag");
        ++cases;
        expectError({"--d3d11-hdr-output-mode", "bad"},
                    "invalid mode for --d3d11-hdr-output-mode (expected auto|off|force)");
        ++cases;
        expectError({"--opengl-auto-icc", "--opengl-auto-icc"}, "duplicate --opengl-auto-icc option");
        ++cases;
        expectError({"--opengl-3dlut"}, "missing file path after --opengl-3dlut");
        ++cases;

        std::cout << "[CLI参数测试][完成] 结果=成功；用例=" << cases << std::endl;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "[CLI参数测试][失败] 已通过用例=" << cases << "；原因=" << error.what() << std::endl;
        return 1;
    }
}
