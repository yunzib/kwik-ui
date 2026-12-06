#ifndef KWIK_CORE_COROUTINE_H
#define KWIK_CORE_COROUTINE_H
#include "kwik/std_umbrella.h"

// 全文件协程设施（cxx26 糖层）：Task<T> = co_return/finally 的协程返回
// 包装。cxx17 语言无协程，经典 TU 本模块为空——异步经 Scheduler 回调核心
// （postWorker/postMain/delay）与 Channel::setTimeout（双模式门面）。
#if __cplusplus >= 202002L

/**
 * @class Task
 * @brief 协程返回类型，支持 co_return 和 finally 回调
 *
 * 用法:
 *   Task<int> asyncWork() {
 *       co_await some_awaitable;
 *       co_return 42;
 *   }
 *   auto t = asyncWork();
 *   t.finally([](int r) { print(r); });
 *
 * @tparam T 返回值类型
 */
template<typename T>
class Task {
public:
    struct promise_type {
        T result_;
        std::function<void(T&&)> onDone_;
        std::coroutine_handle<> continuation_ = nullptr;

        Task get_return_object() {
            return Task(std::coroutine_handle<promise_type>::from_promise(*this));
        }
        std::suspend_never initial_suspend() const noexcept { return {}; }

        struct FinalAwaiter {
            bool await_ready() const noexcept { return false; }
            void await_suspend(std::coroutine_handle<promise_type> h) noexcept {
                if (h.promise().onDone_) h.promise().onDone_(std::move(h.promise().result_));
                if (h.promise().continuation_) h.promise().continuation_.resume();
            }
            void await_resume() const noexcept {}
        };

        FinalAwaiter final_suspend() noexcept { return {}; }
        void return_value(T v) { result_ = std::move(v); }
        void unhandled_exception() { std::terminate(); }
    };

    using Handle = std::coroutine_handle<promise_type>;
    explicit Task(Handle h) : handle_(h) {}
    Task(Task&& o) noexcept : handle_(o.handle_) { o.handle_ = nullptr; }
    Task& operator=(Task&& o) noexcept {
        if (this != &o) { if (handle_) handle_.destroy(); handle_ = o.handle_; o.handle_ = nullptr; }
        return *this;
    }
    ~Task() { if (handle_) handle_.destroy(); }
    Task(const Task&) = delete;
    Task& operator=(const Task&) = delete;

    void finally(std::function<void(T&&)> cb) {
        if (handle_) handle_.promise().onDone_ = std::move(cb);
    }

    bool await_ready() const noexcept { return false; }
    void await_suspend(std::coroutine_handle<> h) noexcept { handle_.promise().continuation_ = h; }
    T await_resume() { return std::move(handle_.promise().result_); }

private:
    Handle handle_ = nullptr;
};

/**
 * @brief Task<void> 特化
 * 注意：显式特化不能带 export（随主模板一并导出；GCC 按标准拒绝，Clang 曾放行）
 */
template<>
class Task<void> {
public:
    struct promise_type {
        std::function<void()> onDone_;
        std::coroutine_handle<> continuation_ = nullptr;

        Task get_return_object() {
            return Task(std::coroutine_handle<promise_type>::from_promise(*this));
        }
        std::suspend_never initial_suspend() const noexcept { return {}; }

        struct FinalAwaiter {
            bool await_ready() const noexcept { return false; }
            void await_suspend(std::coroutine_handle<promise_type> h) noexcept {
                if (h.promise().onDone_) h.promise().onDone_();
                if (h.promise().continuation_) h.promise().continuation_.resume();
            }
            void await_resume() const noexcept {}
        };

        FinalAwaiter final_suspend() noexcept { return {}; }
        void return_void() {}
        void unhandled_exception() { std::terminate(); }
    };

    using Handle = std::coroutine_handle<promise_type>;
    explicit Task(Handle h) : handle_(h) {}
    Task(Task&& o) noexcept : handle_(o.handle_) { o.handle_ = nullptr; }
    Task& operator=(Task&& o) noexcept {
        if (this != &o) { if (handle_) handle_.destroy(); handle_ = o.handle_; o.handle_ = nullptr; }
        return *this;
    }
    ~Task() { if (handle_) handle_.destroy(); }
    Task(const Task&) = delete;
    Task& operator=(const Task&) = delete;

    void finally(std::function<void()> cb) {
        if (handle_) handle_.promise().onDone_ = std::move(cb);
    }

    bool await_ready() const noexcept { return false; }
    void await_suspend(std::coroutine_handle<> h) noexcept { handle_.promise().continuation_ = h; }
    void await_resume() {}

private:
    Handle handle_ = nullptr;
};

#endif    // __cplusplus >= 202002L（协程糖层）
#endif // KWIK_CORE_COROUTINE_H
