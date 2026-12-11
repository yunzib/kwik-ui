#ifndef KWIK_CORE_TASK_QUEUE_H
#define KWIK_CORE_TASK_QUEUE_H
/**
 * @file task_queue.cppm
 * @brief 跨线程任务队列 + MainThreadAwaitable
 *
 * TaskQueue 用于 Worker → Main 线程任务投递。
 * MainThreadAwaitable 用于协程 co_await 切回主线程。
 */

#include "kwik/std_umbrella.h"
#include "kwik/core/wakeup.h"

/**
 * @class TaskQueue
 * @brief 跨线程任务队列
 *
 * Worker 线程通过 post() 投递任务，
 * 主线程在每帧 flush() 中批量消费。
 * 是协程 main_thread awaitable 的底层实现。
 */
class TaskQueue {
public:
    using Task = std::function<void()>;

    TaskQueue() : mainThreadId_(std::this_thread::get_id()) {}

    /** @brief 当前线程是否为队列所属主线程（构造线程） */
    bool isMainThread() const { return std::this_thread::get_id() == mainThreadId_; }

    /**
     * @brief 投递任务到主线程（跨线程安全）
     * @param task 可移动可调用对象
     *
     * 可被任意线程调用。task 将在下一次 flush() 中在主线程执行。
     */
    void post(Task task) {
        {
            std::lock_guard lock(mutex_);
            tasks_.push_back(std::move(task));
        }
        // 锁外唤醒：主循环可能正阻塞在 poll()，eventfd 计数保证不丢唤醒
        wake_.signal();
    }

    /** @brief 主循环 poll 用的唤醒 fd（不可用时 -1） */
    WakeupEvent &wakeup() { return wake_; }
    const WakeupEvent &wakeup() const { return wake_; }

    /**
     * @brief 消费所有 pending 任务（主线程调用）
     *
     * 由 Application::run() 每帧在主循环中调用。
     */
    void flush() {
        decltype(tasks_) pending;
        {
            std::lock_guard lock(mutex_);
            pending.swap(tasks_);
        }
        for (auto& t : pending) {
            if (t) t();
        }
    }

private:
    std::mutex mutex_;
    std::vector<Task> tasks_;
    WakeupEvent wake_;
    std::thread::id mainThreadId_;
};

#if __cplusplus >= 202002L
/**
 * @struct MainThreadAwaitable
 * @brief 协程 awaitable — 从 worker 线程切回主线程（cxx26 糖 = TaskQueue::post）
 *
 * 用法: co_await MainThreadAwaitable(queue);
 * 协程挂起后由主线程在下一帧 flush() 中恢复执行。
 * cxx17 经典构建无协程设施——等价路径为 Scheduler::postMain（post）。
 */
struct MainThreadAwaitable {
    TaskQueue& queue_;

    explicit MainThreadAwaitable(TaskQueue& queue) : queue_(queue) {}

    bool await_ready() const noexcept { return false; }

    void await_suspend(std::coroutine_handle<> h) const noexcept {
        queue_.post([h]() mutable { h.resume(); });
    }

    void await_resume() const noexcept {}
};
#endif    // __cplusplus >= 202002L（awaitable 糖）
#endif // KWIK_CORE_TASK_QUEUE_H
