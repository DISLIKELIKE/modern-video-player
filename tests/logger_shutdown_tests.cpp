#include <atomic>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "logger.h"

namespace {
constexpr int kThreads = 8;
// Bounded per-thread volume keeps console output small while still overlapping shutdown.
constexpr int kMessagesPerThread = 5000;
}  // namespace

int main() {
    std::atomic<int> ready{0};
    std::atomic<bool> go{false};
    std::atomic<long long> written{0};

    vp::Logger::init();
    std::vector<std::thread> writers;
    writers.reserve(kThreads);
    for (int t = 0; t < kThreads; ++t) {
        writers.emplace_back([t, &ready, &go, &written] {
            ready.fetch_add(1);
            while (!go.load()) {
                std::this_thread::yield();
            }
            for (int i = 0; i < kMessagesPerThread; ++i) {
                vp::Logger::log(vp::LogSeverity::Info, "TEST",
                                "[日志关闭测试] 线程=" + std::to_string(t) + "；序号=" + std::to_string(i));
                written.fetch_add(1);
            }
        });
    }

    while (ready.load() < kThreads) {
        std::this_thread::yield();
    }
    go.store(true);
    while (written.load() < kThreads * 50) {
        std::this_thread::yield();
    }
    const long long before_shutdown = written.load();
    vp::Logger::shutdown();
    for (auto& writer : writers) {
        writer.join();
    }
    vp::Logger::shutdown();

    vp::Logger::info("logger-shutdown-check.after_shutdown_marker");
    const long long total = written.load();
    const bool overlapped = before_shutdown > 0 && before_shutdown < total;
    std::cout << "logger-shutdown-check.written=" << total << std::endl;
    std::cout << "logger-shutdown-check.before_shutdown=" << before_shutdown << std::endl;
    std::cout << "logger-shutdown-check.overlapped=" << (overlapped ? "true" : "false") << std::endl;
    const bool pass = total == static_cast<long long>(kThreads) * kMessagesPerThread;
    std::cout << "logger-shutdown-check.result=" << (pass ? "PASS" : "FAIL") << std::endl;
    return pass ? 0 : 1;
}
