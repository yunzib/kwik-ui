// ============================================================================
// state_data.h — State 实例的内部数据（bindings / host_state 共享）
//
// 仅 bridge 包内部使用；不属于公开 ABI。HostState 需要直接写 sd->data
// （绕过 State exotic set_property trap），因此把定义从 bindings.cpp 抽出。
// ============================================================================
#ifndef KWIK_BRIDGE_STATE_DATA_H
#define KWIK_BRIDGE_STATE_DATA_H

#include "quickjs.h"

#include <unordered_map>

struct StateData {
    JSValue data = JS_UNDEFINED;      // 持有的真实 JS 对象
    JSValue handler = JS_UNDEFINED;   // 嵌套 Proxy handler（持 State 引用）
    std::unordered_map<JSObject *, JSValue> nestedProxies;    // 原始对象 → 缓存 Proxy
    JSClassID plainObjectClassId = 0;    // 普通对象类 ID（只包 JSON 形对象/数组）

    StateData() = default;
    StateData(const StateData &) = delete;
    StateData &operator=(const StateData &) = delete;
};

#endif    // KWIK_BRIDGE_STATE_DATA_H
