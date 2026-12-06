
#include "quickjs.h"

#include "kwik/engine/quickjs_runtime.h"

#include "kwik/std_umbrella.h"
#include "kwik/core/log.h"

    QuickJSRuntime::QuickJSRuntime() {
        runtime = JS_NewRuntime();
        // 内存硬顶 64MB：日常 GC 频率由 quickjs 自适应 malloc_threshold
        // 决定、与本值无关，这里只兜极端泄漏。原 16MB 在分配风暴下会触发
        // 0.13.0 内存压力强制 GC 路径的内部崩溃（微任务 storm，86 号定案）；
        // 0.18 重写低内存路径后 16MB 金丝雀通过，但 table demo 的 10 万行
        // JS 数据单脚本峰值即 ~30.6MB（qjs 0.18 实测），32MB 无工程侧余量，
        // 故取 64MB：保留大数据页能力，同时相对原 256MB 收紧 4 倍
        JS_SetMemoryLimit(runtime, 64 * 1024 * 1024);
        // 执行看门狗：interrupt handler 在 JS 执行中周期回调，超预算返回 1
        // 使 QuickJS 抛异常终止当前段（死循环防护；回到宿主后自动解除）
        JS_SetInterruptHandler(runtime, &QuickJSRuntime::watchdogCb, this);
    }

    QuickJSRuntime::~QuickJSRuntime() {
        JS_FreeRuntime(runtime);
    }

    // 0.18 起回调首参为 JSContext*；本实现不消费该参数
    int QuickJSRuntime::watchdogCb(JSContext * /*ctx*/, void *opaque) {
        auto *self = static_cast<QuickJSRuntime *>(opaque);
        if (!self->watchdogArmed_) {
            // 首次回调 = 本段 JS 执行起点，开始计时
            self->watchdogArmed_ = true;
            self->watchdogStart_ = std::chrono::steady_clock::now();
            return 0;
        }
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - self->watchdogStart_).count();
        if (elapsed >= self->execBudgetMs_) {
            self->watchdogArmed_ = false;    // 解除：宿主接管后下一段重新计时
            ++self->watchdogOverruns_;
            // 升级告警：偶发超时是正常防护；计数持续增长说明脚本捕获中断
            // 后未退出（catch 循环）——预算无法硬终止，靠日志暴露挂死特征
            if (self->watchdogOverruns_ == 1 || self->watchdogOverruns_ % 20 == 0)
                Log::error("JS 执行超过 {}ms 预算，已中断（第 {} 次）——计数持续增长说明脚本捕获中断后仍未退出",
                           self->execBudgetMs_, self->watchdogOverruns_);
            return 1;    // QuickJS 以异常终止当前执行
        }
        return 0;
    }

    std::shared_ptr<QuickJSRuntime> QuickJSRuntime::getInstance() {
        static std::weak_ptr<QuickJSRuntime> weak;
        static std::mutex mtx;
        std::lock_guard<std::mutex> lock(mtx);
        auto ptr = weak.lock();
        if (!ptr) {
            ptr = std::shared_ptr<QuickJSRuntime>(new QuickJSRuntime());
            weak = ptr;
        }
        return ptr;
    }
