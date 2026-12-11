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
        JS_SetProperty(ctx, sd->data, atom, pendingToJS(ctx, value));
        JS_FreeAtom(ctx, atom);
    }
    ctxIt->second.erase(nameIt);
    if (ctxIt->second.empty()) g_pending.erase(ctxIt);
}

bool writeValue(JSContext *ctx, HostStateEntry &entry, const std::string &key, JSValue value) {
    StateData *sd = entry.sd;
    JSAtom atom = JS_NewAtomLen(ctx, key.data(), key.size());
    if (atom == JS_ATOM_NULL) {
        JS_FreeValue(ctx, value);
        return false;
    }
    // 写 backing data：不经过 State exotic set_property trap，避免重复 JS 通知；
    // 后续手动走 BindingRegistry/renCb，与 JS 侧赋值同一出口。
    if (JS_SetProperty(ctx, sd->data, atom, value) < 0) {
        JS_FreeAtom(ctx, atom);
        return false;
    }

    JSValue current = JS_GetProperty(ctx, sd->data, atom);
    JS_FreeAtom(ctx, atom);
    if (JS_IsException(current)) {
        JS_FreeValue(ctx, current);
        return false;
    }

    bool handled = false;
    bool dataOnly = false;
    if (auto incCb = get_incremental_callback()) {
        handled = incCb(entry.statePtr, key.c_str(), ctx, current);
        if (handled) dataOnly = lastBindingNotifyDataOnly();
    }
    JS_FreeValue(ctx, current);

    // 普通/混合绑定仍需 reconcile；dataOnly 只保留脏区重绘。
    if (auto renCb = get_render_callback(); renCb && !(handled && dataOnly)) renCb();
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
    if (auto *entry = findState(ctx, name)) return writeValue(ctx, *entry, key, JS_NewFloat64(ctx, value));
    g_pending[ctx][name][key] = value;    // JS HostState 尚未构造：存 latest
    return true;
}

bool HostStateRegistry::setBool(JSContext *ctx, const std::string &name, const std::string &key, bool value) {
    if (!ctx) return false;
    if (auto *entry = findState(ctx, name)) return writeValue(ctx, *entry, key, JS_NewBool(ctx, value));
    g_pending[ctx][name][key] = value;
    return true;
}

bool HostStateRegistry::setString(JSContext *ctx, const std::string &name, const std::string &key,
                                  const std::string &value) {
    if (!ctx) return false;
    if (auto *entry = findState(ctx, name))
        return writeValue(ctx, *entry, key, JS_NewStringLen(ctx, value.data(), value.size()));
    g_pending[ctx][name][key] = value;
    return true;
}
