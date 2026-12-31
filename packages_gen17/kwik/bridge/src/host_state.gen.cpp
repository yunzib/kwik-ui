#include "quickjs.h"
#include "state_data.h"

#include "kwik/bridge/host_state.h"

#include "kwik/engine/vm_callbacks.h"
#include "kwik/bridge/binding_registry.h"
#include "kwik/core/log.h"

#include "kwik/std_umbrella.h"

namespace {
struct HostStateEntry {
    StateData *sd = nullptr;    // 写 backing data
    void *statePtr = nullptr;   // BindingRegistry 的 (state,key) 键（JS State 对象指针）
    JSValue stateObj = JS_UNDEFINED;    // GC root：宿主句柄存活期间钉住 JS State 对象
};

using PendingValue = std::variant<double, bool, std::string>;

// JSContext* → (name → entry)。UI 线程独占；finalizer/clear 同步维护。
std::unordered_map<JSContext *, std::unordered_map<std::string, HostStateEntry>> g_states;
// 宿主先写、JS HostState 尚未构造时的 latest 值；构造时回填。
std::unordered_map<JSContext *, std::unordered_map<std::string, std::unordered_map<std::string, PendingValue>>> g_pending;

HostStateEntry *findState(JSContext *ctx, const std::string &name) {
    auto ctxIt = g_states.find(ctx);
    if (ctxIt == g_states.end()) return nullptr;
    auto it = ctxIt->second.find(name);
    return it == ctxIt->second.end() ? nullptr : &it->second;
}

JSValue pendingToJS(JSContext *ctx, const PendingValue &v) {
    return std::visit(
        [ctx](auto &&arg) -> JSValue {
            using T = std::decay_t<decltype(arg)>;
            if constexpr (std::is_same_v<T, double>) return JS_NewFloat64(ctx, arg);
            else if constexpr (std::is_same_v<T, bool>) return JS_NewBool(ctx, arg);
            else return JS_NewStringLen(ctx, arg.data(), arg.size());
        },
        v);
}

void applyPending(JSContext *ctx, const std::string &name, StateData *sd) {
    auto ctxIt = g_pending.find(ctx);
    if (ctxIt == g_pending.end()) return;
    auto nameIt = ctxIt->second.find(name);
    if (nameIt == ctxIt->second.end()) return;

    for (const auto &[key, value] : nameIt->second) {
        JSAtom atom = JS_NewAtomLen(ctx, key.data(), key.size());
        if (atom == JS_ATOM_NULL) continue;
        stateDropNestedForTopKey(ctx, sd, key);
        JS_SetProperty(ctx, sd->data, atom, pendingToJS(ctx, value));
        JS_FreeAtom(ctx, atom);
    }
    ctxIt->second.erase(nameIt);
    if (ctxIt->second.empty()) g_pending.erase(ctxIt);
}

bool writeScalar(JSContext *ctx, const HostStateEntry &entry, const std::string &key, NativeScalar scalar) {
    StateData *sd = entry.sd;
    // 原生标量直写槽：值先落 shadow；命中纯 C++ ref 绑定直接转 TypedProp
    // 写 View，不构造 JSValue 也不调用 QuickJS 读写。JS/expr 读取该 key 时
    // 由 state_get_property 物化回 data；类型不兼容的绑定回退 JS 路径。
    sd->nativeScalars[key] = std::move(scalar);

    NativeNotifyResult nr = NativeNotifyResult::None;
    const NativeScalar &stored = sd->nativeScalars[key];
    if (stored.kind == NativeScalar::Kind::Number)
        nr = notifyNativeStateNumber(entry.statePtr, key.c_str(), stored.number);
    else if (stored.kind == NativeScalar::Kind::Bool)
        nr = notifyNativeStateBool(entry.statePtr, key.c_str(), stored.boolean);
    else
        nr = notifyNativeStateString(entry.statePtr, key.c_str(), stored.text);

    if (nr == NativeNotifyResult::Fallback) {
        materializeNativeScalar(ctx, sd, key.c_str());
        JSAtom atom = JS_NewAtomLen(ctx, key.data(), key.size());
        if (atom == JS_ATOM_NULL) return false;
        JSValue current = JS_GetProperty(ctx, sd->data, atom);
        JS_FreeAtom(ctx, atom);
        if (JS_IsException(current)) {
            JS_FreeValue(ctx, current);
            return false;
        }
        if (auto incCb = get_incremental_callback_for(ctx)) incCb(entry.statePtr, key.c_str(), ctx, current);
        JS_FreeValue(ctx, current);
    }

    const bool rootRead = exprStateKeyReadByRootRender(entry.statePtr, key.c_str());
    exprNotifyStateWrite(entry.statePtr, key.c_str());

    // 与 JS 侧 State 写入同语义：expr/ref 直写不重建整树；仅旧根渲染
    // 读取过的 key（或 autoRender:true）保留兼容自动重建。
    bool autoNeed = false;
    if (sd->autoRenderMode > 0)
        autoNeed = true;
    else if (sd->autoRenderMode == 0)
        autoNeed = rootRead;
    if (autoNeed) {
        if (auto renCb = get_render_callback_for(ctx)) renCb();
    }
    return true;
}
}    // namespace

bool HostStateRegistry::registerState(JSContext *ctx, const std::string &name, void *stateData, void *statePtr) {
    if (!ctx || name.empty() || !stateData || !statePtr) return false;
    auto *sd = static_cast<StateData *>(stateData);
    // 根引用：State 对象在 JS 侧无其它引用时也不被 GC 回收（否则 finalizer
    // 释放 StateData 而宿主仍持裸指针写入 → UAF）。
    JSValue root = JS_DupValue(ctx, JS_MKPTR(JS_TAG_OBJECT, statePtr));
    auto &entries = g_states[ctx];
    JSValue oldRoot = JS_UNDEFINED;
    if (auto it = entries.find(name); it != entries.end()) oldRoot = it->second.stateObj;
    entries[name] = HostStateEntry{sd, statePtr, root};
    if (!JS_IsUndefined(oldRoot)) JS_FreeValue(ctx, oldRoot);
    applyPending(ctx, name, sd);    // 宿主先写的 latest 覆盖 JS 初始值
    return true;
}

void HostStateRegistry::unregisterState(void *stateData) {
    auto *sd = static_cast<StateData *>(stateData);
    for (auto ctxIt = g_states.begin(); ctxIt != g_states.end();) {
        auto &entries = ctxIt->second;
        for (auto it = entries.begin(); it != entries.end();) {
            if (it->second.sd == sd) {
                // 调用方是 state_finalizer：对象已在回收中，根引用由 clear()
                // 先移表再释放，这里只摘登记，不能再对同一对象 JS_FreeValue
                it = entries.erase(it);
            } else {
                ++it;
            }
        }
        if (entries.empty())
            ctxIt = g_states.erase(ctxIt);
        else
            ++ctxIt;
    }
}

void HostStateRegistry::clear(JSContext *ctx) {
    auto it = g_states.find(ctx);
    if (it != g_states.end()) {
        // 先移表再释放根引用：JS_FreeValue 可能同步触发 state_finalizer →
        // unregisterState，须避免在迭代/擦除中重入修改同一 map
        auto entries = std::move(it->second);
        g_states.erase(it);
        for (auto &[name, entry] : entries) {
            (void)name;
            if (!JS_IsUndefined(entry.stateObj)) JS_FreeValue(ctx, entry.stateObj);
        }
    }
    g_pending.erase(ctx);
}

bool HostStateRegistry::has(JSContext *ctx, const std::string &name) {
    return findState(ctx, name) != nullptr;
}

std::size_t HostStateRegistry::count(JSContext *ctx) {
    auto it = g_states.find(ctx);
    return it == g_states.end() ? 0 : it->second.size();
}

bool HostStateRegistry::setNumber(JSContext *ctx, const std::string &name, const std::string &key, double value) {
    if (!ctx || !std::isfinite(value)) return false;
    if (auto *found = findState(ctx, name)) {
        HostStateEntry entry = *found;    // 拷贝 entry：避免写路径 JS 分配触发 finalizer/表变更后悬空
        JSValue guard = JS_DupValue(ctx, entry.stateObj);
        NativeScalar scalar;
        scalar.kind = NativeScalar::Kind::Number;
        scalar.number = value;
        bool ok = writeScalar(ctx, entry, key, std::move(scalar));
        JS_FreeValue(ctx, guard);
        return ok;
    }
    g_pending[ctx][name][key] = value;    // JS HostState 尚未构造：存 latest
    return true;
}

bool HostStateRegistry::setBool(JSContext *ctx, const std::string &name, const std::string &key, bool value) {
    if (!ctx) return false;
    if (auto *found = findState(ctx, name)) {
        HostStateEntry entry = *found;
        JSValue guard = JS_DupValue(ctx, entry.stateObj);
        NativeScalar scalar;
        scalar.kind = NativeScalar::Kind::Bool;
        scalar.boolean = value;
        bool ok = writeScalar(ctx, entry, key, std::move(scalar));
        JS_FreeValue(ctx, guard);
        return ok;
    }
    g_pending[ctx][name][key] = value;
    return true;
}

bool HostStateRegistry::setString(JSContext *ctx, const std::string &name, const std::string &key,
                                  const std::string &value) {
    if (!ctx) return false;
    if (auto *found = findState(ctx, name)) {
        HostStateEntry entry = *found;
        JSValue guard = JS_DupValue(ctx, entry.stateObj);
        NativeScalar scalar;
        scalar.kind = NativeScalar::Kind::String;
        scalar.text = value;
        bool ok = writeScalar(ctx, entry, key, std::move(scalar));
        JS_FreeValue(ctx, guard);
        return ok;
    }
    g_pending[ctx][name][key] = value;
    return true;
}
