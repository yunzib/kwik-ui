#ifndef KWIK_CORE_SCHEDULER_H
#define KWIK_CORE_SCHEDULER_H
/**
 * @file scheduler.cppm
 * @brief 异步调度器 — 回调核心（双模式）+ 线程切换 awaitable 工厂（cxx26 糖）
 *
 * 位于 kwik_core 库目标中，与 task_queue / thread_pool 同组，
 * 不存在跨目标 scan-deps 扫描问题。
 *
 * 回调核心（cxx17/cxx26 共用，普通函数零语言门槛）:
 *   Scheduler::postWorker(fn);            // → worker 线程
 *   Scheduler::postMain(fn);              // → 主线程队列
 *   Scheduler::delay(fn, ms);             // → 延时投递主线程
 * cxx26 糖（awaitable 工厂，语义即上述回调）:
 *   co_await Scheduler::thread_pool();    // 切换到 worker 线程
 *   co_await Scheduler::main_thread();    // 切回主线程
 */

#include "kwik/std_umbrella.h"

#include "kwik/core/task_queue.h"
#include "kwik/core/thread_pool.h"
#include "kwik/core/timer.h"

/**
 * @class Scheduler
 * @brief 异步调度器单例
 *
 * 回调核心 postWorker/postMain/delay 双模式共用（cxx17 唯一门面）；
 * cxx26 的 awaitable 工厂是回调核心之上的语法糖——await_suspend 内部
 * 即调用 postWorker/postMain，运行时语义两模式一致。
 * 由 Application::init() 在启动时初始化。
 */
class Scheduler {
public:
    /**
     * @brief 初始化调度器
     * @param pool  线程池引用
     * @param queue 主线程任务队列引用
     */
    static void init(ThreadPool& pool, TaskQueue& queue);

    // ── 回调核心（双模式；cxx17 唯一异步门面）──

    /**
     * @brief 投递闭包到 worker 线程执行
     * @param fn 无参闭包；完成后的回主线程须再经 postMain
     */
    static void postWorker(std::function<void()> fn) { getPool().enqueue(std::move(fn)); }

    /**
     * @brief 投递闭包到主线程队列（事件循环下一轮 flush 执行）
     */
    static void postMain(std::function<void()> fn) { getQueue().post(std::move(fn)); }

    /**
     * @brief 延时投递闭包到主线程（一次性；经 CoreTimer interval 自清）
     * @param fn 回调（主线程执行）
     * @param ms 延时毫秒
     */
    static void delay(std::function<void()> fn, std::uint32_t ms) {
        auto id = std::make_shared<CoreTimer::Id>();
        *id = CoreTimer::setInterval(ms, [fn, id]() {
            CoreTimer::clear(*id);
            fn();
        });
    }

#if __cplusplus >= 202002L
    /**
     * @brief 获取线程池 awaitable（cxx26 糖 = postWorker）
     *
     * 用法: co_await Scheduler::thread_pool();
     * 协程挂起后由 worker 线程恢复。
     */
    static ThreadPoolAwaitable thread_pool() {
        return ThreadPoolAwaitable(getPool());
    }

    /**
     * @brief 获取主线程 awaitable（cxx26 糖 = postMain）
     *
     * 用法: co_await Scheduler::main_thread();
     * 协程挂起后由主线程下一帧 flush() 恢复。
     */
    static MainThreadAwaitable main_thread() {
        return MainThreadAwaitable(getQueue());
    }
#endif    // __cplusplus >= 202002L（awaitable 糖）

private:
    Scheduler() = default;
    static Scheduler& inst();

    static ThreadPool& getPool();
    static TaskQueue& getQueue();

    static ThreadPool* s_pool;
    static TaskQueue* s_queue;
};
#endif // KWIK_CORE_SCHEDULER_H
