// ============================================================================
// 模块接口: kwik.bridge.element_parser
// 用途: 将 JS 侧 makeElement() 产生的 {type, props, children} 对象树
//       转化为 C++ View 组件树，通过类型注册表按 type 分发创建对应组件
//       处于 JS 执行引擎 与 渲染线程 之间的解析转换层
// ============================================================================
module;
#include "quickjs.h"
export module kwik.bridge.element_parser;
import kwik.element.view;
import kwik.core.props;
import kwik.bridge.props_parser;
import kwik.engine.js_value;
import kwik.element.lazy_list; // LazyList + LazyListSource
import kwik.element.lazy_list_source; 
import kwik.core.data_source;    // SourceRegistry — Native Source 钩子签名

import std;
// ============================================================================
// 类型别名
// ============================================================================
/**
 * @brief 组件类型创建器签名
 *
 * 接收 JS props 对象引用，返回对应 C++ 组件实例的 unique_ptr。
 * 例如: [](const JSValueRef& pv) { return std::make_unique<View>(parseViewProps(pv)); }
 *
 * 使用 std::function 而非函数指针，以支持 lambda 捕获（后续可扩展为含状态的工厂）
 */
// export using TypeCreator = std::function<std::unique_ptr<View>(const JSValueRef &propsVal)>;
export import kwik.bridge.element_spec;    // 重导出 TypeCreator / ElementSpec / ElementRegistry

// ============================================================================
// ElementParser 类声明
// ============================================================================
/**
 * @brief JS 对象树 → C++ View 组件树 解析器
 *
 * 职责:
 *  1. 接收 QuickJS 模块执行产物 —— makeElement() 生成的 {type, props, children} 对象树
 *  2. 深度优先递归遍历，逐节点解析
 *  3. 通过类型注册表 (Registry Pattern) 按 type 分发创建 C++ 组件
 *  4. 返回完整的可渲染 View 组件树根节点
 *
 * 类型注册机制:
 *  内置组件 (View 等) 在静态初始化阶段自动注册。
 *  后续新增组件类型 (Text / Button / Image) 无需修改本模块，
 *  只需在其初始化代码中调用 registerType() 即可加入注册表。
 *
 * 调用链:
 *   QuickJSContext::evalFile("app.js")               // 1. 执行 JS 模块
 *   jsContext.getRootView()                           // 2. 获取 default 导出 (JSValue)
 *   ElementParser::parse(ctx, rootView)              // 3. 解析 → C++ View 树
 *   viewTree->layout(screenRect)                      // 4. 布局
 *   viewTree->draw(graphics)                          // 5. 绘制 → CommandBuffer
 *   RenderThread → RenderBackend                      // 6. 渲染
 */
export class ElementParser {
public:
    // ==================== 类型注册接口 ====================
    /**
     * @brief 注册组件类型创建器
     *
     * @param name    组件类型名称，对应 JS 侧 type 字段 ("View", "Text" 等)
     * @param creator 创建器函数，接收 ViewProps&&，返回组件实例的 unique_ptr
     *
     * 若同名类型已注册，新创建器将覆盖旧值。
     */
    static void registerType(const std::string &name, TypeCreator creator);

    /**
     * @brief 注册扩展元素 (插件入口)
     *
     * 内部完成两件事:
     *   1. registerType(spec.typeName, spec.creator) — 复用现有 creator 分发
     *   2. ElementRegistry::registerElement(spec)   — 全量契约供 reconcile/事件/JS 导出
     * 内置组件无需经此接口, 扩展组件 (Video 等) 在显式初始化时调用。
     */
    static void registerExtension(ElementSpec spec);

    // ==================== 调试接口 ====================
    /**
     * @brief 打印 View 组件树（递归，含所有属性）
     */
    static void printTree(const View *view, int depth = 0, const std::string &prefix = " ");

    // ==================== 解析接口 ====================
    /**
     * @brief 从 JS 值解析组件树（JSContext + JSValueConst 版本）
     *
     * @param ctx   QuickJS 上下文指针
     * @param value JS 对象值（通常为 QuickJSContext::getRootView() 的返回值）
     * @return 组件树根节点，若传入非 object / null 则返回 nullptr
     *
     * 内部会 JS_DupValue 以持有独立引用，安全包裹为 JSValueRef
     */
    static std::unique_ptr<View> parse(JSContext *ctx, JSValueConst value);
    /**
     * @brief 从 JSValueRef 解析组件树（JSValueRef 版本）
     *
     * @param jsVal 已持有合法引用计数的 JSValueRef 包装对象
     * @return 组件树根节点
     */
    static std::unique_ptr<View> parse(const JSValueRef &jsVal);

    /**
     * @brief 深度优先递归解析单个 JS 节点
     *
     * 解析步骤:
     *  1. 读取 type 字段 (组件类型名称)
     *  2. 解析 props 字段 (调用 props_parser)
     *  3. 查注册表创建 C++ 组件
     *  4. 递归解析 children 数组
     *
     * @param jsVal 当前节点的 JSValueRef 引用
     * @return 解析完成的组件节点（含所有子节点）
     */
    static std::unique_ptr<View> parseNode(const JSValueRef &jsVal);

    /// parseNode 的实现体（parseNode 在边界做异常收场后转调）
    static std::unique_ptr<View> parseNodeImpl(const JSValueRef &jsVal);

    /**
     * @brief 带旧树复用的解析（增量 reconcile）
     *
     * 在 rebuildTree 中替代 parse() 调用。传入上一帧的 C++ View 树（unique_ptr），
     * 内部按位置+id 匹配新旧节点：类型一致的原地更新 props，不一致的销毁+新建。
     * 未被匹配的旧节点自动解绑 BindingRegistry → 析构。
     *
     * @param ctx     QuickJS 上下文
     * @param value   expandRootView 输出的新 JS 元素描述符
     * @param oldRoot 上一帧的 C++ View 树根（所有权传入，匹配到的节点原地保留）
     * @return 增量更新后的 View 树根
     */
    static std::unique_ptr<View> reconcile(JSContext *ctx, JSValueConst value, std::unique_ptr<View> oldRoot);

    /** @brief 上一轮 reconcile 是否发生结构变化（新建/删除/类型切换节点）
     *
     *  P1b 精准标脏配套：rebuildTree 据此决定 renderFrame 的 structuralChange
     *  （结构变化才重置 GPU 缓存 + 全屏重绘；纯 props 更新轮次走增量伤害带）。
     *  须在 reconcile() 返回后、下一轮 reconcile() 之前读取。
     */
    static bool lastReconcileStructural();

    /**
     * @brief 挂载通知：前序遍历整树，对本轮新建节点触发 handlers.onMount
     *
     * 由 KwikRuntime 在树构建完成后调用（init/rebuildTree/HMR 三处）；
     * 复用节点 pending 标记已消费，不会重复触发。父先于子（父回调内可安全访问子树）。
     */
    static void firePendingMounts(View *root);

    /** @brief 子节点 reconcile 入口（children expr 槽位局部更新复用）
     *
     * 与 reconcileNode 同语义：类型一致复用旧 View，不一致销毁新建。
     * 供 children expr 槽位局部 reconcile 调用，不触发整树 reconcile。
     */
    static std::unique_ptr<View> reconcileChildNode(const JSValueRef &jsChild, std::unique_ptr<View> oldView);

private:
    // ==================== 内部实现 ====================
    /**
     * @brief 获取类型注册表（Meyer's Singleton）
     *
     * C++11 保证局部静态变量的初始化是线程安全的，
     * 且首次调用时构造，确保内置类型在解析前就绪
     */
    static std::unordered_map<std::string, TypeCreator> &creators();

    static std::unique_ptr<View> reconcileNode(const JSValueRef &jsVal, std::unique_ptr<View> oldView);
    static void reconcileChildren(View *parent, const JSValueRef &childrenVal,
                                  std::vector<std::unique_ptr<View>> &oldChildren);
    static void rebindHandlers(View *view, const JSValueRef &propsVal);
};

/**
 * @brief 统一绑定注入 — 公开化供扩展 creator 使用
 *
 * 遍历 propMeta 中 hasBinding=true 的属性, 建立 State<->View 双向绑定。
 * 扩展组件 (Video) 的 creator 中调用, 使其 props 支持 ref(state, key) 增量更新。
 */
export void applyBindings(View *view, const JSValueRef &pv);

// ============================================================================
// LazyList 数据源工厂钩子
// ============================================================================
// kwik.bridge.js_lazy_list_source 在静态初始化时经 registerLazyListSourceFactory
// 注册真正的创建函数；element_parser 仅声明/调用钩子，避免两个 bridge 模块
// 互相 import 成环（js_lazy_list_source 需要本模块的 parseNode）。
export using LazyListSourceFactory = std::function<std::unique_ptr<LazyListSource>(JSContext *, JSValue, JSValue)>;
/// 注册创建器（由 js_lazy_list_source 静态初始化调用）
export void registerLazyListSourceFactory(LazyListSourceFactory f);
/// 读取当前创建器（未注册时返回空 std::function）
export const LazyListSourceFactory &lazyListSourceFactory();

// Native Source → LazyList 适配器工厂（ValueSource 根数组 + itemBuilder）。
// 同样用钩子避免 element_parser ↔ host_lazy_list_source 成环。
export using ValueLazyListSourceFactory = std::function<std::shared_ptr<LazyListSource>(
    SourceRegistry *, const std::string &, JSContext *, JSValue, LazyList *)>;
export void registerValueLazyListSourceFactory(ValueLazyListSourceFactory f);
export const ValueLazyListSourceFactory &valueLazyListSourceFactory();

// 自定义 LazyListSource 的命名包装工厂（attach 失效 → refreshItems）。
export using NamedLazyListSourceFactory = std::function<std::shared_ptr<LazyListSource>(
    SourceRegistry *, const std::string &, LazyList *)>;
export void registerNamedLazyListSourceFactory(NamedLazyListSourceFactory f);
export const NamedLazyListSourceFactory &namedLazyListSourceFactory();