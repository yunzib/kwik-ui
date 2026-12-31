module;

#include "quickjs.h"

export module kwik.bridge.binding_registry;

import kwik.element.view;
import kwik.element.typed_prop;
import kwik.core.types;
import kwik.core.data_source;
import std;

/**
 * @brief 绑定注册表 — (state, key) → [(View, propName)] 映射
 *
 * parse 阶段由 element_parser::applyBindings 将每个 [state, key]
 * 绑定注册到此表。state_set_property 触发时，IncrementalCallback
 * 通过此表查询受影响的 View，执行类型安全增量更新。
 *
 * 生命周期：
 *   bind()   — applyBindings 中调用，每次 rebuildTree 后重新注册
 *   notify() — IncrementalCallback 中调用，查询并执行 setPropertyTyped
 *   clear()  — rebuildTree 开头调用，清除旧 View 树对应的悬空指针
 */
export enum class NativeNotifyResult { None, Handled, Fallback };

export class BindingRegistry {
public:
    BindingRegistry() = default;
    ~BindingRegistry();
    BindingRegistry(const BindingRegistry&) = delete;
    BindingRegistry& operator=(const BindingRegistry&) = delete;

    /**
     * @brief 注册一个绑定关系
     * @param statePtr StateData* 指针（JS_VALUE_GET_PTR，QuickJS 不 compact GC）
     * @param key      State 上的属性名
     * @param view     绑定的目标 View 实例
     * @param propName View 上对应的属性名
     * @param dataOnly 旧代码兼容标记（当前渲染决策不再依赖该位）
     *
     * state.key 变更时，notify 通过 (statePtr, key) 查到 view，
     * 调用 view->setPropertyTyped(propName, typedValue)。
     */
    void bind(void* statePtr, const std::string& key, View* view, const std::string& propName,
              bool dataOnly = false);

    /**
     * @brief 通知 State 属性已变更
     * @param statePtr StateData* 的 void* 指针
     * @param key      变更的属性名
     * @param ctx      QuickJS 上下文
     * @param newValue 新的 JS 值
     * @return true  已执行增量更新（setPropertyTyped + markDirty）
     * @return false 无注册绑定，调用方应触发全量重建
     *
     * 内部流程：
     *   1. 以 (statePtr, key) 查 bindings_ 表，获得 [(View*, propName)] 列表
     *   2. 对每个匹配项，查 View::propMeta.find(propName) 得 typeHint
     *   3. 调用 jsValueToTypedProp() 将 JSValue 转为 C++ TypedProp
     *   4. 调用 view->setPropertyTyped(propName, typed)
     *   5. 调用 view->markDirty()
     */
    bool notify(void* statePtr, const std::string& key, JSContext* ctx, JSValueConst newValue);

    /** @brief 最近一次 notify 是否全部命中带 dataOnly 标记的绑定（兼容查询） */
    bool lastNotifyDataOnly() const { return lastNotifyDataOnly_; }

    /** @brief 当前绑定条目数（gcStats 树适配观测面 / 泄漏回归用） */
    std::size_t size() const { return bindings_.size(); }

    /** @brief 指定 (View, prop) 是否已有 State 绑定（setProp 冲突检查用） */
    bool hasBinding(View *view, std::string_view propName) const;

    /** @brief 指定 (state, key) 是否仍有有效 ref 绑定（根读告警判据） */
    bool hasKeyBinding(void *statePtr, const std::string &key) const;

    /**
     * @brief HostState 原生标量直写（跳过 JSValue 转换）
     * @return None=该 key 无 ref 绑定；Handled=全部绑定已直写；
     *         Fallback=存在需要 JS 语义转换的 prop，调用方回退通用 notify
     */
    NativeNotifyResult notifyNativeNumber(void *statePtr, const char *key, double value);
    NativeNotifyResult notifyNativeBool(void *statePtr, const char *key, bool value);
    NativeNotifyResult notifyNativeString(void *statePtr, const char *key, const std::string &value);

    /**
     * @brief 清空所有注册（rebuildTree 开头调用）
     *
     * 旧 View 树即将销毁，进入此对象的所有 View* 即将悬空。
     * 新 View 树 parse 完成后会重新 bind()。
     */
    void clear();

    /**
     * @brief 移除指定 View 的所有绑定（View 销毁前调用）
     *
     * 替代全局 clear()：reconcile 时只解绑被销毁的 View，
     * 被复用的 View 的绑定保持不变。
     */
    void unbind(View *view);

    /**
     * @brief 整子树解绑（稳N1：销毁子树前调用）
     *
     * 递归遍历 root 及全部后代，逐个 unbind 增量条目并 clearBinding
     * 清反向 State 绑定。单节点 unbind 只清根，后代条目残留 →
     * State 变更 notify 直写已释放内存（UAF）。
     */
    void unbindSubtree(View* root);

private:
    struct Entry {
        View* view;
        std::string propName;
        bool dataOnly = false;
    };

    struct BindingKey {
        void* statePtr;
        std::string key;

        bool operator==(const BindingKey& o) const {
            return statePtr == o.statePtr && key == o.key;
        }
    };

    struct BindingKeyHash {
        std::size_t operator()(const BindingKey& k) const {
            return std::hash<void*>{}(k.statePtr) ^
                   (std::hash<std::string>{}(k.key) << 1);
        }
    };

    NativeNotifyResult notifyNativeScalar(void *statePtr, const char *key, int kind, double number,
                                          bool boolean, const std::string &text);

    std::unordered_multimap<BindingKey, Entry, BindingKeyHash> bindings_;
    bool lastNotifyDataOnly_ = false;
};

/** @brief HostState 原生标量直写入口（无活动 registry 时返回 None） */
export NativeNotifyResult notifyNativeStateNumber(void *statePtr, const char *key, double value);
export NativeNotifyResult notifyNativeStateBool(void *statePtr, const char *key, bool value);
export NativeNotifyResult notifyNativeStateString(void *statePtr, const char *key, const std::string &value);

/** @brief 查询最近一次 State 增量通知是否全部为带 dataOnly 标记的绑定（兼容查询） */
export bool lastBindingNotifyDataOnly();

/**
 * @brief 运行期服务集合 — 每个 KwikRuntime 一份（多窗口/多树按作用域路由）
 *
 * RuntimeScope 在栈上安装本集合；作用域内所有桥面取用（JS 查询、绑定、
 * 数据源、剪贴板、帧统计）都解析到当前运行时，不写进程全局单槽。
 */
export struct RuntimeServices {
    BindingRegistry *registry = nullptr;
    void *window = nullptr;
    void *frameStats = nullptr;
    void *clipboard = nullptr;
    SourceRegistry *sourceRegistry = nullptr;
};

/**
 * @brief 运行时服务作用域 — 线程本地安装 RuntimeServices + CoreTimer 归属
 *
 * 构造函数保存当前值并压入新值，析构恢复（支持嵌套：事件/任务/嵌套调用
 * 各自带本运行时作用域）。timerOwner 同步写入 CoreTimer 当前归属，使组件
 * 在该作用域内创建的定时器随运行时 teardown 清理、按运行时 tick。
 */
export class RuntimeScope {
public:
    explicit RuntimeScope(const RuntimeServices &services, const void *timerOwner = nullptr);
    ~RuntimeScope();
    RuntimeScope(const RuntimeScope &) = delete;
    RuntimeScope &operator=(const RuntimeScope &) = delete;

private:
    RuntimeServices prevServices_{};
    bool hadPrev_ = false;
    const void *prevTimerOwner_ = nullptr;
};

/**
 * @brief 运行期窗口钩 — JS 查询面（getWindowSize/getViewport）与
 *        视口尺寸查询的来源
 *
 * 运行时经 RuntimeScope 提供本树窗口（多窗口按作用域隔离）；旧 setter
 * 仅供无 RuntimeScope 的 headless/测试单槽兼容。指针以 void* 传递
 * （避免桥面模块依赖平台层：查询方自行转型解引用）。
 */
export void setRegisteredWindow(void *window);
export void *getRegisteredWindow();

/**
 * @brief 运行期帧统计源钩 — JS 帧统计出口（frameStats）的 C++ 侧来源
 *
 * 运行时经 RuntimeScope 提供本树渲染线程；旧 setter 仅供 headless 兼容。
 */
export void setRegisteredFrameStats(void *source);
export void *getRegisteredFrameStats();

/**
 * @brief 运行期剪贴板服务钩 — JS 剪贴板出口（setClipboardText）的 C++ 侧来源
 *
 * 运行时经 RuntimeScope 提供本树 ClipboardService；旧 setter 仅供 headless 兼容。
 */
export void setRegisteredClipboard(void *svc);
export void *getRegisteredClipboard();

/**
 * @brief 运行期数据源注册表钩 — Table/LazyList/Chart/JS 快照的 Native Source 来源
 *
 * 运行时经 RuntimeScope 提供本树 SourceRegistry；旧 setter 仅供 headless 兼容。
 */
export void setRegisteredSourceRegistry(SourceRegistry *registry);
export SourceRegistry *getRegisteredSourceRegistry();

// ============================================================================
// 工具函数 — JSValue → TypedProp 按类型转换
// ============================================================================

/**
 * @brief 将 JSValue 按类型提示转为 TypedProp
 * @param ctx   QuickJS 上下文
 * @param value JS 值（只读借用引用，内部不释放）
 * @param type  PropsExtractor 在 parse 阶段记录的 PropType 枚举
 * @return TypedProp 变体，Unknown 类型返回 monostate
 *
 * Color 类型：期望 JS 值为 "#RRGGBB" 或 "#RRGGBBAA" 字符串，
 * 通过 kwik.bridge.color_parser::parseColor() 转为 Color 结构体。
 */
export TypedProp jsValueToTypedProp(JSContext* ctx, JSValueConst value, PropType type);

// ============================================================================
// 全局 registry 访问接口 — 配合 C 函数指针 IncrementalCallback
// ============================================================================

/**
 * @brief 设置当前活动的 BindingRegistry 指针
 * @param reg 由 Application 持有的 &bindingRegistry_
 *
 * IncrementalCallback 为 C 函数指针（无捕获），
 * element_parser::applyBindings 也需读取当前 registry，
 * 因此通过此全局桥接器共享指针。
 * Application::init() 在 parse 前调用此函数注册。
 */
export void setRegisteredRegistry(BindingRegistry* reg);

/**
 * @brief 获取当前活动的 BindingRegistry 指针
 * @return 由 setRegisteredRegistry 注册的指针，未设置时返回 nullptr
 */
export BindingRegistry* getRegisteredRegistry();

// ============================================================================
// 节点级动态表达式（expr）反应层
//
// State 写入不再默认触发根 render：属性/children 槽位的 expr(fn) 经
// ReactiveSlot 订阅 State key；写入时按 (statePtr,key) 依赖索引标脏，
// 运行时每帧调用 exprFlushPending 合并求值、直写 View 属性。
// 旧根渲染读取（未包 expr 的派生 UI）按 key 记录并由 State 写入决定是否
// 走兼容自动重建（rootRenderRead）；显式整树失效走 invalidateTree()。
// ============================================================================

/** @brief 一条 State 依赖：State 对象指针 + 属性名 */
export struct ExprDep {
    void *statePtr = nullptr;
    std::string key;
    bool operator==(const ExprDep &o) const { return statePtr == o.statePtr && key == o.key; }
};

/**
 * @brief 反应式表达式槽位基类
 *
 * 生命周期由挂载它的 View 状态对象持有；析构自动注销依赖与脏队列。
 * 子类在 evaluateSlot() 中调用 evalTracked() 执行 JS 表达式并应用结果。
 */
export class ReactiveSlot {
public:
    ReactiveSlot(JSContext *ctx, JSValueConst fn);
    virtual ~ReactiveSlot();
    ReactiveSlot(const ReactiveSlot &) = delete;
    ReactiveSlot &operator=(const ReactiveSlot &) = delete;

    /** @brief 标记槽位脏并按帧合并入队（同帧多次写入只求值一次） */
    void markDirty();
    bool isQueued() const { return queued_; }
    bool isDirty() const { return dirty_; }
    /** @brief flush 出队时清脏标记（求值期间再次标脏会重新入队） */
    void onDequeued() {
        queued_ = false;
        dirty_ = false;
    }
    JSContext *context() const { return ctx_; }
    JSValueConst functionValue() const { return fn_; }
    bool sameFunction(JSValueConst fn) const { return JS_VALUE_GET_PTR(fn_) == JS_VALUE_GET_PTR(fn); }

    /** @brief 执行一次表达式求值并应用结果（由 exprFlushPending 调用） */
    virtual void evaluateSlot() = 0;

protected:
    /**
     * @brief 在依赖追踪下调用 fn_
     *
     * 求值前移除旧依赖，成功后注册新依赖并做版本守卫（求值期间同 key
     * 再写入 → 重新标脏）；异常时恢复旧依赖并返回 ok=false，旧值保留。
     * 返回 JSValue 所有权归调用方（含异常值，须记录后释放）。
     */
    JSValue evalTracked(bool &ok);

    JSContext *ctx_ = nullptr;
    // JS_UNDEFINED 宏展开为 TU-local JS_MKVAL，放导出类成员默认初始化器会触发
    // 模块 TU-local 警告；fn_ 由 ReactiveSlot 构造函数赋值。
    JSValue fn_;
    std::vector<ExprDep> deps_;

private:
    bool dirty_ = false;
    bool queued_ = false;
    // 槽位所属表达式的运行时状态（按运行时隔离，构造时绑定；shared_ptr 保活）
    std::shared_ptr<void> exprState_;
};

/** @brief 安装根渲染作用域与增量回调（register_kwikui_module 按 context 调用，幂等） */
export void exprInstallHooks(JSContext *ctx = nullptr);
/** @brief 根渲染作用域开关（由 QuickJSContext 经 vm_callbacks 触发） */
export void exprBeginRootRenderTracking();
export void exprEndRootRenderTracking();
export bool exprIsTrackingActive();
/** @brief 内部读取（ref 解析等）临时关闭追踪的嵌套计数 */
export void exprPushSuppressTracking();
export void exprPopSuppressTracking();
/** @brief State 属性读取打点（state_get_property / 嵌套 Proxy get 调用） */
export void exprTrackStateRead(void *statePtr, const char *key);
/** @brief State 属性写入通知：递增版本并标脏命中的 expr 槽位 */
export void exprNotifyStateWrite(void *statePtr, const char *key);
/** @brief 该 key 是否被最近一次根渲染函数读取（旧派生 UI 兼容判据） */
export bool exprStateKeyReadByRootRender(void *statePtr, const char *key);
/** @brief 是否有待求值的 expr 槽位（运行时帧门/唤醒判定用） */
export bool exprHasPendingUpdates();
/** @brief 按帧求值全部脏槽位；返回是否发生结构变化（供运行时标记结构重绘） */
export bool exprFlushPending(JSContext *ctx);
/** @brief children 槽位局部 reconcile 发生结构增删时通报 */
export void exprMarkStructuralChange();
/** @brief State 回收时清理该 statePtr 的依赖/版本/根读取记录 */
export void exprForgetState(void *statePtr);
/** @brief 解析/同步 View 的 props 中 __expr_*Fn 隐藏属性并注册属性槽位 */
export void exprReconcilePropBindings(View *view, JSContext *ctx, JSValueConst props);
/** @brief 将类型化属性写入 View（含隐式 transition 路径；供属性 expr 槽复用） */
export bool applyViewPropUpdate(View *view, const std::string &propName, const TypedProp &value);