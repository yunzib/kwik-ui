#ifndef KWIK_ENGINE_QUICKJS_CONTEXT_H
#define KWIK_ENGINE_QUICKJS_CONTEXT_H
// ============================================================================
// 模块: kwik.engine.context
// 用途: QuickJS 执行上下文封装，管理 JS 引擎生命周期、UI 组件树、State/Channel
// ============================================================================

#include "quickjs.h"
#include "kwik/bytecode_module.h"         // 使用公共类型替代私有定义

#include "kwik/engine/quickjs_runtime.h"
#include "kwik/engine/js_value.h"
#include "kwik/core/log.h"

#include "kwik/std_umbrella.h"

// 微任务单次消费预算（条数/墙钟）——防自 requeue Promise 链无限循环
constexpr int kMaxMicrotaskJobs = 100000;
constexpr int kMicrotaskBudgetMs = 500;

/**
 * @brief QuickJS 执行上下文
 *
 * 封装 JSRuntime 实例，管理 JSContext 生命周期，
 * 提供 UI 组件树（rootView）、脏标记（needRender）等渲染基础设施，
 * 以及 State/Channel 响应式原生的 JS 绑定。
 */
class QuickJSContext {
public:
    // ── 构造 / 析构 ──────────────────────────────────────────────
    QuickJSContext();
    ~QuickJSContext();
    // ── 拷贝 / 移动语义 ───────────────────────────────────────────
    QuickJSContext(const QuickJSContext &) = delete;
    QuickJSContext &operator=(const QuickJSContext &) = delete;
    QuickJSContext(QuickJSContext &&other) noexcept;
    QuickJSContext &operator=(QuickJSContext &&other) noexcept;
    // ── JS 执行接口 ──────────────────────────────────────────────
    /**
     * @brief 加载并执行 JS 入口文件 (模块方式)
     *        支持 import/export 语法，import 'kwikui' 自动解析
     */
    bool evalFile(const std::string &filename);
    /**
     * @brief 以模块方式执行 JS 代码字符串
     * @param code   JS 模块源码
     * @param name   模块名 (用于错误提示和 import 路径解析基准)
     */
    bool evalModule(const std::string &code, const std::string &name);

    /**
     * @brief 以脚本方式执行 JS 代码 (不支持 import/export)
     *        仅用于配置脚本或工具函数
     */
    bool evalScript(const std::string &code);

    // ── 暴露 JS 上下文和根组件树 ─────────────────────────────────────
    /**
     * @brief 获取原始 QuickJS 上下文指针
     *        供 ElementFactory 等外部模块使用
     */
    JSContext *getPtr() const { return context; }
    /**
     * @brief 存储用户指针 (Application 注入 View 树根)
     * @param ptr 任意不透明指针
     */
    void setUserPointer(void *ptr) { userPtr_ = ptr; }
    /**
     * @brief 取回用户指针
     */
    void *getUserPointer() const { return userPtr_; }
    /**
     * @brief 获取 JS 执行结果（根组件树 JS 对象）
     *        供 ElementFactory::parse() 消费
     */
    JSValue getRootView() const { return expandedRoot; }

    /**
     * @brief 展开根视图 — 若导出为函数则调用获取最新树
     *
     * 无参数调用, 无 QuickJS 依赖泄漏。
     * 静态导出 (export default View({...})) 时此方法为空操作。
     * 函数式导出 (export default () => View({...})) 时重新求值。
     */
    void expandRootView();

    /**
     * @brief 解析完成后释放函数式根视图的展开描述符
     *
     * 函数式导出再次 expandRootView 会重新调用根函数；解析后保留整棵
     * 静态描述符对象树只会增加 QuickJS 堆占用。静态对象导出与
     * rootView 同引用，不在此释放。
     */
    void releaseExpandedRoot();

    void setKwikuiModule(JSModuleDef *m) { kwikuiModule_ = m; }
    JSModuleDef *getKwikuiModule() const { return kwikuiModule_; }

    // ── 渲染控制 ──────────────────────────────────────────────────
    /**
     * @brief 手动触发 UI 重绘（由 C++ 渲染器调用）
     */
    void requestRender();

    bool isRenderNeeded() const { return needRender; }
    void clearRenderFlag() { needRender = false; }

    // ── requestAnimationFrame ─────────────────────────────────────
    /**
     * @brief 注册下一帧回调（返回取消用 id）
     *
     * 回调由 KwikRuntime::tick 每帧驱动（flush 后、微任务前），
     * 回调内改 State 经 isRenderNeeded 当帧消费。
     */
    std::uint64_t scheduleAnimationFrame(std::shared_ptr<JSValueRef> cb);
    /** @brief 取消尚未触发的 rAF 回调 */
    void cancelAnimationFrame(std::uint64_t id);
    /** @brief 触发本帧全部 rAF 回调（参数为毫秒时间戳）；返回是否执行了回调 */
    bool runAnimationFrameCallbacks();
    /** @brief 是否有待触发的 rAF 回调（主循环防休眠判定用） */
    bool hasPendingAnimationFrame() const { return !rafQueue_.empty(); }

    /**
     * @brief 判断 JS 值是否可调用 (函数)
     */
    bool isFunction(JSValue v) const { return JS_IsFunction(context, v); }
    /**
     * @brief 以 undefined 为 this 调用 JS 函数
     * @param func 函数值
     * @return 调用结果 JS 值, 调用方负责释放
     *
     * 定义在实现单元：JS_UNDEFINED 展开为 TU-local 的 JS_MKVAL，不能出现在
     * 导出模块接口的内联函数体（否则触发 -Wexpose-global-module-tu-local）。
     */
    JSValue callFunction(JSValue func) const;

    /**
     * @brief 处理 JS 微任务队列（Promise.then / async 函数恢复）
     *
     * QuickJS 的 Promise resolve 不会自动消费微任务队列。
     * 调用 channel.call() 等异步操作后，必须在触发渲染前
     * 执行此方法，否则 async 函数的 await 续体永远不会执行。
     */
    void processMicrotasks() {
        JSRuntime *rt = JS_GetRuntime(context);
        JSContext *pctx;
        // 微任务预算：自 requeue 的 Promise 链（then 回调里再 then）会让
        // pending job 永不枯竭，本循环自身无界——看门狗只覆盖单个 job 的
        // 执行时长，盖不住无限多的 job。条数 + 墙钟双上限，超出记错误
        // 退出，剩余 job 由宿主下一帧继续消费
        int jobs = 0;
        auto start = std::chrono::steady_clock::now();
        while (JS_ExecutePendingJob(rt, &pctx) > 0) {
            ++jobs;
            if (jobs % 256 == 0 &&
                (jobs > kMaxMicrotaskJobs ||
                 std::chrono::steady_clock::now() - start > std::chrono::milliseconds(kMicrotaskBudgetMs))) {
                Log::error("微任务预算超限（{} jobs）——疑似自 requeue 链，剩余延后消费", jobs);
                break;
            }
        }
    }

    /// 注册嵌入式 bytecode 模块表
    void registerBytecodeModules(const BytecodeModule *modules, int count);

    /// 从 bytecode 加载并执行入口模块，成功返回 true
    bool evalBytecodeModule(const char *module_name);

    /** @brief 重置 JS 执行看门狗预算（宿主入口调用，见 QuickJSRuntime::resetWatchdog） */
    void resetExecWatchdog(std::uint32_t budgetMs = 1000) { runtime->resetWatchdog(budgetMs); }

    const std::vector<std::string> &loadedModuleFiles() const { return loadedModuleFiles_; }

    /// 销毁并重建 JS 引擎（绕过 QuickJS 模块缓存，用于 Debug 热重载）
    void reload();

    /// 调试：检查根视图状态的诊断信息
    void dumpRootState();

    /** @brief QuickJS 堆/对象统计快照（frameStats / gcStats 的 GC 观测面） */
    struct MemoryStats {
        std::int64_t heapBytes = 0;        // malloc_size：QuickJS 总分配字节
        std::int64_t heapLimit = 0;        // malloc_limit：堆上限（0 = 无限制）
        std::int64_t memoryUsedBytes = 0;  // memory_used_size：活跃对象占用字节
        std::int64_t mallocCount = 0;      // malloc_count：分配块数
        std::int64_t objectCount = 0;      // obj_count：JS 对象数
        std::int64_t propCount = 0;        // prop_count：JS 属性数
        std::int64_t shapeCount = 0;       // shape_count：JS shape 数
    };
    MemoryStats memoryStats() const;

    /** @brief 立即执行一次 QuickJS GC（gcStats(true) 观测/测试强制回收用） */
    void runGC();

private:
    // ── 运行时 & 上下文 ──────────────────────────────────────────
    std::shared_ptr<QuickJSRuntime> runtime;    ///< 本上下文独占的 JSRuntime（内存上限/看门狗/模块加载器隔离）
    JSContext *context;                         ///< QuickJS 执行上下文
    // ── 组件树 / 脏标记 ──────────────────────────────────────────
    // JSValue 默认值在实现单元构造函数里以 JS_NULL 初始化（JS_NULL 宏展开
    // 为 TU-local JS_MKVAL，放在导出类成员默认初始化器会触发模块 TU-local 警告）
    JSValue rootView;              ///< 根组件对象，保存最新组件树
    bool needRender = false;       ///< 脏标记，为 true 时下次渲染
    std::string baseDir_;          // evalFile 时记录的基础目录，用于相对路径解析
    JSModuleDef *kwikuiModule_ = nullptr;
    void *userPtr_ = nullptr;          // 用户自定义指针 (由 Application 注入树根)
    JSValue expandedRoot;          ///< 展开后的对象树 (每次 rebuild 更新)

    // ── rAF 队列 ─────────────────────────────────────────────────
    // 每树一份随 ctx 生死；reload() 必须在销毁旧 runtime 前清空
    // （JSValueRef 析构 JS_FreeValue 需旧 context 存活）
    std::uint64_t nextRafId_ = 1;
    std::vector<std::pair<std::uint64_t, std::shared_ptr<JSValueRef>>> rafQueue_;

    /// bytecode 映射: 模块名 → {data, size}
    std::unordered_map<std::string, std::pair<const std::uint8_t *, int>> bytecodeMap_;
    /// 已加载的文件模块列表（Debug 热重载用）
    std::vector<std::string> loadedModuleFiles_;

    /**
     * @brief 模块加载器回调：解析 import 路径，加载多文件
     *        import './header.js' → 读文件 → JS_Eval(MODULE) → 返回
     */
    static JSModuleDef *moduleLoader(JSContext *ctx, const char *module_name, void *opaque);
    /**
     * @brief 注册模块加载器到 JSRuntime (构造时调用一次)
     */
    void setupModuleLoader();
    /**
     * @brief 释放当前 JS 引擎资源（先清 rAF 队列/根引用，再 JS_FreeContext）
     */
    void releaseContext();
    /**
     * @brief 将 context 的 opaque/模块加载器/回调重新指向 this（移动后调用）
     */
    void adoptContext();
    /**
     * @brief 从模块对象提取默认导出，保存为 rootView
     */
    bool extractDefaultExport(JSValue moduleObj);

    // ── 工具函数 ─────────────────────────────────────────────────
    /**
     * @brief 从 JS 对象中提取字符串属性
     * @param ctx   QuickJS 上下文
     * @param obj   目标 JS 对象
     * @param propName 属性名称
     * @return 提取的字符串，失败返回空字符串
     */
    static std::string getStringProp(JSContext *ctx, JSValueConst obj, const char *propName);
};
#endif // KWIK_ENGINE_QUICKJS_CONTEXT_H
