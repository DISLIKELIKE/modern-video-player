#include "core/control_mailbox.h"

#include "logger.h"

#include <algorithm>
#include <utility>

namespace vp::core {

ControlMailbox::ControlMailbox(std::size_t capacity) : capacity_(std::max<std::size_t>(capacity, 1)) {}

ControlSubmitResult ControlMailbox::submit(ControlCommand command) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (closed_) {
        lock.unlock();
        LOG_WARNING("[控制邮箱][CommandId=" << command.command_id << "][提交] 命令被拒绝；类型="
                    << controlCommandTypeName(command.type) << "；结果=跳过；原因=邮箱已关闭");
        return ControlSubmitResult::RejectedClosed;
    }
    if (command.session_id < current_session_) {
        const uint64_t current = current_session_;
        lock.unlock();
        LOG_WARNING("[控制邮箱][CommandId=" << command.command_id << "][提交] 命令被拒绝；类型="
                    << controlCommandTypeName(command.type) << "；会话=" << command.session_id
                    << "；当前会话=" << current << "；结果=跳过；原因=旧会话");
        return ControlSubmitResult::RejectedStaleSession;
    }
    const bool is_close = command.type == ControlCommandType::Close;
    // Close 额外保留 1 个位置，保证队列满时仍能关闭。
    const std::size_t limit = is_close ? capacity_ + 1 : capacity_;
    if (queue_.size() >= limit) {
        lock.unlock();
        LOG_WARNING("[控制邮箱][CommandId=" << command.command_id << "][提交] 命令被拒绝；类型="
                    << controlCommandTypeName(command.type) << "；容量=" << capacity_
                    << "；结果=跳过；原因=队列已满");
        return ControlSubmitResult::RejectedFull;
    }

    if (is_close) {
        queue_.push_front(std::move(command));
    } else {
        queue_.push_back(std::move(command));
    }
    lock.unlock();
    not_empty_.notify_one();
    return ControlSubmitResult::Accepted;
}

bool ControlMailbox::waitPop(ControlCommand& out, std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (!not_empty_.wait_for(lock, timeout, [this] { return closed_ || !queue_.empty(); })) {
        return false;
    }
    if (queue_.empty()) {
        return false;
    }
    out = std::move(queue_.front());
    queue_.pop_front();
    return true;
}

void ControlMailbox::setCurrentSession(uint64_t session_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    current_session_ = session_id;
}

std::vector<ControlCommand> ControlMailbox::close() {
    std::vector<ControlCommand> pending;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        closed_ = true;
        pending.reserve(queue_.size());
        for (auto& command : queue_) {
            if (command.type != ControlCommandType::Close) {
                pending.push_back(std::move(command));
            }
        }
        queue_.clear();
    }
    not_empty_.notify_all();
    LOG_INFO("[控制邮箱][关闭] 邮箱已关闭并唤醒等待者；未执行命令数=" << pending.size() << "；结果=成功");
    return pending;
}

std::size_t ControlMailbox::size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.size();
}

const char* controlCommandTypeName(ControlCommandType type) {
    switch (type) {
    case ControlCommandType::Open:
        return "Open";
    case ControlCommandType::Play:
        return "Play";
    case ControlCommandType::Pause:
        return "Pause";
    case ControlCommandType::Seek:
        return "Seek";
    case ControlCommandType::Stop:
        return "Stop";
    case ControlCommandType::Close:
        return "Close";
    }
    return "Unknown";
}

}  // namespace vp::core
