#include <chrono>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

#include "core/frame_queue.h"
#include "thread_safe_queue.h"

namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

constexpr milliseconds kLongTimeout{5000};
constexpr milliseconds kBlockDelay{100};
constexpr milliseconds kPromptLimit{1500};

void expect(bool condition, const std::string& what) {
    if (!condition) {
        throw std::runtime_error(what);
    }
}

long long elapsedMs(Clock::time_point start) {
    return std::chrono::duration_cast<milliseconds>(Clock::now() - start).count();
}

template <typename Blocking, typename Wake>
void expectPromptWake(Blocking blocking, Wake wake, const std::string& name) {
    const auto start = Clock::now();
    auto result = std::async(std::launch::async, blocking);
    std::this_thread::sleep_for(kBlockDelay);
    wake();
    expect(result.wait_for(kPromptLimit) == std::future_status::ready, name + "：唤醒后应及时返回");
    expect(!result.get(), name + "：被唤醒的调用应返回 false");
    expect(elapsedMs(start) < kLongTimeout.count(), name + "：不应等到超时才返回");
}

void testFlushWakesBlockedPush() {
    vp::core::FrameQueue<int> queue(1);
    expect(queue.push(1), "首次 push 应成功");
    const uint64_t generation = queue.generation();
    expectPromptWake([&queue] { return queue.push(2, kLongTimeout); }, [&queue] { queue.flush(); },
                     "满队列 push 被 flush 唤醒");
    expect(queue.generation() == generation + 1, "flush 后世代号应加 1");
    expect(queue.getStats().push_timeout_count == 0, "被 flush 唤醒不应计为 push 超时");
    expect(queue.empty(), "flush 后队列应为空");
}

void testFlushWakesBlockedPop() {
    vp::core::FrameQueue<int> queue(2);
    expectPromptWake([&queue] {
        int value = 0;
        return queue.pop(value, kLongTimeout);
    }, [&queue] { queue.flush(); }, "空队列 pop 被 flush 唤醒");
}

void testUsableAfterFlush() {
    vp::core::FrameQueue<int> queue(2);
    expect(queue.push(1), "push 应成功");
    queue.flush();
    expect(queue.push(7), "flush 后 push 应成功");
    int value = 0;
    expect(queue.pop(value) && value == 7, "flush 后 pop 应取回新元素");
}

void testPushTimeoutCounted() {
    vp::core::FrameQueue<int> queue(1);
    expect(queue.push(1), "首次 push 应成功");
    expect(!queue.push(2, milliseconds(20)), "满队列 push 应超时失败");
    expect(queue.getStats().push_timeout_count == 1, "超时应计数 1 次");
}

void testStopWakesBlockedPacketPop() {
    vp::ThreadSafeQueue<int> queue(2);
    expectPromptWake([&queue] {
        int value = 0;
        return queue.pop(value, static_cast<int>(kLongTimeout.count()));
    }, [&queue] { queue.stop(); }, "空包队列 pop 被 stop 唤醒");
    expect(!queue.push(1), "stop 后 push 应失败");
    queue.start();
    expect(queue.push(1), "start 后 push 应成功");
}

void testEofWakesBlockedPacketPop() {
    vp::ThreadSafeQueue<int> queue(2);
    expectPromptWake([&queue] {
        int value = 0;
        return queue.pop(value, static_cast<int>(kLongTimeout.count()));
    }, [&queue] { queue.setEof(true); }, "空包队列 pop 被 EOF 唤醒");
    expect(queue.isEof(), "EOF 标记应已设置");
}

void testStopWakesBlockedPacketPush() {
    vp::ThreadSafeQueue<int> queue(1);
    expect(queue.push(1), "首次 push 应成功");
    expectPromptWake([&queue] { return queue.push(2, static_cast<int>(kLongTimeout.count())); },
                     [&queue] { queue.stop(); }, "满包队列 push 被 stop 唤醒");
}

void testStopKeepsQueuedPacketsUntilDrained() {
    vp::ThreadSafeQueue<int> queue(2);
    expect(queue.push(5), "push 应成功");
    queue.stop();
    int value = 0;
    expect(queue.pop(value, 0) && value == 5, "stop 后仍可取出已入队元素");
    expect(!queue.pop(value, 0), "取空后 pop 应失败");
}

}  // namespace

int main() {
    int cases = 0;
    try {
        std::cout << "[帧队列测试][开始]" << std::endl;
        testFlushWakesBlockedPush();
        ++cases;
        testFlushWakesBlockedPop();
        ++cases;
        testUsableAfterFlush();
        ++cases;
        testPushTimeoutCounted();
        ++cases;
        testStopWakesBlockedPacketPop();
        ++cases;
        testEofWakesBlockedPacketPop();
        ++cases;
        testStopWakesBlockedPacketPush();
        ++cases;
        testStopKeepsQueuedPacketsUntilDrained();
        ++cases;
    } catch (const std::exception& ex) {
        std::cerr << "[帧队列测试][失败] 已通过用例=" << cases << "；原因=" << ex.what() << std::endl;
        return 1;
    }
    std::cout << "[帧队列测试][完成] 结果=通过；用例数=" << cases << std::endl;
    return 0;
}
