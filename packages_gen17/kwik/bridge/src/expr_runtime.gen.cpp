// ============================================================================
// 模块实现: kwik.bridge.binding_registry — expr 反应层（节点级动态表达式）
//
// 组成:
//   1. 依赖索引: (statePtr,key) → ReactiveSlot*，State 写入时标脏命中槽位
//   2. 读取追踪: State exotic get_property / 嵌套 Proxy get 打点；
//      根渲染作用域记录旧派生 UI 读取的 key（兼容自动重建判定）
//   3. 按帧合并: markDirty 入队，运行时调用 exprFlushPending 逐槽求值
//   4. 属性槽位: 解析 props 中 __expr_<prop>Fn 隐藏键，初始求值捕获依赖，
//      失效后重算 → TypedProp 比较 → setPropertyTyped + markDirty/transition
// ============================================================================

#include "quickjs.h"

#include "kwik/bridge/binding_registry.h"

#include "kwik/element/view.h"
#include "kwik/element/typed_prop.h"
#include "kwik/core/types.h"
#include "kwik/core/prop_meta.h"
#include "kwik/core/log.h"
#include "kwik/engine/js_value.h"
#include "kwik/engine/vm_callbacks.h"

#include "kwik/std_umbrella.h"

namespace {

struct DepHash {
    std::size_t operator()(const ExprDep &d) const {
        return std::hash<void *>{}(d.statePtr) ^ (std::hash<std::string>{}(d.key) << 1);
    }
};

struct DepEq {
    bool operator()(const ExprDep &a, const ExprDep &b) const {
        return a.statePtr == b.statePtr && a.key == b.key;
    }
};

// (statePtr,key) → 订阅槽位
std::unordered_map<ExprDep, std::vector<ReactiveSlot *>, DepHash, DepEq> g_depIndex;
// (statePtr,key) → 写入版本（求值期间写入检测，防丢失更新）
std::unordered_map<ExprDep, std::uint64_t, DepHash, DepEq> g_versions;
std::uint64_t g_versionCounter = 0;
// 最近一次根渲染读取的 State key（未被 expr/ref 抑制）
std::unordered_set<ExprDep, DepHash, DepEq> g_rootReads;
// 已告警的根读 key（每 key 只提示一次，防刷屏）
std::unordered_set<ExprDep, DepHash, DepEq> g_warnedRootReads;
int g_rootTrackingDepth = 0;
int g_suppressDepth = 0;

struct CaptureState {
    ReactiveSlot *slot = nullptr;
    std::vector<ExprDep> deps;
    std::vector<std::uint64_t> versions;
    CaptureState *prev = nullptr;
};
CaptureState *g_capture = nullptr;

std::deque<ReactiveSlot *> g_queue;
bool g_structuralChanged = false;

std::uint64_t currentVersion(const ExprDep &dep) {
    auto it = g_versions.find(dep);
    return it == g_versions.end() ? 0 : it->second;
}

void unindexSlotDeps(ReactiveSlot *slot, const std::vector<ExprDep> &deps) {
    for (const auto &dep : deps) {
        auto it = g_depIndex.find(dep);
        if (it == g_depIndex.end()) continue;
        auto &list = it->second;
        list.erase(std::remove(list.begin(), list.end(), slot), list.end());
        if (list.empty()) g_depIndex.erase(it);
    }
}

void indexSlotDeps(ReactiveSlot *slot, const std::vector<ExprDep> &deps) {
    for (const auto &dep : deps) {
        auto &list = g_depIndex[dep];
        if (std::find(list.begin(), list.end(), slot) == list.end()) list.push_back(slot);
    }
}

bool typedPropEqual(const TypedProp &a, const TypedProp &b) {
    if (a.index() != b.index()) return false;
    return std::visit(
        [&b](const auto &lhs) -> bool {
            using T = std::decay_t<decltype(lhs)>;
            const T *rhs = std::get_if<T>(&b);
            if (!rhs) return false;
            if constexpr (std::is_same_v<T, std::monostate>) {
                return true;
            } else {
                return lhs == *rhs;
            }
        },
        a);
}

PropType inferExprHint(View *view, const std::string &propName) {
    if (auto *entry = view->propMeta.find(propName)) return entry->typeHint;
    PropId prop = propIdFromName(propName);
    if (prop == kPropInvalid) return PropType::String;
    const PropMeta &pm = getPropMeta(prop);
    if (!pm.reader) return PropType::String;
    TypedProp expect = pm.reader(view->props);
    if (std::get_if<double>(&expect)) return PropType::Float;
    if (std::get_if<std::int64_t>(&expect)) return PropType::Int;
    if (std::get_if<bool>(&expect)) return PropType::Bool;
    if (std::get_if<Color>(&expect)) return PropType::Color;
    if (std::get_if<EdgeInsets>(&expect)) return PropType::EdgeInsets;
    return PropType::String;
}

// 属性级 expr 槽：单个 prop 一个 ReactiveSlot
class PropExprSlot final : public ReactiveSlot {
public:
    PropExprSlot(View *view, std::string propName, JSContext *ctx, JSValueConst fn, PropType hint) :
        ReactiveSlot(ctx, fn), view_(view), propName_(std::move(propName)), typeHint_(hint) {
        captureInitial();
    }

    void setTypeHint(PropType hint) { typeHint_ = hint; }

    void evaluateSlot() override {
        bool ok = false;
        JSValue result = evalTracked(ok);
        if (!ok) {
            js_log_pending_exception(ctx_, "expr");
            JS_FreeValue(ctx_, result);
            return;
        }
        applyResult(result);
        JS_FreeValue(ctx_, result);
    }

private:
    // 初始值已由工厂 resolveAllRefProps 求值并参与 parse；这里只求值捕获
    // 依赖（记录 lastTyped 用于首次失效比较），不重复写 View
    void captureInitial() {
        bool ok = false;
        JSValue result = evalTracked(ok);
        if (!ok) {
            js_log_pending_exception(ctx_, "expr");
            JS_FreeValue(ctx_, result);
            return;
        }
        TypedProp typed = jsValueToTypedProp(ctx_, result, typeHint_);
        JS_FreeValue(ctx_, result);
        if (!std::holds_alternative<std::monostate>(typed)) {
            lastTyped_ = std::move(typed);
            hasLast_ = true;
        }
    }

    void applyResult(JSValueConst result) {
        TypedProp typed = jsValueToTypedProp(ctx_, result, typeHint_);
        if (std::holds_alternative<std::monostate>(typed)) return;
        if (hasLast_ && typedPropEqual(lastTyped_, typed)) return;
        lastTyped_ = typed;
        hasLast_ = true;
        if (view_) applyViewPropUpdate(view_, propName_, lastTyped_);
    }

    View *view_ = nullptr;
    std::string propName_;
    PropType typeHint_ = PropType::String;
    TypedProp lastTyped_;
    bool hasLast_ = false;
};

struct NodeExprState {
    std::unordered_map<std::string, std::unique_ptr<PropExprSlot>> props;
};

void rootScopeHook(bool entering) {
    if (entering) {
        exprBeginRootRenderTracking();
    } else {
        exprEndRootRenderTracking();
    }
}

}    // namespace

// ═══════════════════════════════════════════════════════════════════════════
// ReactiveSlot
// ═══════════════════════════════════════════════════════════════════════════

ReactiveSlot::ReactiveSlot(JSContext *ctx, JSValueConst fn) : ctx_(ctx), fn_(JS_DupValue(ctx, fn)) {}

ReactiveSlot::~ReactiveSlot() {
    unindexSlotDeps(this, deps_);
    deps_.clear();
    if (queued_) {
        auto it = std::find(g_queue.begin(), g_queue.end(), this);
        if (it != g_queue.end()) g_queue.erase(it);
        queued_ = false;
    }
    if (g_capture && g_capture->slot == this) g_capture = g_capture->prev;
    if (ctx_ && !JS_IsUndefined(fn_) && !JS_IsException(fn_)) JS_FreeValue(ctx_, fn_);
    fn_ = JS_UNDEFINED;
}

void ReactiveSlot::markDirty() {
    dirty_ = true;
    if (queued_) return;
    queued_ = true;
    g_queue.push_back(this);
}

JSValue ReactiveSlot::evalTracked(bool &ok) {
    ok = false;
    if (!ctx_ || !JS_IsFunction(ctx_, fn_)) return JS_UNDEFINED;

    // 求值前移除旧依赖（成功后换新、异常则原样恢复）
    std::vector<ExprDep> oldDeps = deps_;
    unindexSlotDeps(this, oldDeps);

    CaptureState cap;
    cap.slot = this;
    cap.prev = g_capture;
    g_capture = &cap;
    JSValue result = JS_Call(ctx_, fn_, JS_UNDEFINED, 0, nullptr);
    g_capture = cap.prev;

    if (JS_IsException(result)) {
        deps_ = std::move(oldDeps);
        indexSlotDeps(this, deps_);
        ok = false;
        return result;
    }

    deps_ = std::move(cap.deps);
    indexSlotDeps(this, deps_);

    // 版本守卫：求值期间读过的 key 若又被写入 → 重新标脏（同帧再求值）
    bool stale = false;
    for (std::size_t i = 0; i < deps_.size() && i < cap.versions.size(); ++i) {
        if (currentVersion(deps_[i]) != cap.versions[i]) {
            stale = true;
            break;
        }
    }
    ok = true;
    if (stale) markDirty();
    return result;
}

// ═══════════════════════════════════════════════════════════════════════════
// 追踪 / 失效 / 调度
// ═══════════════════════════════════════════════════════════════════════════

void exprInstallHooks() {
    set_root_scope_callback(rootScopeHook);
}

void exprBeginRootRenderTracking() {
    if (g_rootTrackingDepth++ == 0) g_rootReads.clear();
}

void exprEndRootRenderTracking() {
    if (g_rootTrackingDepth > 0) --g_rootTrackingDepth;
}

bool exprIsTrackingActive() {
    return g_suppressDepth == 0 && (g_capture != nullptr || g_rootTrackingDepth > 0);
}

void exprPushSuppressTracking() { ++g_suppressDepth; }

void exprPopSuppressTracking() {
    if (g_suppressDepth > 0) --g_suppressDepth;
}

void exprTrackStateRead(void *statePtr, const char *key) {
    if (g_suppressDepth > 0 || !key) return;
    ExprDep dep{statePtr, key};
    if (g_capture) {
        if (std::find(g_capture->deps.begin(), g_capture->deps.end(), dep) == g_capture->deps.end()) {
            g_capture->deps.push_back(dep);
            g_capture->versions.push_back(currentVersion(dep));
        }
        return;
    }
    if (g_rootTrackingDepth > 0) g_rootReads.insert(std::move(dep));
}

void exprNotifyStateWrite(void *statePtr, const char *key) {
    if (!key) return;
    ExprDep dep{statePtr, key};
    g_versions[dep] = ++g_versionCounter;
    auto it = g_depIndex.find(dep);
    bool hasExprSlot = it != g_depIndex.end() && !it->second.empty();
    if (hasExprSlot) {
        // 拷贝订阅列表再标脏：markDirty 只入队不改依赖表，但防御求值/注销重入
        std::vector<ReactiveSlot *> slots = it->second;
        for (ReactiveSlot *slot : slots) {
            if (slot) slot->markDirty();
        }
    }

    // 根渲染直接读过该 key（未包 expr/ref）→ 写入会兼容整树重建；
    // 若没有任何 ref/expr 订阅，提示改成节点级绑定或显式 invalidateTree()。
    if (!hasExprSlot && g_rootReads.find(dep) != g_rootReads.end()) {
        bool hasRef = false;
        if (BindingRegistry *reg = getRegisteredRegistry()) hasRef = reg->hasKeyBinding(statePtr, key);
        if (!hasRef && g_warnedRootReads.insert(dep).second) {
            Log::warn("State key '{}' was read by root render but has no ref/expr subscription; "
                      "writing it falls back to full-tree rebuild. Wrap it in expr/ref or call "
                      "invalidateTree() explicitly.",
                      key);
        }
    }
}

bool exprStateKeyReadByRootRender(void *statePtr, const char *key) {
    if (!key) return false;
    return g_rootReads.find(ExprDep{statePtr, key}) != g_rootReads.end();
}

bool exprHasPendingUpdates() {
    return !g_queue.empty();
}

void exprMarkStructuralChange() {
    g_structuralChanged = true;
}

void exprForgetState(void *statePtr) {
    auto eraseMap = [statePtr](auto &map) {
        for (auto it = map.begin(); it != map.end();) {
            if (it->first.statePtr == statePtr)
                it = map.erase(it);
            else
                ++it;
        }
    };
    auto eraseSet = [statePtr](auto &set) {
        for (auto it = set.begin(); it != set.end();) {
            if (it->statePtr == statePtr)
                it = set.erase(it);
            else
                ++it;
        }
    };
    eraseMap(g_depIndex);
    eraseMap(g_versions);
    eraseSet(g_rootReads);
    eraseSet(g_warnedRootReads);
}

bool exprFlushPending(JSContext *ctx) {
    (void)ctx;
    g_structuralChanged = false;
    std::size_t guard = 0;
    while (!g_queue.empty()) {
        ReactiveSlot *slot = g_queue.front();
        g_queue.pop_front();
        if (!slot) continue;
        slot->onDequeued();
        slot->evaluateSlot();
        if (++guard > 10000) {
            Log::error("exprFlushPending: 单帧求值超过 10000 次，终止本轮刷新（可能存在表达式自写循环）");
            break;
        }
    }
    bool structural = g_structuralChanged;
    g_structuralChanged = false;
    return structural;
}

// ═══════════════════════════════════════════════════════════════════════════
// 属性级 expr 绑定注册（由 element_parser::applyBindings 调用）
// ═══════════════════════════════════════════════════════════════════════════

void exprReconcilePropBindings(View *view, JSContext *ctx, JSValueConst props) {
    if (!view || !ctx || !JS_IsObject(props)) return;

    std::vector<std::pair<std::string, JSValue>> found;    // JSValue 由本函数释放
    JSPropertyEnum *tab = nullptr;
    std::uint32_t len = 0;
    if (JS_GetOwnPropertyNames(ctx, &tab, &len, props, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
        constexpr std::string_view kPrefix = "__expr_";
        constexpr std::string_view kSuffix = "Fn";
        for (std::uint32_t i = 0; i < len; ++i) {
            const char *raw = JS_AtomToCString(ctx, tab[i].atom);
            if (raw) {
                std::string_view name(raw);
                if (name.size() > kPrefix.size() + kSuffix.size() && name.compare(0, kPrefix.size(), kPrefix) == 0
                    && name.compare(name.size() - kSuffix.size(), kSuffix.size(), kSuffix) == 0) {
                    std::string propName(name.substr(kPrefix.size(), name.size() - kPrefix.size() - kSuffix.size()));
                    JSValue fn = JS_GetProperty(ctx, props, tab[i].atom);
                    if (JS_IsFunction(ctx, fn)) {
                        found.emplace_back(std::move(propName), fn);
                    } else {
                        JS_FreeValue(ctx, fn);
                    }
                }
                JS_FreeCString(ctx, raw);
            }
            JS_FreeAtom(ctx, tab[i].atom);
        }
        js_free(ctx, tab);
    }

    auto node = std::static_pointer_cast<NodeExprState>(view->propExprState());
    if (!node && !found.empty()) {
        node = std::make_shared<NodeExprState>();
        view->setPropExprState(node);
    }
    if (!node) {
        for (auto &p : found) JS_FreeValue(ctx, p.second);
        return;
    }

    // 移除本轮 props 中已不存在的 expr 属性（解绑依赖）
    for (auto it = node->props.begin(); it != node->props.end();) {
        bool present = std::any_of(found.begin(), found.end(),
                                   [&](const auto &p) { return p.first == it->first; });
        if (!present)
            it = node->props.erase(it);
        else
            ++it;
    }

    for (auto &[propName, fn] : found) {
        PropType hint = inferExprHint(view, propName);
        auto it = node->props.find(propName);
        if (it != node->props.end()) {
            if (it->second && it->second->sameFunction(fn)) {
                it->second->setTypeHint(hint);
                JS_FreeValue(ctx, fn);
                continue;
            }
            node->props.erase(it);
        }
        auto slot = std::make_unique<PropExprSlot>(view, propName, ctx, fn, hint);
        node->props.emplace(propName, std::move(slot));
        JS_FreeValue(ctx, fn);
    }

    if (node->props.empty()) view->setPropExprState(std::shared_ptr<void>{});
}
