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
//
// 多运行时隔离：上述状态按当前 RuntimeScope 的 BindingRegistry 分桶
// （无作用域/无注册表时退回进程默认桶，兼容 headless 单测）。每个槽位在
// 构造时绑定所属桶（shared_ptr 保活），队列/根读记录/版本表互不串扰。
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

struct CaptureState {
    ReactiveSlot *slot = nullptr;
    std::vector<ExprDep> deps;
    std::vector<std::uint64_t> versions;
    CaptureState *prev = nullptr;
};

// 单个运行时的反应层状态（队列/依赖索引/版本/根渲染读取记录）
struct ExprRuntimeState {
    // (statePtr,key) → 订阅槽位
    std::unordered_map<ExprDep, std::vector<ReactiveSlot *>, DepHash, DepEq> depIndex;
    // (statePtr,key) → 写入版本（求值期间写入检测，防丢失更新）
    std::unordered_map<ExprDep, std::uint64_t, DepHash, DepEq> versions;
    std::uint64_t versionCounter = 0;
    // 最近一次根渲染读取的 State key（未被 expr/ref 抑制）
    std::unordered_set<ExprDep, DepHash, DepEq> rootReads;
    // 已告警的根读 key（每 key 只提示一次，防刷屏）
    std::unordered_set<ExprDep, DepHash, DepEq> warnedRootReads;
    int rootTrackingDepth = 0;
    int suppressDepth = 0;
    CaptureState *capture = nullptr;
    std::deque<ReactiveSlot *> queue;
    bool structuralChanged = false;
};

std::shared_ptr<ExprRuntimeState> g_defaultState = std::make_shared<ExprRuntimeState>();
std::unordered_map<BindingRegistry *, std::shared_ptr<ExprRuntimeState>> g_statesByRegistry;

std::shared_ptr<ExprRuntimeState> currentStatePtr() {
    BindingRegistry *reg = getRegisteredRegistry();
    if (!reg) return g_defaultState;
    auto &slot = g_statesByRegistry[reg];
    if (!slot) slot = std::make_shared<ExprRuntimeState>();
    return slot;
}

ExprRuntimeState &currentState() { return *currentStatePtr(); }

std::uint64_t currentVersion(const ExprRuntimeState &st, const ExprDep &dep) {
    auto it = st.versions.find(dep);
    return it == st.versions.end() ? 0 : it->second;
}

void unindexSlotDeps(ExprRuntimeState &st, ReactiveSlot *slot, const std::vector<ExprDep> &deps) {
    for (const auto &dep : deps) {
        auto it = st.depIndex.find(dep);
        if (it == st.depIndex.end()) continue;
        auto &list = it->second;
        list.erase(std::remove(list.begin(), list.end(), slot), list.end());
        if (list.empty()) st.depIndex.erase(it);
    }
}

void indexSlotDeps(ExprRuntimeState &st, ReactiveSlot *slot, const std::vector<ExprDep> &deps) {
    for (const auto &dep : deps) {
        auto &list = st.depIndex[dep];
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

}    // namespace

BindingRegistry::~BindingRegistry() {
    // 槽位持 shared_ptr 自保活；桶只负责后续新建槽位复用，销毁时释放映射
    g_statesByRegistry.erase(this);
}

// ═══════════════════════════════════════════════════════════════════════════
// ReactiveSlot
// ═══════════════════════════════════════════════════════════════════════════

ReactiveSlot::ReactiveSlot(JSContext *ctx, JSValueConst fn) : ctx_(ctx), fn_(JS_DupValue(ctx, fn)) {
    exprState_ = std::static_pointer_cast<void>(currentStatePtr());
}

ReactiveSlot::~ReactiveSlot() {
    auto *st = static_cast<ExprRuntimeState *>(exprState_.get());
    if (st) {
        unindexSlotDeps(*st, this, deps_);
        if (queued_) {
            auto it = std::find(st->queue.begin(), st->queue.end(), this);
            if (it != st->queue.end()) st->queue.erase(it);
        }
        if (st->capture && st->capture->slot == this) st->capture = st->capture->prev;
    }
    deps_.clear();
    if (ctx_ && !JS_IsUndefined(fn_) && !JS_IsException(fn_)) JS_FreeValue(ctx_, fn_);
    fn_ = JS_UNDEFINED;
    exprState_.reset();
}

void ReactiveSlot::markDirty() {
    dirty_ = true;
    if (queued_) return;
    queued_ = true;
    if (auto *st = static_cast<ExprRuntimeState *>(exprState_.get())) st->queue.push_back(this);
}

JSValue ReactiveSlot::evalTracked(bool &ok) {
    ok = false;
    if (!ctx_ || !JS_IsFunction(ctx_, fn_)) return JS_UNDEFINED;

    auto *st = static_cast<ExprRuntimeState *>(exprState_.get());
    if (!st) return JS_UNDEFINED;

    // 求值前移除旧依赖（成功后换新、异常则原样恢复）
    std::vector<ExprDep> oldDeps = deps_;
    unindexSlotDeps(*st, this, oldDeps);

    CaptureState cap;
    cap.slot = this;
    cap.prev = st->capture;
    st->capture = &cap;
    JSValue result = JS_Call(ctx_, fn_, JS_UNDEFINED, 0, nullptr);
    st->capture = cap.prev;

    if (JS_IsException(result)) {
        deps_ = std::move(oldDeps);
        indexSlotDeps(*st, this, deps_);
        ok = false;
        return result;
    }

    deps_ = std::move(cap.deps);
    indexSlotDeps(*st, this, deps_);

    // 版本守卫：求值期间读过的 key 若又被写入 → 重新标脏（同帧再求值）
    bool stale = false;
    for (std::size_t i = 0; i < deps_.size() && i < cap.versions.size(); ++i) {
        if (currentVersion(*st, deps_[i]) != cap.versions[i]) {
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

void exprBeginRootRenderTracking() {
    auto &st = currentState();
    if (st.rootTrackingDepth++ == 0) st.rootReads.clear();
}

void exprEndRootRenderTracking() {
    auto &st = currentState();
    if (st.rootTrackingDepth > 0) --st.rootTrackingDepth;
}

bool exprIsTrackingActive() {
    auto &st = currentState();
    return st.suppressDepth == 0 && (st.capture != nullptr || st.rootTrackingDepth > 0);
}

void exprPushSuppressTracking() { ++currentState().suppressDepth; }

void exprPopSuppressTracking() {
    auto &st = currentState();
    if (st.suppressDepth > 0) --st.suppressDepth;
}

void exprTrackStateRead(void *statePtr, const char *key) {
    auto &st = currentState();
    if (st.suppressDepth > 0 || !key) return;
    ExprDep dep{statePtr, key};
    if (st.capture) {
        if (std::find(st.capture->deps.begin(), st.capture->deps.end(), dep) == st.capture->deps.end()) {
            st.capture->deps.push_back(dep);
            st.capture->versions.push_back(currentVersion(st, dep));
        }
        return;
    }
    if (st.rootTrackingDepth > 0) st.rootReads.insert(std::move(dep));
}

void exprNotifyStateWrite(void *statePtr, const char *key) {
    if (!key) return;
    auto &st = currentState();
    ExprDep dep{statePtr, key};
    st.versions[dep] = ++st.versionCounter;
    auto it = st.depIndex.find(dep);
    bool hasExprSlot = it != st.depIndex.end() && !it->second.empty();
    if (hasExprSlot) {
        // 拷贝订阅列表再标脏：markDirty 只入队不改依赖表，但防御求值/注销重入
        std::vector<ReactiveSlot *> slots = it->second;
        for (ReactiveSlot *slot : slots) {
            if (slot) slot->markDirty();
        }
    }

    // 根渲染直接读过该 key（未包 expr/ref）→ 写入会兼容整树重建；
    // 若没有任何 ref/expr 订阅，提示改成节点级绑定或显式 invalidateTree()。
    if (!hasExprSlot && st.rootReads.find(dep) != st.rootReads.end()) {
        bool hasRef = false;
        if (BindingRegistry *reg = getRegisteredRegistry()) hasRef = reg->hasKeyBinding(statePtr, key);
        if (!hasRef && st.warnedRootReads.insert(dep).second) {
            Log::warn("State key '{}' was read by root render but has no ref/expr subscription; "
                      "writing it falls back to full-tree rebuild. Wrap it in expr/ref or call "
                      "invalidateTree() explicitly.",
                      key);
        }
    }
}

bool exprStateKeyReadByRootRender(void *statePtr, const char *key) {
    if (!key) return false;
    auto &st = currentState();
    return st.rootReads.find(ExprDep{statePtr, key}) != st.rootReads.end();
}

bool exprHasPendingUpdates() { return !currentState().queue.empty(); }

void exprMarkStructuralChange() { currentState().structuralChanged = true; }

void exprForgetState(void *statePtr) {
    auto clean = [statePtr](ExprRuntimeState &st) {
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
        eraseMap(st.depIndex);
        eraseMap(st.versions);
        eraseSet(st.rootReads);
        eraseSet(st.warnedRootReads);
    };
    clean(*g_defaultState);
    for (auto &entry : g_statesByRegistry) {
        if (entry.second) clean(*entry.second);
    }
}

bool exprFlushPending(JSContext *ctx) {
    (void)ctx;
    auto &st = currentState();
    st.structuralChanged = false;
    std::size_t guard = 0;
    while (!st.queue.empty()) {
        ReactiveSlot *slot = st.queue.front();
        st.queue.pop_front();
        if (!slot) continue;
        slot->onDequeued();
        slot->evaluateSlot();
        if (++guard > 10000) {
            Log::error("exprFlushPending: 单帧求值超过 10000 次，终止本轮刷新（可能存在表达式自写循环）");
            break;
        }
    }
    bool structural = st.structuralChanged;
    st.structuralChanged = false;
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
