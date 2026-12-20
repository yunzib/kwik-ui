// ============================================================================
// state_binding.cpp — JSStateBinding 实现
//
// StateBinding 的 QuickJS 实现。持有 State exotic 对象的引用（dup），
// setBool 时调用 JS_SetPropertyStr 写入值，触发 set_property hook。
// ============================================================================

module;
#include "quickjs.h"

module kwik.engine.state_binding;

import kwik.core.log;
import kwik.engine.js_value;    // js_exception_report（统一异常栈文本）

import std;

namespace {
// QuickJS 写入 State exotic 失败时取出并清空 pending exception，带上操作名与
// 键名记错误日志——此前全量忽略 JS_SetPropertyStr 返回值，C++/JS 失同步静默。
void reportSetFailure(JSContext *ctx, const char *op, const std::string &key, int rc) {
    if (rc >= 0) return;
    JSValue exc = JS_GetException(ctx);
    std::string report = js_exception_report(ctx, exc);
    JS_FreeValue(ctx, exc);
    Log::error("[StateBinding] {}('{}') 写 State 失败: {}", op, key, report);
}
}    // namespace

/**
 * @brief JS 状态绑定实现
 *
 * 持有 State exotic 对象的引用（通过 JS_DupValue），
 * 在析构时释放（JS_FreeValue）。
 * 支持移动语义以适配 unique_ptr 的传递。
 */
class JSStateBinding final : public StateBinding {
    JSContext *ctx_;            /**< QuickJS 上下文 */
    JSValue stateObj_;          /**< State exotic 对象（dup 持有） */

public:
    /**
     * @brief 构造函数
     * @param ctx      QuickJS 上下文
     * @param stateObj State exotic 对象（本类内部会 dup）
     *
     * 注意：stateObj 必须是一个 State 类的实例（具有 set_property exotic hook）。
     */
    JSStateBinding(JSContext *ctx, JSValue stateObj)
        : ctx_(ctx)
        , stateObj_(JS_DupValue(ctx, stateObj)) {}

    /**
     * @brief 析构函数 — 释放 State 对象引用
     */
    ~JSStateBinding() override {
        JS_FreeValue(ctx_, stateObj_);
    }

    // 禁用拷贝
    JSStateBinding(const JSStateBinding &) = delete;
    JSStateBinding &operator=(const JSStateBinding &) = delete;

    /**
     * @brief 移动构造函数
     *
     * 转移 State 引用所有权，源对象的 stateObj_ 置为 JS_NULL
     * 防止析构时重复释放。
     */
    JSStateBinding(JSStateBinding &&other) noexcept
        : ctx_(other.ctx_)
        , stateObj_(other.stateObj_) {
        other.stateObj_ = JS_NULL;
    }

    /**
     * @brief 设置布尔值
     * @param key   State 上的属性名
     * @param value 布尔值
     *
     * 等价于 JS: stateObj[key] = value
     * 会触发 State.set_property exotic hook → render_callback() → rebuild
     */
    void setBool(const std::string &key, bool value) override {
        JSValue newBool = JS_NewBool(ctx_, value);
        // JS_SetPropertyStr 消费 newBool 的引用（成功/失败均如此）
        int rc = JS_SetPropertyStr(ctx_, stateObj_, key.c_str(), newBool);
        reportSetFailure(ctx_, "setBool", key, rc);
    }

    /**
     * @brief 设置字符串值
     * @param key   State 上的属性名
     * @param value 字符串值
     *
     * 等价于 JS: stateObj[key] = value
     * 用于 RadioGroup.selected 等字符串类型属性的双向绑定。
     */
    void setString(const std::string &key, const std::string &value) override {
        JSValue newStr = JS_NewString(ctx_, value.c_str());
        int rc = JS_SetPropertyStr(ctx_, stateObj_, key.c_str(), newStr);
        reportSetFailure(ctx_, "setString", key, rc);
    }

    void setFloat(const std::string &key, float value) override {
        JSValue newFloat = JS_NewFloat64(ctx_, value);
        int rc = JS_SetPropertyStr(ctx_, stateObj_, key.c_str(), newFloat);
        reportSetFailure(ctx_, "setFloat", key, rc);
    }
};

// ── 工厂函数 ──
std::unique_ptr<StateBinding> createJSBinding(JSContext *ctx, JSValue stateObj) {
    return std::make_unique<JSStateBinding>(ctx, stateObj);
}