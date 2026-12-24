/**
 * @file scheduler.cpp
 * @brief Scheduler 实现
 */

#include "kwik/core/scheduler.h"

#include "kwik/core/log.h"

#include "kwik/std_umbrella.h"

ThreadPool* Scheduler::s_pool = nullptr;
TaskQueue* Scheduler::s_queue = nullptr;

static Scheduler* s_instance = nullptr;

Scheduler& Scheduler::inst() {
    if (!s_instance) s_instance = new Scheduler();
    return *s_instance;
}

void Scheduler::init(ThreadPool& pool, TaskQueue& queue) {
    s_pool = &pool;
    s_queue = &queue;
    inst();
}

ThreadPool& Scheduler::getPool() {
    if (s_pool) return *s_pool;
    // 未 init 误用（如独立单测直接 postWorker）：给一次性告警并退回进程级
    // 惰性默认线程池，避免空指针解引用崩溃。
    static std::once_flag warnOnce;
    std::call_once(warnOnce, [] {
        Log::warn("Scheduler 未初始化：postWorker/thread_pool 使用惰性默认线程池（应先调用 Scheduler::init）");
    });
    static ThreadPool fallback;
    return fallback;
}

TaskQueue& Scheduler::getQueue() {
    if (s_queue) return *s_queue;
    // 同上：未 init 时退回惰性默认队列（任务无主循环 flush，仅作误用安全兜底）
    static std::once_flag warnOnce;
    std::call_once(warnOnce, [] {
        Log::warn("Scheduler 未初始化：postMain/main_thread 使用惰性默认队列（应先调用 Scheduler::init）");
    });
    static TaskQueue fallback;
    return fallback;
}
