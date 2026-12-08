
#include "quickjs.h"


#include "kwik/engine/js_value.h"

#include "kwik/core/log.h"


bool js_value_is_array(JSContext *ctx, JSValueConst v) {
    if (!ctx) return false;
    if (JS_IsArray(v)) return true;    // 热路径：普通数组零引用计数开销
    if (!JS_IsProxy(v)) return false;
    JSValue cur = JS_DupValue(ctx, v);
    for (int depth = 0; depth < 32; ++depth) {
        JSValue target = JS_GetProxyTarget(ctx, cur);
        JS_FreeValue(ctx, cur);
        if (JS_IsException(target)) {
            JS_FreeValue(ctx, target);
            return false;
        }
        if (JS_IsArray(target)) {
            JS_FreeValue(ctx, target);
            return true;
        }
        if (!JS_IsProxy(target)) {
            JS_FreeValue(ctx, target);
            return false;
        }
        cur = target;
    }
    JS_FreeValue(ctx, cur);
    return false;
}

std::string js_exception_report(JSContext *ctx, JSValueConst exc) {
    if (!ctx) return "unknown";
    std::string out;
    JSValue stackVal = JS_UNDEFINED;
    const char *stack = nullptr;
    if (JS_IsObject(exc)) {
        stackVal = JS_GetPropertyStr(ctx, exc, "stack");
        if (JS_IsException(stackVal)) {
            JS_FreeValue(ctx, JS_GetException(ctx));    // stack getter 抛错：清掉，回退 message
            stackVal = JS_UNDEFINED;
        } else if (JS_IsString(stackVal)) {
            stack = JS_ToCString(ctx, stackVal);
        }
    }
    const char *msg = JS_ToCString(ctx, exc);
    out = msg ? msg : "unknown";
    if (msg) JS_FreeCString(ctx, msg);
    // QuickJS 的 stack 只有调用帧（首行不含 message），两者拼接才是完整诊断
    if (stack && stack[0]) {
        out += '\n';
        out += stack;
    }
    if (stack) JS_FreeCString(ctx, stack);
    JS_FreeValue(ctx, stackVal);
    return out;
}

void js_log_pending_exception(JSContext *ctx, const char *tag) {
    if (!ctx) return;
    JSValue exc = JS_GetException(ctx);
    std::string report = js_exception_report(ctx, exc);
    Log::error("[{}] JS exception: {}", tag ? tag : "JS", report);
    JS_FreeValue(ctx, exc);
}

    float JSValueRef::toFloat() const {
        double d;
        JS_ToFloat64(context_, &d, value_);
        return static_cast<float>(d);
    }
    int JSValueRef::toInt() const {
        std::int32_t i;
        JS_ToInt32(context_, &i, value_);
        return i;
    }
    bool JSValueRef::toBool() const {
        return JS_ToBool(context_, value_);
    }
    std::string JSValueRef::toString() const {
        const char* str = JS_ToCString(context_, value_);
        std::string result(str ? str : "");
        if (str) JS_FreeCString(context_, str);
        return result;
    }
    JSValueRef JSValueRef::getProperty(const char* name) const {
        auto atom = JS_NewAtom(context_, name);
        auto val = JS_GetProperty(context_, value_, atom);
        JS_FreeAtom(context_, atom);
        return JSValueRef(context_, val);
    }
    bool JSValueRef::hasProperty(const char* name) const {
        auto atom = JS_NewAtom(context_, name);
        bool result = JS_HasProperty(context_, value_, atom);
        JS_FreeAtom(context_, atom);
        return result;
    }
    int JSValueRef::getArrayLength() const {
        if (!isArray()) return 0;
        auto lenProp = getProperty("length");
        return lenProp.toInt();
    }
    JSValueRef JSValueRef::getArrayElement(int index) const {
        auto atom = JS_NewAtomUInt32(context_, static_cast<std::uint32_t>(index));
        auto val = JS_GetProperty(context_, value_, atom);
        JS_FreeAtom(context_, atom);
        return JSValueRef(context_, val);
    }
