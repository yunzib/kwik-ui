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

bool writeScalar(JSContext *ctx, HostStateEntry &entry, const std::string &key, NativeScalar scalar) {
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
        if (auto incCb = get_incremental_callback()) incCb(entry.statePtr, key.c_str(), ctx, current);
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
        if (auto renCb = get_render_callback()) renCb();
    }
    return true;
}
}    // namespace

bool HostStateRegistry::registerState(JSContext *ctx, const std::string &name, void *stateData, void *statePtr) {
    if (!ctx || name.empty() || !stateData) return false;
    auto *sd = static_cast<StateData *>(stateData);
    g_states[ctx][name] = HostStateEntry{sd, statePtr};
    applyPending(ctx, name, sd);    // 宿主先写的 latest 覆盖 JS 初始值
    return true;
}

void HostStateRegistry::unregisterState(void *stateData) {
    auto *sd = static_cast<StateData *>(stateData);
    for (auto ctxIt = g_states.begin(); ctxIt != g_states.end();) {
        auto &entries = ctxIt->second;
        for (auto it = entries.begin(); it != entries.end();) {
            if (it->second.sd == sd)
                it = entries.erase(it);
            else
                ++it;
        }
        if (entries.empty())
            ctxIt = g_states.erase(ctxIt);
        else
            ++ctxIt;
    }
}

void HostStateRegistry::clear(JSContext *ctx) {
    g_states.erase(ctx);
    g_pending.erase(ctx);
}

bool HostStateRegistry::has(JSContext *ctx, const std::string &name) {
    return findState(ctx, name) != nullptr;
}

bool HostStateRegistry::setNumber(JSContext *ctx, const std::string &name, const std::string &key, double value) {
    if (!ctx || !std::isfinite(value)) return false;
    if (auto *entry = findState(ctx, name)) {
        NativeScalar scalar;
        scalar.kind = NativeScalar::Kind::Number;
        scalar.number = value;
        return writeScalar(ctx, *entry, key, std::move(scalar));
    }
    g_pending[ctx][name][key] = value;    // JS HostState 尚未构造：存 latest
    return true;
}

bool HostStateRegistry::setBool(JSContext *ctx, const std::string &name, const std::string &key, bool value) {
    if (!ctx) return false;
    if (auto *entry = findState(ctx, name)) {
        NativeScalar scalar;
        scalar.kind = NativeScalar::Kind::Bool;
        scalar.boolean = value;
        return writeScalar(ctx, *entry, key, std::move(scalar));
    }
    g_pending[ctx][name][key] = value;
    return true;
}

bool HostStateRegistry::setString(JSContext *ctx, const std::string &name, const std::string &key,
                                  const std::string &value) {
    if (!ctx) return false;
    if (auto *entry = findState(ctx, name)) {
        NativeScalar scalar;
        scalar.kind = NativeScalar::Kind::String;
        scalar.text = value;
        return writeScalar(ctx, *entry, key, std::move(scalar));
    }
    g_pending[ctx][name][key] = value;
    return true;
}
