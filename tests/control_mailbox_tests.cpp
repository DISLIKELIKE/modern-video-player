#include "core/control_mailbox.h"

#include <atomic>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using vp::core::ControlCommand;
using vp::core::ControlCommandType;
using vp::core::ControlMailbox;
using vp::core::ControlSubmitResult;

void expect(bool condition, const std::string& what) {
    if (!condition) {
        throw std::runtime_error(what);
    }
}

ControlCommand makeCommand(uint64_t id, ControlCommandType type, uint64_t session = 1) {
    return ControlCommand{id, session, type, 0.0, {}};
}

void testRejectWhenFull() {
    ControlMailbox mailbox(2);
    expect(mailbox.submit(makeCommand(1, ControlCommandType::Play)) == ControlSubmitResult::Accepted, "第 1 条应接受");
    expect(mailbox.submit(makeCommand(2, ControlCommandType::Pause)) == ControlSubmitResult::Accepted, "第 2 条应接受");
    expect(mailbox.submit(makeCommand(3, ControlCommandType::Stop)) == ControlSubmitResult::RejectedFull, "满时应拒绝");
    expect(mailbox.size() == 2, "拒绝后队列长度应保持 2");
}

void testRejectAfterClose() {
    ControlMailbox mailbox(4);
    mailbox.close();
    expect(mailbox.submit(makeCommand(1, ControlCommandType::Play)) == ControlSubmitResult::RejectedClosed, "关闭后应拒绝");
    ControlCommand out{};
    expect(!mailbox.waitPop(out, std::chrono::milliseconds(0)), "关闭且空时 waitPop 应返回 false");
}

void testCloseUsesReservedSlot() {
    ControlMailbox mailbox(2);
    mailbox.submit(makeCommand(1, ControlCommandType::Play));
    mailbox.submit(makeCommand(2, ControlCommandType::Pause));
    expect(mailbox.submit(makeCommand(3, ControlCommandType::Close)) == ControlSubmitResult::Accepted, "满时 Close 应使用保留位");
    expect(mailbox.submit(makeCommand(4, ControlCommandType::Close)) == ControlSubmitResult::RejectedFull, "保留位已用时第二个 Close 应拒绝");
    expect(mailbox.submit(makeCommand(5, ControlCommandType::Stop)) == ControlSubmitResult::RejectedFull, "普通命令不得占用保留位");
    ControlCommand out{};
    expect(mailbox.waitPop(out, std::chrono::milliseconds(0)) && out.command_id == 3, "保留位中的 Close 应位于队首");
}

void testMultipleCloseLastFirst() {
    ControlMailbox mailbox(4);
    mailbox.submit(makeCommand(1, ControlCommandType::Play));
    mailbox.submit(makeCommand(2, ControlCommandType::Close));
    mailbox.submit(makeCommand(3, ControlCommandType::Close));
    ControlCommand out{};
    expect(mailbox.waitPop(out, std::chrono::milliseconds(0)) && out.command_id == 3, "后提交的 Close 先取出");
    expect(mailbox.waitPop(out, std::chrono::milliseconds(0)) && out.command_id == 2, "先提交的 Close 其次");
    expect(mailbox.waitPop(out, std::chrono::milliseconds(0)) && out.command_id == 1, "普通命令最后");
}

void testRejectStaleSession() {
    ControlMailbox mailbox(4);
    mailbox.setCurrentSession(5);
    expect(mailbox.submit(makeCommand(1, ControlCommandType::Seek, 4)) == ControlSubmitResult::RejectedStaleSession, "旧会话应拒绝");
    expect(mailbox.submit(makeCommand(2, ControlCommandType::Seek, 5)) == ControlSubmitResult::Accepted, "当前会话应接受");
    expect(mailbox.submit(makeCommand(3, ControlCommandType::Open, 6)) == ControlSubmitResult::Accepted, "新会话应接受");
    expect(mailbox.size() == 2, "只应有 2 条入队");
}

void testCloseJumpsQueue() {
    ControlMailbox mailbox(4);
    mailbox.submit(makeCommand(1, ControlCommandType::Play));
    mailbox.submit(makeCommand(2, ControlCommandType::Seek));
    mailbox.submit(makeCommand(3, ControlCommandType::Close));
    ControlCommand out{};
    expect(mailbox.waitPop(out, std::chrono::milliseconds(0)) && out.command_id == 3, "Close 应位于队首");
    expect(mailbox.waitPop(out, std::chrono::milliseconds(0)) && out.command_id == 1, "其后为原顺序第 1 条");
    expect(mailbox.waitPop(out, std::chrono::milliseconds(0)) && out.command_id == 2, "其后为原顺序第 2 条");
}

void testCloseWakesWaiter() {
    ControlMailbox mailbox(4);
    std::atomic<bool> entered{false};
    std::atomic<bool> popped{true};
    std::atomic<long long> waited_ms{0};
    std::thread waiter([&] {
        ControlCommand out{};
        entered.store(true);
        const auto begin = std::chrono::steady_clock::now();
        popped.store(mailbox.waitPop(out, std::chrono::seconds(10)));
        waited_ms.store(std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - begin).count());
    });
    while (!entered.load()) {
        std::this_thread::yield();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    mailbox.close();
    waiter.join();
    expect(!popped.load(), "被 close 唤醒的 waitPop 应返回 false");
    expect(waited_ms.load() < 5000, "close 应及时唤醒等待者，实际等待=" + std::to_string(waited_ms.load()) + "ms");
}

void testClosePendingOrder() {
    ControlMailbox mailbox(8);
    mailbox.submit(makeCommand(1, ControlCommandType::Open));
    mailbox.submit(makeCommand(2, ControlCommandType::Play));
    mailbox.submit(makeCommand(3, ControlCommandType::Close));
    mailbox.submit(makeCommand(4, ControlCommandType::Seek));
    mailbox.submit(makeCommand(5, ControlCommandType::Stop));
    const std::vector<ControlCommand> pending = mailbox.close();
    std::vector<uint64_t> ids;
    for (const auto& command : pending) {
        ids.push_back(command.command_id);
    }
    expect(ids == std::vector<uint64_t>{1, 2, 4, 5}, "剩余命令应按入队顺序返回且不含 Close");
    expect(mailbox.size() == 0, "close 后队列应为空");
}

}  // namespace

int main() {
    int cases = 0;
    try {
        std::cout << "[控制邮箱测试][开始]" << std::endl;
        testRejectWhenFull();
        ++cases;
        testRejectAfterClose();
        ++cases;
        testRejectStaleSession();
        ++cases;
        testCloseJumpsQueue();
        ++cases;
        testCloseWakesWaiter();
        ++cases;
        testClosePendingOrder();
        ++cases;
        testCloseUsesReservedSlot();
        ++cases;
        testMultipleCloseLastFirst();
        ++cases;
    } catch (const std::exception& ex) {
        std::cerr << "[控制邮箱测试][失败] 已通过用例=" << cases << "；原因=" << ex.what() << std::endl;
        return 1;
    }
    std::cout << "[控制邮箱测试][完成] 结果=通过；用例数=" << cases << std::endl;
    return 0;
}
