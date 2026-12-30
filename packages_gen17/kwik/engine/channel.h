#ifndef KWIK_ENGINE_CHANNEL_H
#define KWIK_ENGINE_CHANNEL_H
/**
 * @file channel.cppm
 * @brief Channel — JS↔C++ 双向通信通道
 *
 * 4 个对称 API:
 *   send/on:     双向通知（fire-and-forget）
 *   call/handle: 双向请求-响应（Promise）
 *
 * 协程调度:
 *   co_await Channel::thread_pool();    // → worker 线程
 *   co_await Channel::main_thread();    // → 主线程
 *
 * 定时器:
 *   co_await Channel::timeout(ms);      // 延时
 */


#include "quickjs.h"

#include "kwik/std_umbrella.h"

#include "kwik/core/scheduler.h"
#include "kwik/core/task_queue.h"
#include "kwik/core/thread_pool.h"
#include "kwik/core/log.h"

// ────────────────────────────────────────────────────────────────
// TimeoutAwaitable — 在 Channel 类之前定义，供 timeout() 返回
// （cxx26 糖 = Channel::setTimeout；cxx17 经典构建无协程设施）
// ────────────────────────────────────────────────────────────────

#if __cplusplus >= 202002L
/** @brief Channel 关闭/重载取消挂起 timeout 协程时的正常收场异常
 *
 * CoroTask::promise_type 捕获此异常后不再回写响应（旧 ctx 已进入关闭流程），
 * 让协程帧经 final_suspend 正常析构，避免残留协程帧泄漏。
 */
struct ChannelShutdownCancelled final : std::runtime_error {
    ChannelShutdownCancelled() : std::runtime_error("Channel shutdown while awaiting timeout") {}
};

/** @brief 超时 awaitable */
struct TimeoutAwaitable {
    std::uint32_t ms_;

    explicit TimeoutAwaitable(std::uint32_t ms) : ms_(ms) {}

    bool await_ready() const noexcept { return ms_ == 0; }

    /** @brief 挂起协程并注册可取消定时器（实现在 channel.cpp） */
    void await_suspend(std::coroutine_handle<> h) noexcept;

    /** @brief 正常唤醒直接返回；Channel::shutdown 强制取消时抛出关闭异常 */
    void await_resume();

private:
    // 与 Channel 取消登记共享的协程状态（类型细节留在 channel.cpp，避免导出实现）
    std::shared_ptr<void> state_;
};
#endif    // __cplusplus >= 202002L（awaitable 糖）

// ────────────────────────────────────────────────────────────────
// Channel 类
// ────────────────────────────────────────────────────────────────

class Channel {
public:
    /** @brief 通用数据类型（不暴露 JSValue） */
    struct Data {
        std::variant<std::monostate, bool, std::int64_t, double, std::string> _data;
        Data() = default;
        Data(bool v) : _data(v) {}
        Data(std::int64_t v) : _data(v) {}
        Data(double v) : _data(v) {}
        Data(const std::string &v) : _data(v) {}
        Data(const char *v) : _data(std::string(v)) {}
        Data(std::variant<std::monostate, bool, std::int64_t, double, std::string> v) : _data(std::move(v)) {}

        bool isNull() const { return std::holds_alternative<std::monostate>(_data); }
        bool isBool() const { return std::holds_alternative<bool>(_data); }
        bool isInt() const { return std::holds_alternative<std::int64_t>(_data); }
        bool isNumber() const { return std::holds_alternative<double>(_data); }
        bool isString() const { return std::holds_alternative<std::string>(_data); }

        bool asBool() const { return std::get<bool>(_data); }
        std::int64_t asInt() const { return std::get<std::int64_t>(_data); }
        double asNumber() const { return std::get<double>(_data); }
        std::string_view asString() const { return std::get<std::string>(_data); }
    };

    using Responder = std::function<void(const Data &)>;
    using TimerId = std::uint64_t;

    // ────────────────────────────────────────────────────────────
    // CoroTask — 协程 handler 返回类型（自动 respond + 自动析构）
    // （cxx26 糖；cxx17 异步 handler 走 Responder 回调版 handle 重载）
    // ────────────────────────────────────────────────────────────
#if __cplusplus >= 202002L
    /**
     * @brief 协程 handler 返回类型
     *
     * 用法:
     *   Channel::handle("topic", [](const Data& d) -> Channel::CoroTask {
     *       co_await Channel::thread_pool();          // → worker
     *       co_await Channel::main_thread();          // → 主线程
     *       co_return Data(result);                   // 自动 respond
     *   });
     */
    struct CoroTask {
        struct promise_type {
            Data result_;
            Responder respond_;
            bool cancelled_ = false;    // Channel::shutdown 取消：跳过 respond 直接析构

            CoroTask get_return_object() { return CoroTask(std::coroutine_handle<promise_type>::from_promise(*this)); }
            std::suspend_never initial_suspend() noexcept { return {}; }

            struct FinalAwaiter {
                bool await_ready() noexcept { return false; }
                void await_suspend(std::coroutine_handle<promise_type> h) noexcept {
                    auto &p = h.promise();
                    if (!p.cancelled_ && p.respond_) p.respond_(std::move(p.result_));
                    h.destroy();    // ← 协程帧自销毁（fire-and-forget）
                }
                void await_resume() noexcept {}
            };

            FinalAwaiter final_suspend() noexcept { return {}; }
            void return_value(Data v) { result_ = std::move(v); }
            // 协程体内异常统一收场（错误日志），不再终止进程；
            // ChannelShutdownCancelled 是 shutdown 的正常取消，不记错误、不回写响应。
            void unhandled_exception() {
                try {
                    throw;
                } catch (const ChannelShutdownCancelled &) {
                    cancelled_ = true;
                } catch (const std::exception &e) {
                    Log::error("channel 协程异常收场: {}", e.what());
                } catch (...) {
                    Log::error("channel 协程异常收场: 未知异常");
                }
            }

            void setResponder(Responder r) { respond_ = std::move(r); }
        };

        using Handle = std::coroutine_handle<promise_type>;
        Handle handle_;

        explicit CoroTask(Handle h) : handle_(h) {}
        CoroTask(CoroTask &&o) noexcept : handle_(o.handle_) { o.handle_ = nullptr; }
        ~CoroTask() {
            if (handle_) handle_.destroy();
        }
        CoroTask(const CoroTask &) = delete;
        CoroTask &operator=(const CoroTask &) = delete;

        Handle release() noexcept {
            Handle h = handle_;
            handle_ = nullptr;
            return h;
        }
    };
#endif    // __cplusplus >= 202002L（CoroTask 糖）

    // ═══════════════════════════════════════════════════════════
    // C++ → JS 通知（跨线程安全）
    // ═══════════════════════════════════════════════════════════

    static void send(const std::string &topic);
    static void send(const std::string &topic, bool data);
    static void send(const std::string &topic, std::int64_t data);
    static void send(const std::string &topic, double data);
    static void send(const std::string &topic, const std::string &data);
    static void send(const std::string &topic, const char *data);

    // ═══════════════════════════════════════════════════════════
    // C++ handler 注册（接收 JS 通知 / 响应 JS call）
    // ═══════════════════════════════════════════════════════════

    static void on(const std::string &topic, std::function<void(const Data &)> handler);

    /** @brief 同步 handler */
    static void handle(const std::string &topic, std::function<Data(const Data &)> handler);

    /** @brief 异步 handler（Responder 回调）——双模式异步 handler 唯一门面 */
    static void handle(const std::string &topic, std::function<void(const Data &, Responder)> handler);

#if __cplusplus >= 202002L
    /** @brief 协程 handler（返回 CoroTask，自动 respond）——糖 = Responder 回调版 */
    template <typename F>
        requires std::same_as<std::invoke_result_t<F, const Data &>, CoroTask>
    static void handle(const std::string &topic, F &&handler) {
        auto &ch = inst();
        std::lock_guard lock(ch.handlerMutex_);
        ch.asyncHandleHandlers_[topic] = [h = std::forward<F>(handler)](const Data &d, Responder respond) {
            auto task = h(d);
            auto handle = task.release();
            handle.promise().setResponder(std::move(respond));
        };
    }
#endif    // __cplusplus >= 202002L（CoroTask 糖）

    // ═══════════════════════════════════════════════════════════
    // 定时器
    // ═══════════════════════════════════════════════════════════

    static TimerId setTimeout(std::uint32_t ms, std::function<void()> task);
    /** @brief 周期定时器：每 ms 重复触发（帧驱动，flush 时消费）；与 setTimeout 同 id 空间，clearTimeout 取消 */
    static TimerId setInterval(std::uint32_t ms, std::function<void()> task);
    static void clearTimeout(TimerId id);

    /**
     * @brief 距最近 Channel 定时器到期的毫秒数（主循环 idle 阻塞用，只读）
     * @return 0=已到期；-1=无定时器。已取消但尚未 flush 的条目忽略
     */
    static std::int64_t nextTimerDelayMs();

    /** @brief 测试观测面：取消集合条目数（已触发 id no-op 回归锁；生产零调用） */
    static std::size_t cancelledTimerCount();

#if __cplusplus >= 202002L
    // ═══════════════════════════════════════════════════════════
    // 超时 awaitable（糖 = setTimeout）
    // ═══════════════════════════════════════════════════════════

    static TimeoutAwaitable timeout(std::uint32_t ms);

    // ═══════════════════════════════════════════════════════════
    // 协程调度（转发到 Scheduler；糖 = postWorker / postMain）
    // ═══════════════════════════════════════════════════════════

    /** @brief 切换到 worker 线程（协程 awaitable） */
    static ThreadPoolAwaitable thread_pool() { return Scheduler::thread_pool(); }

    /** @brief 切回主线程（协程 awaitable） */
    static MainThreadAwaitable main_thread() { return Scheduler::main_thread(); }
#endif    // __cplusplus >= 202002L（awaitable 糖）

    // ═══════════════════════════════════════════════════════════
    // 框架 API（供 Application 和 bindings.cpp 调用）
    // ═══════════════════════════════════════════════════════════
    /** @brief 释放所有 C++ 持有的 JSValue（关闭时由 Application 调用） */
    static void shutdown(JSContext *ctx);
    /**
     * @brief 初始化 Channel
     * @param ctx              QuickJS 上下文
     * @param postToMain       任务投递函数：将 task 投递到主线程执行
     * @param mainThreadQueue  主线程 TaskQueue（供 getMainThreadQueue 使用）
     */
    static void init(JSContext *ctx, std::function<void(std::function<void()>)> postToMain,
                     TaskQueue *mainThreadQueue = nullptr);

    /** @brief 每帧 flush（消费 dispatch 队列 + 帧合并 + 通知 JS + 定时器） */
    static void flush(JSContext *ctx);

    /** @brief 投递任务到主线程（跨线程安全，给 TimeoutAwaitable 等用） */
    static void postToMain(std::function<void()> task);

    /** @brief 获取主线程任务队列（用于手动投递） */
    static TaskQueue &getMainThreadQueue();

    /** @brief 主线程队列是否可用（headless / 无 Channel::init 时为 false——
     *         跨线程投递方据此跳过，而非解引用空指针） */
    static bool hasMainThreadQueue();

    // ── JS native 入口 ──
    static void jsSend(JSContext *ctx, const char *topic, JSValueConst data);
    static void jsOn(JSContext *ctx, const char *topic, JSValue handler);
    static JSValue jsCall(JSContext *ctx, const char *topic, JSValueConst data);
    /// 注册 C++→JS 调用处理器（同函数同 topic 去重）。跨 rebuild 新建的
    /// 闭包指针不同、不去重——注册应写在模块顶层/组件工厂外（JS 侧约定）
    static void jsHandle(JSContext *ctx, const char *topic, JSValue handler);
    /// 注销 on 注册的 JS handler（按 JS 值身份匹配首个命中项）
    static void jsOff(JSContext *ctx, const char *topic, JSValue handler);

private:
#if __cplusplus >= 202002L
    friend struct TimeoutAwaitable;
#endif
    Channel() = default;
    ~Channel();
    Channel(const Channel &) = delete;
    Channel &operator=(const Channel &) = delete;
    static Channel &inst();

#if __cplusplus >= 202002L
    /// @brief 登记等待中的 timeout 协程状态（弱引用，正常超时后自动过期）
    void registerTimeoutAwaiter(const std::shared_ptr<void> &state);
    std::mutex timeoutAwaiterMutex_;
    std::vector<std::weak_ptr<void>> timeoutAwaiters_;
#endif

    struct DispatchValue {
        std::variant<std::monostate, bool, std::int64_t, double, std::string> data;
    };
    struct QueueEntry {
        enum Type { Send, ResolveCall } type;
        std::string topic;
        std::uint64_t callId;
        DispatchValue value;
    };
    std::mutex queueMutex_;
    std::vector<QueueEntry> queue_;

    std::unordered_map<std::string, std::vector<std::function<void(const Data &)>>> onHandlers_;
    std::unordered_map<std::string, std::function<Data(const Data &)>> syncHandleHandlers_;
    std::unordered_map<std::string, std::function<void(const Data &, Responder)>> asyncHandleHandlers_;

    std::unordered_map<std::string, std::vector<JSValue>> jsOnHandlers_;
    std::unordered_map<std::string, std::vector<JSValue>> jsCallHandlers_;

    struct PendingCall {
        JSContext *ctx;
        JSValue resolve;
        JSValue reject;
    };
    std::mutex callMutex_;
    std::uint64_t nextCallId_ = 1;
    std::unordered_map<std::uint64_t, PendingCall> pendingCalls_;

    struct MergedEntry {
        JSValue data;
        bool hasPending = false;
    };
    std::unordered_map<std::string, MergedEntry> merged_;

    struct TimerEntry {
        std::uint64_t id;
        std::uint64_t fireTimeMs;
        std::function<void()> task;
        std::uint32_t intervalMs = 0;    // >0 = 周期定时器（setInterval）：执行后按此间隔重排
        bool operator>(const TimerEntry &o) const { return fireTimeMs > o.fireTimeMs; }
    };
    std::mutex timerMutex_;
    std::uint64_t nextTimerId_ = 1;
    std::priority_queue<TimerEntry, std::vector<TimerEntry>, std::greater<>> timers_;
    std::unordered_set<std::uint64_t> cancelledTimers_;
    // 仍在堆中的定时器 id：clearTimeout 只对存活 id 记取消——已触发/不
    // 存在的 id 不落 cancelledTimers_（否则集合无界增长）
    std::unordered_set<std::uint64_t> liveTimers_;

    // 跨线程投递状态（s_mainMutex 保护 s_postToMain / ctx / generation /
    // queue 指针：worker 线程 postToMain 与主线程 init/shutdown 并发）
    std::mutex handlerMutex_;    // 保护 C++/JS handler 表（快照后锁外调用）
    static std::mutex s_mainMutex;
    static std::function<void(std::function<void()>)> s_postToMain;
    static TaskQueue *s_mainThreadQueue;
    static JSContext *s_mainCtx;
    static std::uint64_t s_mainGeneration;
    /// 当前主线程投递世代（Channel::init/shutdown 递增；异步 responder 捕获后校验）
    static std::uint64_t currentMainGeneration();
    /// 捕获的 (generation, ctx) 是否仍是当前有效主线程上下文（HMR 后旧任务丢弃）
    static bool isMainContextAlive(std::uint64_t generation, JSContext *ctx);

    Data jsToData(JSContext *ctx, JSValueConst v) const;
    JSValue dataToJS(JSContext *ctx, const Data &d) const;
    std::uint64_t nextCallId();
    std::uint64_t currentMs() const;
    void resolveCall(std::uint64_t callId, JSValueConst result);
    /// 以 reason 拒绝 pendingCall 的 Promise（参数所有权归被调方，与 resolveCall 一致）
    void rejectCall(std::uint64_t callId, JSValueConst reason);
};
#endif // KWIK_ENGINE_CHANNEL_H
