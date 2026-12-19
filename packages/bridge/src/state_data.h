// ============================================================================
// state_data.h — State 实例的内部数据（bindings / host_state 共享）
//
// 仅 bridge 包内部使用；不属于公开 ABI。HostState 需要直接写 sd->data
// （绕过 State exotic set_property trap），因此把定义从 bindings.cpp 抽出。
// ============================================================================
#ifndef KWIK_BRIDGE_STATE_DATA_H
#define KWIK_BRIDGE_STATE_DATA_H

#include "quickjs.h"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

// HostState 原生标量直写槽：C++ 写入先落 shadow，命中纯 C++ ref 绑定直接
// 转 TypedProp 写 View，避免 QuickJS 读写往返；JS/expr 读取时按需回填 data。
struct NativeScalar {
    enum class Kind { Number, Bool, String };
    Kind kind = Kind::Number;
    double number = 0.0;
    bool boolean = false;
    std::string text;
};

struct StateData {
    JSValue data = JS_UNDEFINED;      // 持有的真实 JS 对象
    JSValue handler = JS_UNDEFINED;   // 嵌套 Proxy handler（持 State 引用）
    std::unordered_map<JSObject *, JSValue> nestedProxies;    // 原始对象 → 缓存 Proxy
    // 嵌套 Proxy target → 所属顶层 State key（读写嵌套属性按顶层 key 追踪/失效）
    std::unordered_map<JSObject *, std::vector<std::string>> nestedTopKeys;
    // HostState 写入的延迟回填值（JS 侧读该 key 时物化进 data 并移除）
    std::unordered_map<std::string, NativeScalar> nativeScalars;
    JSClassID plainObjectClassId = 0;    // 普通对象类 ID（只包 JSON 形对象/数组）
    void *stateObjPtr = nullptr;         // State exotic 对象指针（BindingRegistry/反应层键）
    // autoRender: 0=默认（仅根渲染读过的 key 兼容自动重建）, 1=强制总是根重建,
    // -1=关闭（完全依赖 expr/ref/invalidateTree）
    int autoRenderMode = 0;

    StateData() = default;
    StateData(const StateData &) = delete;
    StateData &operator=(const StateData &) = delete;
};

inline JSValue nativeScalarToJS(JSContext *ctx, const NativeScalar &value) {
    switch (value.kind) {
    case NativeScalar::Kind::Number: return JS_NewFloat64(ctx, value.number);
    case NativeScalar::Kind::Bool: return JS_NewBool(ctx, value.boolean);
    case NativeScalar::Kind::String: return JS_NewStringLen(ctx, value.text.data(), value.text.size());
    }
    return JS_UNDEFINED;
}

// 顶层 State key 被整体替换时，释放该 key 下所有嵌套 Proxy 缓存。
// nestedProxies 是强引用缓存（Proxy 又强持 target）：若只增不减，每次
// `state.tabs = ...` / `state.update({tabs})` 都会把旧数组/对象整条子图
// 永久钉在 StateData 上（GC 不可回收），持续收发场景（串口日志）最终打满
// QuickJS 64MB 堆上限 → JS 分配失败、界面停摆。这里按 nestedTopKeys 记录的
// 顶层 key 归属精确回收；旧 target 若无其它 JS 引用即可被 GC 回收。
inline void stateDropNestedForTopKey(JSContext *ctx, StateData *sd, const std::string &key) {
    if (!ctx || !sd || key.empty()) return;
    for (auto it = sd->nestedProxies.begin(); it != sd->nestedProxies.end();) {
        bool affected = false;
        auto kt = sd->nestedTopKeys.find(it->first);
        if (kt != sd->nestedTopKeys.end()) {
            auto &keys = kt->second;
            auto pos = std::find(keys.begin(), keys.end(), key);
            if (pos != keys.end()) {
                affected = true;
                keys.erase(pos);
                if (keys.empty()) sd->nestedTopKeys.erase(kt);
            }
        }
        if (affected) {
            JS_FreeValue(ctx, it->second);
            it = sd->nestedProxies.erase(it);
        } else {
            ++it;
        }
    }
}

inline void materializeNativeScalar(JSContext *ctx, StateData *sd, const char *key) {
    if (!ctx || !sd || !key) return;
    auto it = sd->nativeScalars.find(key);
    if (it == sd->nativeScalars.end()) return;
    NativeScalar value = std::move(it->second);
    sd->nativeScalars.erase(it);
    stateDropNestedForTopKey(ctx, sd, key);
    JSValue jv = nativeScalarToJS(ctx, value);
    if (JS_IsException(jv)) return;
    JS_SetPropertyStr(ctx, sd->data, key, jv);    // 消耗 jv
}

#endif    // KWIK_BRIDGE_STATE_DATA_H
