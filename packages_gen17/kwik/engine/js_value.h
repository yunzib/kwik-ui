#ifndef KWIK_ENGINE_JS_VALUE_H
#define KWIK_ENGINE_JS_VALUE_H

#include "quickjs.h"

#include "kwik/core/types.h"
#include "kwik/std_umbrella.h"

/**
 * @brief 判断值是否为数组（穿透 Proxy）
 *
 * State 嵌套对象/数组以 Proxy 暴露；QuickJS 的 JS_IsArray 不穿透 Proxy，
 * 直接用会把代理数组判成非数组（LazyList/Table/children 等整条链失效）。
 * 本函数沿 target 链判定，深度上限防病态代理环。
 */
bool js_value_is_array(JSContext *ctx, JSValueConst v);

/**
 * @brief 提取 JS 异常的诊断文本（message + .stack 调用帧）
 *
 * QuickJS 的 .stack 只含调用帧；本函数把 Error.toString() 首行（含
 * "Error: message"）与栈拼接，事件/Channel/定时器等回调异常统一走它，
 * 保证日志既能读错误也能定位到 JS 行号。非 Error 值（throw "str" /
 * throw 42）没有 stack，退回可读文本。
 * 不释放 exc，调用方保留所有权。
 */
std::string js_exception_report(JSContext *ctx, JSValueConst exc);

/**
 * @brief 记录当前 pending JS 异常（message + stack）并清空异常状态
 *
 * 调用前必须已发生 JS 异常（JS_IsException 为真）。本函数接管
 * JS_GetException 的返回值并释放；日志标签形如 [onClick] JS exception: ...
 * @param ctx QuickJS 上下文
 * @param tag 事件名/回调名（可为空）
 */
void js_log_pending_exception(JSContext *ctx, const char *tag);

/**
 * @brief JS值引用类
 *
 * 封装QuickJS的JSValue，提供类型安全的访问接口
 */
class JSValueRef {
public:
    JSValueRef(JSContext *ctx, JSValue val) : context_(ctx), value_(val) {
    }

    ~JSValueRef() {
        if (context_ && !JS_IsException(value_)) { JS_FreeValue(context_, value_); }
    }

    // 禁用拷贝
    JSValueRef(const JSValueRef &) = delete;
    JSValueRef &operator=(const JSValueRef &) = delete;

    // 允许移动
    JSValueRef(JSValueRef &&other) noexcept : context_(other.context_), value_(other.value_) {
        other.context_ = nullptr;
    }

    // ==================== 类型判断 ====================

    bool isNumber() const {
        return JS_IsNumber(value_);
    }
    bool isString() const {
        return JS_IsString(value_);
    }
    bool isObject() const {
        return JS_IsObject(value_);
    }
    bool isArray() const {
        return js_value_is_array(context_, value_);
    }
    bool isBool() const {
        return JS_IsBool(value_);
    }
    bool isNull() const {
        return JS_IsNull(value_);
    }
    bool isUndefined() const {
        return JS_IsUndefined(value_);
    }

    // ==================== 类型转换 ====================

    float toFloat() const;
    int toInt() const;
    bool toBool() const;
    std::string toString() const;

    // ==================== 对象操作 ====================

    JSValueRef getProperty(const char *name) const;
    bool hasProperty(const char *name) const;

    // ==================== 数组操作 ====================

    int getArrayLength() const;
    JSValueRef getArrayElement(int index) const;

    // ==================== 原始访问 ====================

    JSValue raw() const {
        return value_;
    }
    JSContext *context() const {
        return context_;
    }

private:
    JSContext *context_;
    JSValue value_;
};

/**
 * @brief 判断 JSValue 是否为 JS_NULL
 * @param v JSValue 值
 * @return true 表示值为 JS_NULL
 *
 * JSValue 是 QuickJS 的 tagged union, 不定义 operator==,
 * 必须通过 tag 值比较
 */
inline bool js_is_null(JSValue v) {
    return JS_VALUE_GET_TAG(v) == JS_TAG_NULL;
}
#endif // KWIK_ENGINE_JS_VALUE_H
