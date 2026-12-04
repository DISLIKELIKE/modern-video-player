#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace vp::core {

enum class ControlCommandType { Open, Play, Pause, Seek, Stop, Close };
enum class ControlSubmitResult { Accepted, RejectedFull, RejectedClosed, RejectedStaleSession };
enum class ControlCompletion { Completed, Rejected, Cancelled, Failed };

struct ControlCommand {
    uint64_t command_id;
    uint64_t session_id;
    ControlCommandType type;
    double seek_seconds{0.0};
    std::string path;
};

struct ControlResult {
    uint64_t command_id;
    uint64_t session_id;
    ControlCompletion completion;
    int error_code{0};
};

// 有界控制命令邮箱原型：多生产者提交、单消费者取出；尚未接入播放流程。
class ControlMailbox {
public:
    explicit ControlMailbox(std::size_t capacity);

    ControlMailbox(const ControlMailbox&) = delete;
    ControlMailbox& operator=(const ControlMailbox&) = delete;

    ControlSubmitResult submit(ControlCommand command);
    bool waitPop(ControlCommand& out, std::chrono::milliseconds timeout);
    void setCurrentSession(uint64_t session_id);
    // 返回的命令由调用方回执 Cancelled。
    std::vector<ControlCommand> close();
    std::size_t size() const;

private:
    const std::size_t capacity_;
    mutable std::mutex mutex_;
    std::condition_variable not_empty_;
    std::deque<ControlCommand> queue_;
    uint64_t current_session_{0};
    bool closed_{false};
};

const char* controlCommandTypeName(ControlCommandType type);

}  // namespace vp::core
