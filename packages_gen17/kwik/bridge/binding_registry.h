#ifndef KWIK_BRIDGE_BINDING_REGISTRY_H
#define KWIK_BRIDGE_BINDING_REGISTRY_H

#include "quickjs.h"


#include "kwik/element/view.h"
#include "kwik/element/typed_prop.h"
#include "kwik/core/types.h"
#include "kwik/core/data_source.h"
#include "kwik/std_umbrella.h"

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
class BindingRegistry {
public:
    /**
     * @brief 注册一个绑定关系
     * @param statePtr StateData* 指针（JS_VALUE_GET_PTR，QuickJS 不 compact GC）
     * @param key      State 上的属性名
     * @param view     绑定的目标 View 实例
     * @param propName View 上对应的属性名
     * @param dataOnly true=纯数据绑定（State 变更只直写 View，不触发根 render）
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

    /**
     * @brief 最近一次 notify 是否全部命中了 dataOnly 绑定
     *
     * state_set_property / state.update 据此决定是否跳过根 render：
     * true = 所有实际写入的绑定都声明了 dataOnly，派生 UI 未参与，
     * 调用方可以只保留脏区重绘。
     */
    bool lastNotifyDataOnly() const { return lastNotifyDataOnly_; }

    /** @brief 指定 (View, prop) 是否已有 State 绑定（setProp 冲突检查用） */
    bool hasBinding(View *view, std::string_view propName) const;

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

    std::unordered_multimap<BindingKey, Entry, BindingKeyHash> bindings_;
    bool lastNotifyDataOnly_ = false;
};

/**
 * @brief 查询最近一次 State 增量通知是否全部为 dataOnly 绑定
 *
 * 由 state_set_property / state.update 在 incCb 返回 true 后调用：
 * true 表示绑定视图已直写且无需根 render；false（含无 registry）走原路径。
 */
bool lastBindingNotifyDataOnly();

/**
 * @brief 运行期窗口钩 — JS 查询面（getWindowSize/getViewport）与
 *        视口尺寸查询的唯一来源
 *
 * KwikRuntime::init 时挂本树窗口，teardown 时清。多窗口 last-wins
 * （Channel 全局单例同款已知限制，运行时文件头有注记）。
 * 指针以 void* 传递（避免桥面模块依赖平台层：查询方自行转型解引用）
 */
void setRegisteredWindow(void *window);
void *getRegisteredWindow();

/**
 * @brief 运行期帧统计源钩 — JS 帧统计出口（frameStats）的 C++ 侧来源
 *
 * KwikRuntime::init 时挂本运行时的渲染线程，teardown 时清。指针以
 * void* 传递（避免桥面模块依赖渲染层：查询方自行转型解引用）。
 */
void setRegisteredFrameStats(void *source);
void *getRegisteredFrameStats();

/**
 * @brief 运行期剪贴板服务钩 — JS 剪贴板出口（setClipboardText）的 C++ 侧来源
 *
 * KwikRuntime::init 时挂本树的 ClipboardService（RuntimeClipboardService
 * 适配窗钩），teardown 时清、重根幂等重挂。指针以 void* 传递（避免桥面
 * 模块依赖元素层：查询方自行转型解引用）。
 */
void setRegisteredClipboard(void *svc);
void *getRegisteredClipboard();

/**
 * @brief 运行期数据源注册表钩 — Table/LazyList/Chart/JS 快照的 Native Source 来源
 *
 * KwikRuntime::init 时挂本运行时的 SourceRegistry，teardown/HMR 时摘除
 * （树重建后重新挂同一实例，数据源跨 HMR 保留）。桥面不持有所有权。
 */
void setRegisteredSourceRegistry(SourceRegistry *registry);
SourceRegistry *getRegisteredSourceRegistry();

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
TypedProp jsValueToTypedProp(JSContext* ctx, JSValueConst value, PropType type);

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
void setRegisteredRegistry(BindingRegistry* reg);

/**
 * @brief 获取当前活动的 BindingRegistry 指针
 * @return 由 setRegisteredRegistry 注册的指针，未设置时返回 nullptr
 */
BindingRegistry* getRegisteredRegistry();
#endif // KWIK_BRIDGE_BINDING_REGISTRY_H
