module;

#include "quickjs.h"

module kwik.bridge.binding_registry;

import kwik.core.types;
import kwik.core.timer;
import kwik.element.view;
import kwik.element.typed_prop;
import kwik.core.color_parser;
import kwik.engine.vm_callbacks;
import kwik.core.log;
import kwik.animation.engine;   // AnimationEngine / AnimationDesc
import kwik.core.prop_meta;     // propIdFromName / getPropMeta
import kwik.bridge.props_parser;    // parseEdgeInsets（增量侧多形态转换与 parse 同源）
import kwik.engine.js_value;        // JSValueRef（RAII 包转 parseEdgeInsets 入参）

import std;

// ═══════════════════════════════════════════════════════════════════════════
// 运行期服务作用域 — 按运行时路由（多窗口/多树隔离）
//
// RuntimeScope 在线程本地安装当前 RuntimeServices；作用域内的桥面调用都
// 解析到本运行时。作用域外退回落旧全局单槽（仅 headless/测试兼容），
// KwikRuntime 不再写这些全局槽，teardown 不会误清其他运行时。
// ═══════════════════════════════════════════════════════════════════════════
namespace {
thread_local RuntimeServices t_activeServices{};
thread_local bool t_hasActiveServices = false;

// 旧全局槽（headless/单测兼容）
BindingRegistry *s_activeRegistry = nullptr;
void *s_registeredWindow = nullptr;
void *s_registeredFrameStats = nullptr;
void *s_registeredClipboard = nullptr;
SourceRegistry *s_registeredSourceRegistry = nullptr;

// 静态桥接函数，匹配 IncrementalCallback C 函数指针签名 ──
bool registryIncrementalCallbackImpl(void *statePtr, const char *key, JSContext *ctx, JSValueConst newValue) {
    BindingRegistry *reg = getRegisteredRegistry();
    return reg ? reg->notify(statePtr, key ? key : "", ctx, newValue) : false;
}
}    // namespace

RuntimeScope::RuntimeScope(const RuntimeServices &services, const void *timerOwner)
    : prevServices_(t_activeServices), hadPrev_(t_hasActiveServices),
      prevTimerOwner_(CoreTimer::swapOwner(timerOwner)) {
    t_activeServices = services;
    t_hasActiveServices = true;
}

RuntimeScope::~RuntimeScope() {
    CoreTimer::swapOwner(prevTimerOwner_);
    if (hadPrev_) {
        t_activeServices = prevServices_;
    } else {
        t_activeServices = RuntimeServices{};
        t_hasActiveServices = false;
    }
}

void setRegisteredRegistry(BindingRegistry *reg) {
    s_activeRegistry = reg;
    set_incremental_callback(reg ? &registryIncrementalCallbackImpl : nullptr);
}

BindingRegistry *getRegisteredRegistry() {
    return t_hasActiveServices ? t_activeServices.registry : s_activeRegistry;
}

void setRegisteredWindow(void *window) { s_registeredWindow = window; }

void *getRegisteredWindow() {
    return t_hasActiveServices ? t_activeServices.window : s_registeredWindow;
}

void setRegisteredFrameStats(void *source) { s_registeredFrameStats = source; }

void *getRegisteredFrameStats() {
    return t_hasActiveServices ? t_activeServices.frameStats : s_registeredFrameStats;
}

void setRegisteredClipboard(void *svc) { s_registeredClipboard = svc; }

void *getRegisteredClipboard() {
    return t_hasActiveServices ? t_activeServices.clipboard : s_registeredClipboard;
}

void setRegisteredSourceRegistry(SourceRegistry *registry) { s_registeredSourceRegistry = registry; }

SourceRegistry *getRegisteredSourceRegistry() {
    return t_hasActiveServices ? t_activeServices.sourceRegistry : s_registeredSourceRegistry;
}

// 根渲染作用域与增量回调按 JSContext 挂接（每上下文一份，多运行时隔离）
void exprInstallHooks(JSContext *ctx) {
    auto rootScopeHook = [](bool entering) {
        if (entering)
            exprBeginRootRenderTracking();
        else
            exprEndRootRenderTracking();
    };
    if (ctx) {
        set_root_scope_callback_for(ctx, rootScopeHook);
        set_incremental_callback_for(ctx, &registryIncrementalCallbackImpl);
    } else {
        set_root_scope_callback(std::move(rootScopeHook));
        set_incremental_callback(&registryIncrementalCallbackImpl);
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// jsValueToTypedProp — JSValue → TypedProp 按类型转换
//
// 类型与 PropType 的对应关系：
//   PropType::Bool   → bool
//   PropType::Int    → std::int64_t
//   PropType::Float  → double
//   PropType::String → std::string
//   PropType::Color  → Color（通过 parseColor 解析 "#RRGGBB"）
//   Unknown 或其他   → std::monostate
// ═══════════════════════════════════════════════════════════════════════════

TypedProp jsValueToTypedProp(JSContext *ctx, JSValueConst value, PropType type) {
    switch (type) {
    case PropType::Bool: return static_cast<bool>(JS_ToBool(ctx, value));

    case PropType::Int: {
        std::int32_t i = 0;
        JS_ToInt32(ctx, &i, value);
        return static_cast<std::int64_t>(i);
    }

    case PropType::Float: {
        double d = 0;
        JS_ToFloat64(ctx, &d, value);
        // 非有限数值（百分比串态/NaN 残留等）拒绝：与 parse 期有限性纪律
        // 同源，防 NaN 沿增量写入链污染布局
        if (!std::isfinite(d)) { return std::monostate{}; }
        return d;
    }

    case PropType::String: {
        const char *s = JS_ToCString(ctx, value);
        std::string result(s ? s : "");
        if (s) JS_FreeCString(ctx, s);
        return result;
    }

    case PropType::Color: {
        const char *s = JS_ToCString(ctx, value);
        Color c = parseColor(s ? s : "");
        if (s) JS_FreeCString(ctx, s);
        return c;
    }

    case PropType::EdgeInsets: {
        // 字符串形态无边距语义，拒之不由增量落笔；数值/数组[1]/[2]/[4]/对象
        // 多形态经 parseEdgeInsets 与 parse 期同源解析
        if (JS_IsString(value)) { return std::monostate{}; }
        JSValueRef rv(ctx, JS_DupValue(ctx, value));
        return parseEdgeInsets(rv);
    }

    default: return std::monostate{};
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// BindingRegistry 成员实现
// ═══════════════════════════════════════════════════════════════════════════

void BindingRegistry::bind(void *statePtr, const std::string &key, View *view, const std::string &propName,
                           bool dataOnly) {
    // E9 查重：reconcile 复用路径每轮重绑，纯 insert 会同键无界增长，
    // notify 重复 setPropertyTyped/transition N 倍——同 (state,key,view,prop)
    // 已存在则更新 dataOnly 标记后跳过
    auto range = bindings_.equal_range(BindingKey{statePtr, key});
    for (auto it = range.first; it != range.second; ++it) {
        if (it->second.view == view && it->second.propName == propName) {
            it->second.dataOnly = dataOnly;
            return;
        }
    }
    bindings_.insert({{statePtr, key}, {view, propName, dataOnly}});
}

void BindingRegistry::clear() {
    bindings_.clear();
}

void BindingRegistry::unbind(View *view) {
    for (auto it = bindings_.begin(); it != bindings_.end();) {
        if (it->second.view == view)
            it = bindings_.erase(it);
        else
            ++it;
    }
}

// unbindSubtree — 整子树解绑（稳N1：销毁子树前调用）。
// 递归清根+全部后代的增量条目与反向绑定，防后代条目悬空被 notify 命中。
void BindingRegistry::unbindSubtree(View *root) {
    if (!root) return;
    unbind(root);            // 本节点增量绑定条目
    root->clearBinding();    // 反向 State 绑定（持 JS 引用）
    for (auto &child : root->children) unbindSubtree(child.get());    // children 为 public
    // ListLayout/LazyList 的 header/footer 独立存储于 children 外，同样递归解绑
    root->forEachDetachedChild([this](View *detached) { unbindSubtree(detached); });
}

// ═══════════════════════════════════════════════════════════════════════════
// tryStartTransition — 隐式 transition（State 增量更新的自动补间）
//
// 全部条件满足才启动过渡（否则返回 false，走原直写路径）：
//   1. view 声明了 transitionDuration > 0
//   2. 属性为已知 PropId 且非布局属性（width/height/padding/margin 直接跳变，v1 排除）
//   3. 新值为可补间类型（double / Color / EdgeInsets；bool/int64/Transform 视为 flip）
//   4. view 有非空 id（动画引擎按 viewId 定位 target）
//
// from = readPropValue(prop)：动画进行中读到的是插值中间值，过渡被打断时
// 从当前插值位置平滑续到新目标。启动后值由动画逐帧 applyAnimationFrame
// 写入（含 markDirty），因此这里不再直写、也不重复 markDirty。
// ═══════════════════════════════════════════════════════════════════════════
static bool tryStartTransition(View *view, const std::string &name, const TypedProp &to) {
    if (view->props.transitionDuration <= 0.0f) return false;

    PropId prop = propIdFromName(name);
    if (prop == kPropInvalid) return false;

    const PropMeta &meta = getPropMeta(prop);
    if (meta.flags & PropFlags::Layout) return false;             // 布局属性直接跳变
    if (!std::holds_alternative<double>(to) &&
        !std::holds_alternative<Color>(to) &&
        !std::holds_alternative<EdgeInsets>(to)) return false;    // flip 型直接写
    if (view->props.id.empty()) return false;                     // 引擎按 id 定位

    View *root = view;
    while (root->parent()) root = root->parent();                 // 根节点（target_ 解析用）

    AnimationDesc desc;
    desc.viewId   = view->props.id;
    desc.prop     = prop;
    desc.from     = view->readPropValue(prop);   // 当前值（动画中即中间值，打断续插平滑）
    desc.to       = to;
    desc.duration = view->props.transitionDuration;
    desc.easing   = {};                          // 默认 Ease（平滑减速）
    auto *engine = static_cast<AnimationEngine *>(root->treeService(View::kSvcAnimEngine));
    if (!engine) return false;                   // headless/未接线树：退回直写
    engine->start(desc.viewId, desc, root);
    return true;
}

bool applyViewPropUpdate(View *view, const std::string &propName, const TypedProp &value) {
    if (!view) return false;
    // 隐式 transition 路径与 ref 增量同源：满足条件时由动画引擎逐帧写入
    if (tryStartTransition(view, propName, value)) return true;
    if (!view->setPropertyTyped(propName.c_str(), value)) return false;
    view->markDirty();
    return true;
}

bool BindingRegistry::notify(void *statePtr, const std::string &key, JSContext *ctx, JSValueConst newValue) {
    lastNotifyDataOnly_ = false;
    BindingKey bk{statePtr, key};
    auto range = bindings_.equal_range(bk);
    if (range.first == range.second) return false;

    // dup 新值，避免遍历中多次读取时 refcount 问题
    JSValue val = JS_DupValue(ctx, newValue);

    // handled 判定收窄（N1）：至少一个绑定真正消费（propMeta 有该属性的
    // 类型记录并完成写入）才算 handled——仅有残留条目而属性已不可写时
    // 返回 false，调用方按未处理口径走
    bool handled = false;
    bool allDataOnly = true;

    for (auto it = range.first; it != range.second; ++it) {
        View *view = it->second.view;
        const std::string &propName = it->second.propName;
        if (!it->second.dataOnly) allDataOnly = false;

        // 查 TypedPropMap 获得 parse 阶段记录的类型信息
        PropEntry *entry = view->propMeta.find(propName);
        if (!entry) continue;

        // 将 JSValue 按原始 C++ 类型转为 TypedProp
        TypedProp typed = jsValueToTypedProp(ctx, val, entry->typeHint);
        // 转换不出的形态不落笔亦不视作已处理（防非有限/未识别值沿写入链
        // 扩散；调用方按未处理口径收场）
        if (std::holds_alternative<std::monostate>(typed)) { continue; }
        handled = true;

        // 类型安全写入，不触发 binding_ 写回（避免循环）
        // 隐式 transition：条件满足则启动自动补间，值由动画逐帧 applyAnimationFrame
        // 写入（含 markDirty），故过渡时跳过直写与重复 markDirty
        if (!tryStartTransition(view, propName, typed)) {
            view->setPropertyTyped(propName.c_str(), typed);
            view->markDirty();
        }
    }

    lastNotifyDataOnly_ = handled && allDataOnly;
    JS_FreeValue(ctx, val);
    return handled;
}

bool lastBindingNotifyDataOnly() {
    BindingRegistry *reg = getRegisteredRegistry();
    return reg ? reg->lastNotifyDataOnly() : false;
}

bool BindingRegistry::hasBinding(View *view, std::string_view propName) const {
    for (const auto &entry : bindings_) {
        if (entry.second.view == view && entry.second.propName == propName) return true;
    }
    return false;
}

bool BindingRegistry::hasKeyBinding(void *statePtr, const std::string &key) const {
    auto range = bindings_.equal_range(BindingKey{statePtr, key});
    return range.first != range.second;
}

namespace {
// HostState 标量直转 TypedProp（只覆盖与 JS 语义无歧义的组合；其余回退 JS 路径）
bool scalarToTyped(int kind, double number, bool boolean, const std::string &text, PropType type,
                   TypedProp &out) {
    switch (type) {
    case PropType::Bool:
        if (kind == 0) out = (number != 0.0 && !std::isnan(number));
        else if (kind == 1) out = boolean;
        else out = !text.empty();
        return true;
    case PropType::Int:
        if (kind == 0) {
            if (!std::isfinite(number)) return false;
            double t = std::trunc(number);
            if (t < -2147483648.0 || t > 2147483647.0) return false;
            out = static_cast<std::int64_t>(static_cast<std::int32_t>(t));
        } else if (kind == 1) {
            out = static_cast<std::int64_t>(boolean ? 1 : 0);
        } else {
            return false;
        }
        return true;
    case PropType::Float:
        if (kind == 0) {
            if (!std::isfinite(number)) return false;
            out = number;
        } else if (kind == 1) {
            out = boolean ? 1.0 : 0.0;
        } else {
            return false;
        }
        return true;
    case PropType::String:
        if (kind == 2) out = text;
        else if (kind == 1) out = std::string(boolean ? "true" : "false");
        else return false;
        return true;
    case PropType::Color:
        if (kind == 2) out = parseColor(text);
        else return false;
        return true;
    default:
        return false;
    }
}
}    // namespace

NativeNotifyResult BindingRegistry::notifyNativeScalar(void *statePtr, const char *key, int kind, double number,
                                                      bool boolean, const std::string &text) {
    if (!statePtr || !key) return NativeNotifyResult::None;
    BindingKey bk{statePtr, key};
    auto range = bindings_.equal_range(bk);
    if (range.first == range.second) return NativeNotifyResult::None;

    struct PendingUpdate {
        View *view;
        const std::string *propName;
        TypedProp value;
    };
    std::vector<PendingUpdate> pending;
    bool allDataOnly = true;
    for (auto it = range.first; it != range.second; ++it) {
        View *view = it->second.view;
        const std::string &propName = it->second.propName;
        PropEntry *entry = view ? view->propMeta.find(propName) : nullptr;
        if (!entry) return NativeNotifyResult::Fallback;
        TypedProp typed;
        if (!scalarToTyped(kind, number, boolean, text, entry->typeHint, typed))
            return NativeNotifyResult::Fallback;
        if (!it->second.dataOnly) allDataOnly = false;
        pending.push_back({view, &propName, std::move(typed)});
    }
    for (auto &p : pending) {
        if (!tryStartTransition(p.view, *p.propName, p.value)) {
            p.view->setPropertyTyped(p.propName->c_str(), p.value);
            p.view->markDirty();
        }
    }
    lastNotifyDataOnly_ = !pending.empty() && allDataOnly;
    return NativeNotifyResult::Handled;
}

NativeNotifyResult BindingRegistry::notifyNativeNumber(void *statePtr, const char *key, double value) {
    return notifyNativeScalar(statePtr, key, 0, value, false, std::string{});
}

NativeNotifyResult BindingRegistry::notifyNativeBool(void *statePtr, const char *key, bool value) {
    return notifyNativeScalar(statePtr, key, 1, 0.0, value, std::string{});
}

NativeNotifyResult BindingRegistry::notifyNativeString(void *statePtr, const char *key, const std::string &value) {
    return notifyNativeScalar(statePtr, key, 2, 0.0, false, value);
}

NativeNotifyResult notifyNativeStateNumber(void *statePtr, const char *key, double value) {
    return s_activeRegistry ? s_activeRegistry->notifyNativeNumber(statePtr, key, value) : NativeNotifyResult::None;
}

NativeNotifyResult notifyNativeStateBool(void *statePtr, const char *key, bool value) {
    return s_activeRegistry ? s_activeRegistry->notifyNativeBool(statePtr, key, value) : NativeNotifyResult::None;
}

NativeNotifyResult notifyNativeStateString(void *statePtr, const char *key, const std::string &value) {
    return s_activeRegistry ? s_activeRegistry->notifyNativeString(statePtr, key, value)
                            : NativeNotifyResult::None;
}

