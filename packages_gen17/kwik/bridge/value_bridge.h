#ifndef KWIK_BRIDGE_VALUE_BRIDGE_H
#define KWIK_BRIDGE_VALUE_BRIDGE_H
// ============================================================================
// value_bridge.cppm — DataValue → JS 只读快照
//
// 供 getSourceSnapshot 与 ValueSource 驱动的 LazyList itemBuilder 复用。
// 输出对象/数组逐层冻结；DataValue 本身是深拷贝，JS 侧修改不回写源。
// ============================================================================
#include "quickjs.h"


#include "kwik/core/data_source.h"

#include "kwik/std_umbrella.h"

/** @brief 递归冻结 JS 对象/数组（已冻结节点无副作用） */
inline void freezeJSValue(JSContext *ctx, JSValueConst value) {
    if (!JS_IsObject(value)) return;
    if (JS_IsArray(value)) {
        JSValue lengthValue = JS_GetPropertyStr(ctx, value, "length");
        std::int32_t length = 0;
        JS_ToInt32(ctx, &length, lengthValue);
        JS_FreeValue(ctx, lengthValue);
        for (std::int32_t i = 0; i < length; ++i) {
            JSValue item = JS_GetPropertyUint32(ctx, value, static_cast<std::uint32_t>(i));
            freezeJSValue(ctx, item);
            JS_FreeValue(ctx, item);
        }
    } else {
        JSPropertyEnum *table = nullptr;
        std::uint32_t count = 0;
        if (JS_GetOwnPropertyNames(ctx, &table, &count, value,
                                   JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
            for (std::uint32_t i = 0; i < count; ++i) {
                JSValue item = JS_GetProperty(ctx, value, table[i].atom);
                freezeJSValue(ctx, item);
                JS_FreeValue(ctx, item);
                JS_FreeAtom(ctx, table[i].atom);
            }
            js_free(ctx, table);
        }
    }
    JS_FreezeObject(ctx, value);
}

/** @brief DataValue → 冻结的 JS 值（调用方持有返回值引用） */
inline JSValue dataValueToJS(JSContext *ctx, const DataValue &value) {
    if (value.isNull()) return JS_NULL;
    if (value.isBool()) return JS_NewBool(ctx, value.asBool());
    if (value.isInt()) return JS_NewInt64(ctx, value.asInt());
    if (value.isNumber()) return JS_NewFloat64(ctx, value.asNumber());
    if (value.isString()) {
        const auto &text = value.asString();
        return JS_NewStringLen(ctx, text.data(), text.size());
    }
    if (value.isArray()) {
        const auto &items = value.items();
        JSValue array = JS_NewArray(ctx);
        for (std::size_t i = 0; i < items.size(); ++i)
            JS_SetPropertyUint32(ctx, array, static_cast<std::uint32_t>(i), dataValueToJS(ctx, items[i]));
        JS_FreezeObject(ctx, array);
        return array;
    }
    if (value.isObject()) {
        JSValue object = JS_NewObject(ctx);
        for (const auto &[key, item] : value.entries())
            JS_SetPropertyStr(ctx, object, key.c_str(), dataValueToJS(ctx, item));
        JS_FreezeObject(ctx, object);
        return object;
    }
    return JS_NULL;
}
#endif // KWIK_BRIDGE_VALUE_BRIDGE_H
