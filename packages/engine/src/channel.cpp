/**
 * @file channel.cpp
 * @brief Channel 实现 — JS↔C++ 双向通信通道
 */

module;

#include "quickjs.h"

module kwik.engine.channel;
import kwik.core.log;
import kwik.engine.js_value;    // js_log_pending_exception（统一异常栈日志）

import std;

// ═══════════════════════════════════════════════════════════════════════════
// 静态成员
// ═══════════════════════════════════════════════════════════════════════════

static Channel *s_instance = nullptr;
std::mutex Channel::s_mainMutex;
std::function<void(std::function<void()>)> Channel::s_postToMain;
TaskQueue* Channel::s_mainThreadQueue = nullptr;
JSContext *Channel::s_mainCtx = nullptr;
std::uint64_t Channel::s_mainGeneration = 0;

// ═══════════════════════════════════════════════════════════════════════════
// 单例
// ═══════════════════════════════════════════════════════════════════════════

Channel &Channel::inst() {
    if (!s_instance) s_instance = new Channel();
    return *s_instance;
}

Channel::~Channel() {
    if (s_instance == this) s_instance = nullptr;
}

void Channel::postToMain(std::function<void()> task) {
    // 拷贝投递器后在锁外调用：避免投递器内同步执行任务时死锁
    std::function<void(std::function<void()>)> poster;
    {
        std::lock_guard lock(s_mainMutex);
        poster = s_postToMain;
    }
    if (poster) poster(std::move(task));
}

TaskQueue& Channel::getMainThreadQueue() {
    std::lock_guard lock(s_mainMutex);
    return *s_mainThreadQueue;
}

bool Channel::hasMainThreadQueue() {
    std::lock_guard lock(s_mainMutex);
    return s_mainThreadQueue != nullptr;
}

std::uint64_t Channel::currentMainGeneration() {
    std::lock_guard lock(s_mainMutex);
    return s_mainGeneration;
}

bool Channel::isMainContextAlive(std::uint64_t generation, JSContext *ctx) {
    if (!ctx) return false;
    std::lock_guard lock(s_mainMutex);
    return generation == s_mainGeneration && ctx == s_mainCtx;
}

// ═══════════════════════════════════════════════════════════════════════════
// 初始化 / flush
// ═══════════════════════════════════════════════════════════════════════════
void Channel::init(JSContext* ctx,
                   std::function<void(std::function<void()>)> postToMain,
                   TaskQueue* mainThreadQueue) {
    {
        std::lock_guard lock(s_mainMutex);
        ++s_mainGeneration;
        s_mainCtx = ctx;
        s_postToMain = std::move(postToMain);
        s_mainThreadQueue = mainThreadQueue;
    }
    inst();
    Log::info("Channel initialized");
}

void Channel::flush(JSContext *ctx) {
    auto &ch = inst();

    // ── 1. 消费 dispatch 队列（帧合并）──
    {
        std::lock_guard lock(ch.queueMutex_);
        if (ch.queue_.empty()) goto check_timers;

        // 释放上一帧合并残留的 JSValue（clear 不释放裸 JSValue）
        for (auto &[topic, merged] : ch.merged_) {
            if (merged.hasPending) JS_FreeValue(ctx, merged.data);
        }

        ch.merged_.clear();
        for (auto &entry : ch.queue_) {
            if (entry.type == QueueEntry::Send) {
                MergedEntry &m = ch.merged_[entry.topic];
                if (m.hasPending) JS_FreeValue(ctx, m.data);    // 同帧同 topic 覆盖前释放旧值，防泄漏
                m.data = ch.dataToJS(ctx, Data(entry.value.data));
                m.hasPending = true;
            } else if (entry.type == QueueEntry::ResolveCall) {
                ch.resolveCall(entry.callId, ch.dataToJS(ctx, Data(entry.value.data)));
            }
        }
        ch.queue_.clear();
    }

    // ── 2. 通知 JS on handlers ──
    for (auto &[topic, merged] : ch.merged_) {
        if (!merged.hasPending) continue;
        // 快照（Dup）后再迭代：handler 内再 channel.on 同 topic 会 push_back
        // 扩容，直接迭代原容器即迭代器失效；Dup 保证快照期间即使条目被
        // off 移除释放，快照引用仍有效
        std::vector<JSValue> snapshot;
        {
            std::lock_guard lock(ch.handlerMutex_);
            auto it = ch.jsOnHandlers_.find(topic);
            if (it == ch.jsOnHandlers_.end()) continue;
            snapshot.reserve(it->second.size());
            for (auto h : it->second) snapshot.push_back(JS_DupValue(ctx, h));
        }
        for (auto &handler : snapshot) {
            if (!JS_IsFunction(ctx, handler)) continue;
            JSValue ret = JS_Call(ctx, handler, JS_UNDEFINED, 1, &merged.data);
            if (JS_IsException(ret)) {
                js_log_pending_exception(ctx, "Channel:on");
            }
            JS_FreeValue(ctx, ret);
        }
        for (auto &handler : snapshot) JS_FreeValue(ctx, handler);    // 释放快照 Dup
    }

    // ── 3. 触发到期定时器 ──
check_timers:
    std::uint64_t now = ch.currentMs();
    // 周期定时器执行后需重排，fired 须携带 id 与间隔（一次性项 intervalMs=0）
    struct FiredTimer {
        std::function<void()> task;
        std::uint64_t id;
        std::uint32_t intervalMs;
    };
    std::vector<FiredTimer> fired;
    {
        std::lock_guard lock(ch.timerMutex_);
        while (!ch.timers_.empty() && ch.timers_.top().fireTimeMs <= now) {
            auto &top = const_cast<TimerEntry &>(ch.timers_.top());
            const bool cancelled = ch.cancelledTimers_.erase(top.id) > 0;
            // 一次性项弹出即终态（live 移除，此后 clearTimeout no-op）；
            // 周期项 live 保留到重排决策——任务内 clearTimeout 仍须生效
            if (cancelled || top.intervalMs == 0) ch.liveTimers_.erase(top.id);
            if (!cancelled) {
                fired.push_back({std::move(top.task), top.id, top.intervalMs});
            }
            ch.timers_.pop();
        }
    }
    for (auto &t : fired) {
        if (t.task) t.task();
        // 周期定时器: 执行后重排至下一周期（推迟不堆积）；执行期间被
        // clearTimeout 取消则丢弃——cancelledTimers_ 惰性集合同样覆盖重排前窗口
        if (t.intervalMs > 0) {
            std::lock_guard lock(ch.timerMutex_);
            if (ch.cancelledTimers_.erase(t.id) == 0) {
                ch.timers_.push({t.id, ch.currentMs() + t.intervalMs, std::move(t.task), t.intervalMs});
            } else {
                ch.liveTimers_.erase(t.id);    // 任务内取消：不重排（live 已由 clearTimeout 摘除）
            }
        }
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// send — C++ → JS（跨线程安全）
// ═══════════════════════════════════════════════════════════════════════════

// send 使用 QueueEntry（非 DispatchEntry），修复拼写错误
void Channel::send(const std::string &topic) {
    QueueEntry e = {QueueEntry::Send, topic, 0, DispatchValue{}};
    std::lock_guard lock(inst().queueMutex_);
    inst().queue_.push_back(std::move(e));
}

void Channel::send(const std::string &topic, bool data) {
    QueueEntry e = {QueueEntry::Send, topic, 0, DispatchValue{data}};
    std::lock_guard lock(inst().queueMutex_);
    inst().queue_.push_back(std::move(e));
}

void Channel::send(const std::string &topic, std::int64_t data) {
    QueueEntry e = {QueueEntry::Send, topic, 0, DispatchValue{data}};
    std::lock_guard lock(inst().queueMutex_);
    inst().queue_.push_back(std::move(e));
}

void Channel::send(const std::string &topic, double data) {
    QueueEntry e = {QueueEntry::Send, topic, 0, DispatchValue{data}};
    std::lock_guard lock(inst().queueMutex_);
    inst().queue_.push_back(std::move(e));
}

void Channel::send(const std::string &topic, const std::string &data) {
    QueueEntry e = {QueueEntry::Send, topic, 0, DispatchValue{data}};
    std::lock_guard lock(inst().queueMutex_);
    inst().queue_.push_back(std::move(e));
}

void Channel::send(const std::string &topic, const char *data) {
    send(topic, std::string(data));
}

// ═══════════════════════════════════════════════════════════════════════════
// on / handle — 注册 C++ handler
// ═══════════════════════════════════════════════════════════════════════════

void Channel::on(const std::string &topic, std::function<void(const Data &)> handler) {
    auto &ch = inst();
    std::lock_guard lock(ch.handlerMutex_);
    ch.onHandlers_[topic].push_back(std::move(handler));
}

void Channel::handle(const std::string &topic, std::function<Data(const Data &)> handler) {
    auto &ch = inst();
    std::lock_guard lock(ch.handlerMutex_);
    ch.syncHandleHandlers_[topic] = std::move(handler);
}

void Channel::handle(const std::string &topic, std::function<void(const Data &, Responder)> handler) {
    auto &ch = inst();
    std::lock_guard lock(ch.handlerMutex_);
    ch.asyncHandleHandlers_[topic] = std::move(handler);
}

// ═══════════════════════════════════════════════════════════════════════════
// 定时器
// ═══════════════════════════════════════════════════════════════════════════

Channel::TimerId Channel::setTimeout(std::uint32_t ms, std::function<void()> task) {
    auto &ch = inst();
    std::lock_guard lock(ch.timerMutex_);
    TimerId id = ch.nextTimerId_++;
    ch.timers_.push({id, ch.currentMs() + ms, std::move(task)});
    ch.liveTimers_.insert(id);
    return id;
}

Channel::TimerId Channel::setInterval(std::uint32_t ms, std::function<void()> task) {
    auto &ch = inst();
    std::lock_guard lock(ch.timerMutex_);
    TimerId id = ch.nextTimerId_++;
    ch.timers_.push({id, ch.currentMs() + ms, std::move(task), ms});
    ch.liveTimers_.insert(id);
    return id;
}

void Channel::clearTimeout(TimerId id) {
    auto &ch = inst();
    std::lock_guard lock(ch.timerMutex_);
    // 只对仍在堆中的 id 记取消：已触发/不存在的 id 直接 no-op——否则
    // cancelledTimers_ 随“回调触发后再 clear 自己”的常见写法无界增长
    if (ch.liveTimers_.erase(id) > 0) ch.cancelledTimers_.insert(id);
}

std::size_t Channel::cancelledTimerCount() {
    auto &ch = inst();
    std::lock_guard lock(ch.timerMutex_);
    return ch.cancelledTimers_.size();
}

std::int64_t Channel::nextTimerDelayMs() {
    auto &ch = inst();
    std::lock_guard lock(ch.timerMutex_);
    // 拷贝队列以跳过已取消的队头；仅在主循环空闲时调用，拷贝成本可忽略
    auto timers = ch.timers_;
    while (!timers.empty() && ch.cancelledTimers_.count(timers.top().id) > 0) {
        timers.pop();
    }
    if (timers.empty()) return -1;
    const std::uint64_t now = ch.currentMs();
    const std::uint64_t due = timers.top().fireTimeMs;
    return due <= now ? 0 : static_cast<std::int64_t>(due - now);
}

// ═══════════════════════════════════════════════════════════════════════════
// JS ↔ Data 转换
// ═══════════════════════════════════════════════════════════════════════════

Channel::Data Channel::jsToData(JSContext *ctx, JSValueConst v) const {
    if (JS_IsBool(v)) return Data(static_cast<bool>(JS_ToBool(ctx, v)));
    if (JS_IsNumber(v)) {
        double d;
        JS_ToFloat64(ctx, &d, v);
        return Data(d);
    }
    if (JS_IsString(v)) {
        const char *s = JS_ToCString(ctx, v);
        Data result(s ? s : "");
        JS_FreeCString(ctx, s);
        return result;
    }
    if (JS_IsNull(v) || JS_IsUndefined(v)) return Data();
    if (JS_IsObject(v) || JS_IsArray(v)) {
        JSValue json = JS_JSONStringify(ctx, v, JS_UNDEFINED, JS_UNDEFINED);
        if (!JS_IsException(json)) {
            const char *s = JS_ToCString(ctx, json);
            Data result(s ? s : "");
            JS_FreeCString(ctx, s);
            JS_FreeValue(ctx, json);
            return result;
        }
        JS_FreeValue(ctx, json);
    }
    return Data();
}

JSValue Channel::dataToJS(JSContext *ctx, const Data &d) const {
    return std::visit(
        [ctx](auto &&arg) -> JSValue {
            using T = std::decay_t<decltype(arg)>;
            if constexpr (std::is_same_v<T, std::monostate>) {
                return JS_UNDEFINED;
            } else if constexpr (std::is_same_v<T, bool>) {
                return JS_NewBool(ctx, arg);
            } else if constexpr (std::is_same_v<T, std::int64_t>) {
                return JS_NewInt64(ctx, arg);
            } else if constexpr (std::is_same_v<T, double>) {
                return JS_NewFloat64(ctx, arg);
            } else if constexpr (std::is_same_v<T, std::string>) {
                return JS_NewString(ctx, arg.c_str());
            }
        },
        d._data);
}

// ═══════════════════════════════════════════════════════════════════════════
// call 管理
// ═══════════════════════════════════════════════════════════════════════════

std::uint64_t Channel::nextCallId() {
    std::lock_guard lock(callMutex_);
    return nextCallId_++;
}

std::uint64_t Channel::currentMs() const {
    static auto start = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now - start).count();
}

void Channel::resolveCall(std::uint64_t callId, JSValueConst result) {
    PendingCall pc;
    {
        std::lock_guard lock(callMutex_);
        auto it = pendingCalls_.find(callId);
        if (it == pendingCalls_.end()) return;
        pc = it->second;
        pendingCalls_.erase(it);
    }
    JSValue ret = JS_Call(pc.ctx, pc.resolve, JS_UNDEFINED, 1, &result);
    if (JS_IsException(ret)) {
        js_log_pending_exception(pc.ctx, "Channel:resolve");
    }
    JS_FreeValue(pc.ctx, ret);
    JS_FreeValue(pc.ctx, (JSValue)result);
    JS_FreeValue(pc.ctx, pc.resolve);
    JS_FreeValue(pc.ctx, pc.reject);
}

// rejectCall — resolveCall 的镜像：以 reason 拒绝 pendingCall 的 Promise。
// 参数所有权归本函数（与 resolveCall 对 result 的语义一致）。
void Channel::rejectCall(std::uint64_t callId, JSValueConst reason) {
    PendingCall pc;
    {
        std::lock_guard lock(callMutex_);
        auto it = pendingCalls_.find(callId);
        if (it == pendingCalls_.end()) return;
        pc = it->second;
        pendingCalls_.erase(it);
    }
    JSValue ret = JS_Call(pc.ctx, pc.reject, JS_UNDEFINED, 1, &reason);
    if (JS_IsException(ret)) {
        js_log_pending_exception(pc.ctx, "Channel:reject");
    }
    JS_FreeValue(pc.ctx, ret);
    JS_FreeValue(pc.ctx, (JSValue)reason);
    JS_FreeValue(pc.ctx, pc.resolve);
    JS_FreeValue(pc.ctx, pc.reject);
}

// ═══════════════════════════════════════════════════════════════════════════
// JS native 入口
// ═══════════════════════════════════════════════════════════════════════════

void Channel::jsSend(JSContext *ctx, const char *topic, JSValueConst data) {
    auto &ch = inst();
    Data d = ch.jsToData(ctx, data);
    const std::string key = topic ? topic : "";
    // 快照后锁外调用：handler 内可安全再注册/抛异常，不使迭代器失效/不穿 JS 栈
    std::vector<std::function<void(const Data &)>> snapshot;
    {
        std::lock_guard lock(ch.handlerMutex_);
        if (auto it = ch.onHandlers_.find(key); it != ch.onHandlers_.end()) snapshot = it->second;
    }
    for (auto &h : snapshot) {
        if (!h) continue;
        try {
            h(d);
        } catch (const std::exception &e) {
            Log::error("Channel::jsSend '{}' handler 异常收场: {}", key, e.what());
        } catch (...) {
            Log::error("Channel::jsSend '{}' handler 异常收场: 未知异常", key);
        }
    }
}

void Channel::jsOn(JSContext *ctx, const char *topic, JSValue handler) {
    auto &ch = inst();
    std::lock_guard lock(ch.handlerMutex_);
    auto &v = ch.jsOnHandlers_[topic ? topic : ""];
    // 同函数同 topic 去重：组件工厂每轮 State 重建重复注册会导致
    // flush 重复触发同一 handler
    for (auto &h : v)
        if (JS_VALUE_GET_PTR(h) == JS_VALUE_GET_PTR(handler)) return;
    v.push_back(JS_DupValue(ctx, handler));
}

// jsOff — 注销 on 注册的 JS handler（按 JS 值身份匹配首个命中项）
void Channel::jsOff(JSContext *ctx, const char *topic, JSValue handler) {
    auto &ch = inst();
    JSValue removed = JS_UNDEFINED;
    {
        std::lock_guard lock(ch.handlerMutex_);
        auto it = ch.jsOnHandlers_.find(topic ? topic : "");
        if (it == ch.jsOnHandlers_.end()) return;
        auto &v = it->second;
        for (std::size_t i = 0; i < v.size(); ++i) {
            if (JS_VALUE_GET_PTR(v[i]) == JS_VALUE_GET_PTR(handler)) {
                removed = v[i];
                v.erase(v.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        }
    }
    if (!JS_IsUndefined(removed)) JS_FreeValue(ctx, removed);
}

JSValue Channel::jsCall(JSContext *ctx, const char *topic, JSValueConst data) {
    auto &ch = inst();
    const std::string key = topic ? topic : "";

    JSValue resolving_funcs[2];
    JSValue promise = JS_NewPromiseCapability(ctx, resolving_funcs);
    if (JS_IsException(promise)) return promise;

    std::uint64_t callId = ch.nextCallId();
    {
        std::lock_guard lock(ch.callMutex_);
        ch.pendingCalls_[callId] = {ctx, JS_DupValue(ctx, resolving_funcs[0]), JS_DupValue(ctx, resolving_funcs[1])};
    }

    Data d = ch.jsToData(ctx, data);

    std::function<Data(const Data &)> syncHandler;
    std::function<void(const Data &, Responder)> asyncHandler;
    {
        std::lock_guard lock(ch.handlerMutex_);
        if (auto it = ch.syncHandleHandlers_.find(key); it != ch.syncHandleHandlers_.end()) {
            syncHandler = it->second;
        } else if (auto ait = ch.asyncHandleHandlers_.find(key); ait != ch.asyncHandleHandlers_.end()) {
            asyncHandler = ait->second;
        }
    }

    // 同步 handler
    if (syncHandler) {
        Data result;
        bool failed = false;
        try {
            result = syncHandler(d);
        } catch (const std::exception &e) {
            Log::error("Channel sync handler '{}' 异常收场: {}", key, e.what());
            failed = true;
        } catch (...) {
            Log::error("Channel sync handler '{}' 异常收场: 未知异常", key);
            failed = true;
        }
        if (failed) ch.rejectCall(callId, JS_NewString(ctx, "sync handler failed"));
        else ch.resolveCall(callId, ch.dataToJS(ctx, result));
        JS_FreeValue(ctx, resolving_funcs[0]);
        JS_FreeValue(ctx, resolving_funcs[1]);
        return promise;
    }

    // 异步 handler — 通过 postToMain 切回主线程 resolve；捕获当前主线程世代，
    // HMR（shutdown/init 递增世代）后旧 ctx 的迟到 responder 直接丢弃
    if (asyncHandler) {
        const std::uint64_t generation = currentMainGeneration();
        bool failed = false;
        try {
            asyncHandler(d, [ctx, callId, generation](const Data &result) {
                if (!isMainContextAlive(generation, ctx)) return;
                Channel::postToMain([ctx, callId, generation, result]() {
                    if (!isMainContextAlive(generation, ctx)) return;
                    Channel::inst().resolveCall(callId, Channel::inst().dataToJS(ctx, result));
                });
            });
        } catch (const std::exception &e) {
            Log::error("Channel async handler '{}' 异常收场: {}", key, e.what());
            failed = true;
        } catch (...) {
            Log::error("Channel async handler '{}' 异常收场: 未知异常", key);
            failed = true;
        }
        if (failed) ch.rejectCall(callId, JS_NewString(ctx, "async handler failed"));
        JS_FreeValue(ctx, resolving_funcs[0]);
        JS_FreeValue(ctx, resolving_funcs[1]);
        return promise;
    }

    // JS 侧 handle 注册的处理器：同步语义，handler(data) 返回值即结果，
    // 抛错走 rejectCall 拒绝 Promise
    JSValue jsHandler = JS_UNDEFINED;
    {
        std::lock_guard lock(ch.handlerMutex_);
        auto it = ch.jsCallHandlers_.find(key);
        if (it != ch.jsCallHandlers_.end() && !it->second.empty())
            jsHandler = JS_DupValue(ctx, it->second.front());
    }
    if (!JS_IsUndefined(jsHandler)) {
        JSValue dataJS = ch.dataToJS(ctx, d);
        JSValue ret = JS_Call(ctx, jsHandler, JS_UNDEFINED, 1, &dataJS);
        JS_FreeValue(ctx, dataJS);
        JS_FreeValue(ctx, jsHandler);
        if (JS_IsException(ret)) {
            ch.rejectCall(callId, JS_GetException(ctx));    // rejectCall 拥有并释放 reason
        } else {
            ch.resolveCall(callId, ret);    // resolveCall 拥有并释放 result
        }
        JS_FreeValue(ctx, resolving_funcs[0]);
        JS_FreeValue(ctx, resolving_funcs[1]);
        return promise;
    }

    // 无 handler → 统一走 rejectCall：回收 JS_Call 返回值/pending 异常，
    // 释放 reason 与 pendingCalls_ 内的 resolve/reject 副本（避免静默异常污染 ctx）
    ch.rejectCall(callId, JS_NewString(ctx, "no handler for call"));
    JS_FreeValue(ctx, resolving_funcs[0]);
    JS_FreeValue(ctx, resolving_funcs[1]);
    return promise;
}

void Channel::jsHandle(JSContext *ctx, const char *topic, JSValue handler) {
    auto &ch = inst();
    std::lock_guard lock(ch.handlerMutex_);
    auto &v = ch.jsCallHandlers_[topic ? topic : ""];
    // 同函数同 topic 去重（与 jsOn 同惯用法）：同一函数对象重复注册只保留
    // 一份 dup，防叠加。跨 rebuild 新建的闭包指针不同、无法由此识别——
    // JS 侧约定：handle 注册写在模块顶层/组件工厂外
    for (auto &h : v)
        if (JS_VALUE_GET_PTR(h) == JS_VALUE_GET_PTR(handler)) return;
    v.push_back(JS_DupValue(ctx, handler));
}

#if __cplusplus >= 202002L
// ═══════════════════════════════════════════════════════════════════════════
// TimeoutAwaitable 实现（cxx26 糖 = Channel::setTimeout）
// ═══════════════════════════════════════════════════════════════════════════

namespace {
// 挂起 timeout 协程的共享状态：定时器回调 / shutdown 取消 / await_resume 三路
// 通过 settled 单次认领，cancel 标记由 shutdown 写入，await_resume 据此失败。
struct TimeoutAwaiterState {
    std::coroutine_handle<> handle;
    std::atomic<bool> settled{false};
    std::atomic<bool> cancelled{false};
};
}    // namespace

void Channel::registerTimeoutAwaiter(const std::shared_ptr<void> &state) {
    std::lock_guard lock(timeoutAwaiterMutex_);
    // 清理已过期弱引用（正常到期协程完成后由 flush 释放状态，不会主动摘表）
    for (auto it = timeoutAwaiters_.begin(); it != timeoutAwaiters_.end();) {
        if (it->expired()) it = timeoutAwaiters_.erase(it);
        else ++it;
    }
    timeoutAwaiters_.push_back(state);
}

void TimeoutAwaitable::await_suspend(std::coroutine_handle<> h) noexcept {
    auto state = std::make_shared<TimeoutAwaiterState>();
    state->handle = h;
    state_ = state;
    Channel::inst().registerTimeoutAwaiter(state);
    // 定时器回调只负责正常到期唤醒；被 shutdown 取消的协程由 shutdown 显式
    // 设 cancelled 并 resume，避免回调丢失导致协程帧永久悬挂。
    Channel::setTimeout(ms_, [state]() mutable {
        if (state->settled.exchange(true, std::memory_order_acq_rel)) return;
        state->handle.resume();
    });
}

void TimeoutAwaitable::await_resume() {
    if (!state_) return;    // ms==0：未挂起，直接返回
    auto *state = static_cast<TimeoutAwaiterState *>(state_.get());
    if (state->cancelled.load(std::memory_order_acquire)) {
        throw ChannelShutdownCancelled{};
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// Channel::timeout
// ═══════════════════════════════════════════════════════════════════════════

TimeoutAwaitable Channel::timeout(std::uint32_t ms) {
    return TimeoutAwaitable(ms);
}
#endif    // __cplusplus >= 202002L（awaitable 糖）

void Channel::shutdown(JSContext *ctx) {
    auto &ch = inst();

    // 关闭期间阻断 respond_/异步回调继续投递主线程任务：否则 shutdown 后
    // 恢复的协程可能把捕获旧 ctx 的 resolve 任务投到队列，HMR reload 后
    // 执行即悬垂 ctx。Channel::init 会重新绑定新的 postToMain 并递增世代。
    {
        std::lock_guard lock(s_mainMutex);
        ++s_mainGeneration;
        s_mainCtx = nullptr;
        s_postToMain = nullptr;
    }

#if __cplusplus >= 202002L
    // ⓪ 显式失败唤醒挂起的 timeout 协程（在清空 timers_ 前）：清 timers_ 只是
    // 丢弃回调，捕获的 coroutine_handle 不会 resume；协程帧会永久悬挂泄漏。
    std::vector<std::shared_ptr<void>> cancelledAwaiters;
    {
        std::lock_guard lock(ch.timeoutAwaiterMutex_);
        for (auto &weak : ch.timeoutAwaiters_) {
            auto state = weak.lock();
            if (!state) continue;
            auto *st = static_cast<TimeoutAwaiterState *>(state.get());
            if (!st->settled.exchange(true, std::memory_order_acq_rel)) {
                st->cancelled.store(true, std::memory_order_release);
                cancelledAwaiters.push_back(std::move(state));
            }
        }
        ch.timeoutAwaiters_.clear();
    }
    for (auto &state : cancelledAwaiters) {
        auto *st = static_cast<TimeoutAwaiterState *>(state.get());
        if (st->handle) st->handle.resume();
    }
#endif

    // ① 释放未完成的 Promise resolve/reject（异步 handler 未返回时关闭）
    {
        std::lock_guard lock(ch.callMutex_);
        for (auto &[id, pc] : ch.pendingCalls_) {
            JS_FreeValue(ctx, pc.resolve);
            JS_FreeValue(ctx, pc.reject);
        }
        ch.pendingCalls_.clear();
    }

    // ② 释放 JS on 回调（channel.on 注册的函数）
    std::unordered_map<std::string, std::vector<JSValue>> onHandlers;
    std::unordered_map<std::string, std::vector<JSValue>> callHandlers;
    {
        std::lock_guard lock(ch.handlerMutex_);
        onHandlers.swap(ch.jsOnHandlers_);
        callHandlers.swap(ch.jsCallHandlers_);
    }
    for (auto &[topic, handlers] : onHandlers)
        for (auto &h : handlers) JS_FreeValue(ctx, h);
    onHandlers.clear();

    // ③ 释放 JS handle 回调（channel.handle 注册的函数）
    for (auto &[topic, handlers] : callHandlers)
        for (auto &h : handlers) JS_FreeValue(ctx, h);
    callHandlers.clear();

    // ④ 释放帧合并残留 data
    for (auto &[topic, merged] : ch.merged_)
        JS_FreeValue(ctx, merged.data);
    ch.merged_.clear();

    // ⑤ 取消所有定时器
    {
        std::lock_guard lock(ch.timerMutex_);
        ch.timers_ = {};
        ch.cancelledTimers_.clear();
        ch.liveTimers_.clear();
    }

    // ⑥ 清空未处理队列
    {
        std::lock_guard lock(ch.queueMutex_);
        ch.queue_.clear();
    }
}