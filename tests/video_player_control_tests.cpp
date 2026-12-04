#include "video_player.h"

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using vp::ControlSubmission;
using vp::VideoPlayer;
using vp::core::ControlCompletion;
using vp::core::ControlResult;
using vp::core::ControlSubmitResult;

void expect(bool condition, const std::string& what) {
    if (!condition) {
        throw std::runtime_error(what);
    }
}

void pumpFor(VideoPlayer& player, std::chrono::milliseconds duration) {
    const auto deadline = std::chrono::steady_clock::now() + duration;
    do {
        player.pumpEvents();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    } while (std::chrono::steady_clock::now() < deadline);
}

ControlCompletion completionOf(const std::vector<ControlResult>& results, uint64_t command_id) {
    for (const auto& result : results) {
        if (result.command_id == command_id) {
            return result.completion;
        }
    }
    throw std::runtime_error("缺少回执 CommandId=" + std::to_string(command_id));
}

ControlSubmission accepted(ControlSubmission submission, const std::string& what) {
    expect(submission.result == ControlSubmitResult::Accepted, what + " 应被接受");
    return submission;
}

void testRejectBeforeOpen() {
    VideoPlayer player;
    const auto play = accepted(player.submitPlay(), "未打开时 Play");
    player.pumpEvents();
    const auto results = player.consumeControlResults();
    expect(completionOf(results, play.command_id) == ControlCompletion::Rejected, "未打开时 Play 应回执 Rejected");
}

void testOpenPlaySeekPause(const std::string& media) {
    VideoPlayer player;
    const auto open = accepted(player.submitOpen(media), "Open");
    const auto play = accepted(player.submitPlay(), "Play");
    pumpFor(player, std::chrono::milliseconds(300));
    const auto seek = accepted(player.submitSeek(5.0), "Seek");
    // 位置缓存由播放中的回调刷新，故 Seek 后继续播放等待位置到达。
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (player.getCurrentTime() < 4.0 && std::chrono::steady_clock::now() < deadline) {
        pumpFor(player, std::chrono::milliseconds(20));
    }
    expect(player.getCurrentTime() >= 4.0, "Seek 后位置应接近 5 秒，实际=" + std::to_string(player.getCurrentTime()));
    const auto pause = accepted(player.submitPause(), "Pause");
    pumpFor(player, std::chrono::milliseconds(100));

    const auto results = player.consumeControlResults();
    expect(completionOf(results, open.command_id) == ControlCompletion::Completed, "Open 应完成");
    expect(completionOf(results, play.command_id) == ControlCompletion::Completed, "Play 应完成");
    expect(completionOf(results, seek.command_id) == ControlCompletion::Completed, "Seek 应完成");
    expect(completionOf(results, pause.command_id) == ControlCompletion::Completed, "Pause 应完成");
    expect(player.controlSessionId() == 1, "首个 Open 后会话应为 1");
    expect(player.isPaused(), "Pause 后应处于暂停态");

    const auto close = accepted(player.submitClose(), "Close");
    const auto play_after_close = accepted(player.submitPlay(), "Close 后 Play");
    player.pumpEvents();
    const auto after = player.consumeControlResults();
    expect(completionOf(after, close.command_id) == ControlCompletion::Completed, "Close 应完成");
    expect(completionOf(after, play_after_close.command_id) == ControlCompletion::Rejected, "Close 后同会话 Play 应被拒");
    expect(player.controlSessionId() == 0, "Close 后应无活动会话");
}

void testFailedOpenRejectsSameSession(const std::string& missing) {
    VideoPlayer player;
    const auto open = accepted(player.submitOpen(missing), "不存在文件的 Open");
    const auto play = accepted(player.submitPlay(), "Open 失败后的 Play");
    player.pumpEvents();
    const auto results = player.consumeControlResults();
    expect(completionOf(results, open.command_id) == ControlCompletion::Failed, "打开不存在的文件应回执 Failed");
    expect(completionOf(results, play.command_id) == ControlCompletion::Rejected, "打开失败后同会话 Play 应被拒");
    expect(player.controlSessionId() == 0, "打开失败后应无活动会话");
}

void testShutdownCancelsPending() {
    VideoPlayer player;
    const auto play = accepted(player.submitPlay(), "Play");
    const auto stop = accepted(player.submitStop(), "Stop");
    player.shutdownControl();
    const auto rejected = player.submitPlay();
    expect(rejected.result == ControlSubmitResult::RejectedClosed, "关闭后提交应返回 RejectedClosed");

    const auto results = player.consumeControlResults();
    expect(results.size() == 3, "应有 3 条回执，实际=" + std::to_string(results.size()));
    expect(completionOf(results, play.command_id) == ControlCompletion::Cancelled, "未执行的 Play 应回执 Cancelled");
    expect(completionOf(results, stop.command_id) == ControlCompletion::Cancelled, "未执行的 Stop 应回执 Cancelled");
    expect(completionOf(results, rejected.command_id) == ControlCompletion::Rejected, "关闭后的提交应回执 Rejected");
}

void testCrossThreadSubmit(const std::string& media) {
    VideoPlayer player;
    ControlSubmission open{};
    ControlSubmission play{};
    std::thread submitter([&] {
        open = player.submitOpen(media);
        play = player.submitPlay();
    });
    submitter.join();
    pumpFor(player, std::chrono::milliseconds(200));
    const auto results = player.consumeControlResults();
    expect(completionOf(results, open.command_id) == ControlCompletion::Completed, "跨线程提交的 Open 应完成");
    expect(completionOf(results, play.command_id) == ControlCompletion::Completed, "跨线程提交的 Play 应完成");
    expect(player.isPlaying(), "跨线程提交 Play 后应处于播放态");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "[异步控制测试][失败] 用法：mvp_video_player_control_tests <媒体文件>" << std::endl;
        return 2;
    }
    const std::string media = argv[1];
    int cases = 0;
    try {
        std::cout << "[异步控制测试][开始] 媒体=" << media << std::endl;
        testRejectBeforeOpen();
        ++cases;
        testOpenPlaySeekPause(media);
        ++cases;
        testFailedOpenRejectsSameSession(media + ".missing");
        ++cases;
        testShutdownCancelsPending();
        ++cases;
        testCrossThreadSubmit(media);
        ++cases;
    } catch (const std::exception& ex) {
        std::cerr << "[异步控制测试][失败] 已通过用例=" << cases << "；原因=" << ex.what() << std::endl;
        return 1;
    }
    std::cout << "[异步控制测试][完成] 结果=通过；用例数=" << cases << std::endl;
    return 0;
}
