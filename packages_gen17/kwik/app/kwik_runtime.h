#ifndef KWIK_APP_KWIK_RUNTIME_H
#define KWIK_APP_KWIK_RUNTIME_H
// ============================================================================
// 模块: kwik.app.runtime
// KwikRuntime — 一个 kwik 运行时实例（每窗口/每呈现场景一个）
//
// 多呈现目标支持（约束推导定稿）：
//   聚合一棵 UI 树运行的全部状态：平台窗口引用 + 渲染线程 + JS 上下文 +
//   树根 + 层树/动画/事件路由 + 帧状态。Application 持有 N 个运行时
//   （多窗口 = N 个；单窗口旧构造 = 1 个）。
//
// 多树隔离：
//   - 桥面服务（BindingRegistry/窗口/帧统计/剪贴板/数据源）经 RuntimeScope
//     按运行时作用域路由，不写进程全局槽（teardown 不误清其他树）
//   - 反应层 expr 状态/队列/根读按运行时分桶；QuickJSContext 各自持独立
//     JSRuntime（内存上限/看门狗/模块加载器隔离）
//   - CoreTimer 按运行时归属（RuntimeScope 写入归属），teardown 只清本树
//   - JS Channel 按 jsCtx 生命周期 init/shutdown；本树事件/任务均带运行时
//     作用域与存活性令牌（关闭后待执行任务安全跳过）
//   - 已知限制：Channel 内部静态状态仍为进程级（HMR/多树按 ctx 绑定）
// ============================================================================

#include "kwik/platform/window.h"
#include "kwik/engine/quickjs_context.h"
#include "kwik/render/render_thread.h"
#include "kwik/render/backend.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/event/event.h"
#include "kwik/element/view.h"
#include "kwik/element/clipboard_service.h"
#include "kwik/element/selection.h"
#include "kwik/core/input_session.h"
#include "kwik/element/layer_stack.h"
#include "kwik/element/animation/animation_engine.h"
#include "kwik/bridge/binding_registry.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/core/task_queue.h"
#include "kwik/core/data_source.h"

#include "kwik/std_umbrella.h"

class KwikRuntime {
public:
    /** @brief 运行配置（与 Application::RunConfig 的树相关字段同构，每运行时一份） */
    struct Config {
        std::string jsPath;                   // JS 入口文件
        // true=文件系统+热重载（开发模式，附带 JS 对象/堆趋势日志）；false=嵌入式字节码（生产）
        bool enableHotReload = true;
        std::vector<std::string> fontDirs;    // 字体搜索目录
        int width = 800;                      // 窗口逻辑宽度
        int height = 600;                     // 窗口逻辑高度
        BackendType backend = defaultBackendType();
        /** 本窗口是否使用 3D（G3D/loadModel 等 mesh 渲染）：false = 后端不建
         *  全屏 depth 附件（省 4.6M @1920×1200），3D 绘制为 no-op。启动定死 */
        bool enable3D = false;
    };

    KwikRuntime(PlatformWindow &window, const Config &config);
    ~KwikRuntime();

    KwikRuntime(const KwikRuntime &) = delete;
    KwikRuntime &operator=(const KwikRuntime &) = delete;

    // ═══════════════ 生命周期 ═══════════════

    /** @brief 初始化：启动渲染线程 + 解析 JS + 首次布局（原 Application::init 树相关段） */
    bool init();

    /** @brief 按契约顺序释放绑定 JS/树 的运行时服务（树级 teardown；
     *         清理本树归属的 CoreTimer、摘窗口回调与本上下文回调） */
    void teardown();

    /** @brief 一帧的完整处理：动画驱动 → 布局 → 渲染提交（原主循环树内段）。
     *  @return true=本帧渲染了；false=静止/已请求关闭 */
    bool tick(bool hotReloadEnabled);

    /** @brief 请求关闭本运行时（WM_CLOSE 等；主循环下一轮移除/停止） */
    void requestClose() { closeRequested_ = true; }
    bool closeRequested() const { return closeRequested_; }

    /** @brief 本树事件路由派发（Application 主循环调用；内部带运行时作用域） */
    void pollEvents();

    /** @brief 原始窗口事件派发（Application 窗口回调调用；内部带运行时作用域） */
    void dispatchRawEvent(const RawEvent &rawEvent);

    /** @brief 窗口尺寸变化入口（Application 的平台事件回调转发；
     *         内部走 handleResize：swapchain 重建帧 + 全量重排重绘；
     *         并以根为预设目标补派 JS 视口感知事件——窗口事件非坐标
     *         事件，绕过 dispatcher 的 hitTest 路径） */
    void onWindowResize(int width, int height) {
        TextRenderPipeline::Scope textScope(textPipeline_);
        RuntimeScope runtimeScope(runtimeServices(), this);
        handleResize(width, height);
        // JS 视口感知事件的载荷转设计稿坐标（与 layoutSize 同源）：
        // 各件均为物理像素，DPI>1 时比布局空间大 scale 倍，直喂会造成
        // JS 侧尺寸错位（main.js 的 winSize 是布局 px 语义）
        Size ls = layoutSize();
        eventRouter_.feedWindowResize(static_cast<int>(ls.width), static_cast<int>(ls.height));
    }

    /** @brief 图形 surface 失效（切后台/挂起；窗口与运行时保活）
     *
     * 移动端语义：Activity/页面只是退到后台，surface 随系统回收。运行时
     * 不退出——挂起渲染、收起系统输入法，回前台后由 onSurfaceReady 用
     * 新 ANativeWindow/OHNativeWindow 重建 VkSurface 与 swapchain。
     * 桌面平台不会产生此事件。 */
    void onSurfaceLost();

    /** @brief 新图形 surface 就绪（回前台/窗口重建）：重建 surface + swapchain
     *  @param width/height 新 surface 物理尺寸（0 = 由后端从 surface 读取） */
    void onSurfaceReady(int width, int height);

    // ═══════════════ 访问器 ═══════════════
    QuickJSContext &jsContext() { return jsCtx_; }
    PlatformWindow &window() { return window_; }
    /** @brief 本窗口文本域（作用域接线用；字形缓存/上传队列/DPI 状态按窗口隔离） */
    TextRenderPipeline &textPipeline() { return textPipeline_; }
    View *rootView() { return tree_.get(); }
    EventRouter &eventRouter() { return eventRouter_; }
    TaskQueue *taskQueue() { return taskQueue_; }         // 主线程任务队列（Application 注入）
    void setTaskQueue(TaskQueue *q) { taskQueue_ = q; }

    /** @brief 标记需要重新解析 JS 并重建 View 树 */
    void requestRender() { jsCtx_.requestRender(); }

    // ═══════════════ 宿主数据直写（四通道） ═══════════════

    /** @brief 宿主 State 句柄：C++ 直接写 JS `new HostState(name, initial)` 的顶层标量 */
    class StateHandle {
    public:
        StateHandle() = default;
        /** 通常由 KwikRuntime::state() 创建；直接构造须保证 runtime 生命周期 */
        StateHandle(KwikRuntime &rt, std::string name) : rt_(&rt), name_(std::move(name)) {}

        /** 注册是否存在（UI 线程查询；worker 直接 set*，内部自动 marshal） */
        bool valid() const;
        bool setNumber(std::string_view key, double value);
        bool setBool(std::string_view key, bool value);
        bool setString(std::string_view key, std::string value);

    private:
        KwikRuntime *rt_ = nullptr;
        std::string name_;
    };

    /** @brief 取命名 State 句柄（JS 侧需先 `new HostState(name, initial)`） */
    StateHandle state(std::string name) { return StateHandle(*this, std::move(name)); }

    // ── Native Source（第二通道：宿主拥有的趋势/表格/自定义数据）──

    /** @brief 本运行时数据源注册表（自定义源 add/findAs/notify） */
    SourceRegistry &sources() { return sources_; }

    /** @brief 取/建系列写端（容量仅创建时生效；任意线程写，UI 自动失效） */
    SeriesWriter series(std::string name, std::size_t capacity = 1024) {
        return sources_.series(name, capacity);
    }
    /** @brief 取/建带时间戳系列写端（趋势数据面；任意线程写，UI 自动失效） */
    TimedSeriesWriter timedSeries(std::string name, std::size_t capacity = 4096) {
        return sources_.timedSeries(name, capacity);
    }
    /** @brief 取/建表格写端 */
    TableWriter table(std::string name) { return sources_.table(std::move(name)); }
    /** @brief 取/建通用动态值写端 */
    ValueWriter value(std::string name) { return sources_.value(std::move(name)); }

    /** @brief 移除命名数据源（Writer 仍存活；已挂视图收到空刷新） */
    bool removeSource(std::string_view name) { return sources_.remove(name); }

    /** @brief 自定义源更新后的显式 UI 失效入口 */
    void notifySource(std::string_view name) { sources_.notify(name); }

    /** @brief 宿主直接写 View 属性（setProp 逃生门；不持久，worker 自动 marshal） */
    bool setPropNumber(const char *id, const char *prop, double value);
    bool setPropBool(const char *id, const char *prop, bool value);
    bool setPropString(const char *id, const char *prop, const char *value);

    /** @brief 当前布局树 dump 文本（先序 type#id [frame] + 属性；rootId 非空取子树） */
    std::string dumpTreeText(const std::string &rootId = {}) const;

    /** @brief 帧门：本树是否需要渲染一帧（动画/脏/重绘请求） */
    bool needsFrame() const;

    /**
     * @brief 距本树下一次需要 tick 的毫秒数（主循环 idle 阻塞用）
     *
     * 汇总脏帧/rAF/布局请求/resize、长按、CoreTimer、Channel 定时器、
     * 动画与 HMR 轮询；返回 -1 表示本树无任何定时需求（可无限阻塞）。
     */
    std::int64_t nextWakeupMs() const;

    /** @brief HMR 文件轮询（仅 enableHotReload 时；每 tick 调用） */
    void pollHotReload();

    /**
     * @brief 加载失败内置错误页：JS 入口加载/树构建失败不再闪退/冻结——
     *  以 C++ 侧静态错误页（红底 + 标题 + 详情文本）接管树，进程存活等待
     *  修补后的 HMR 重载（成功后 reconcile 以错误页为旧树重建 JS 树）。
     *  置 errorPageMode_，tick 内 JS 面全停仅响应 resize。
     */
    void buildErrorPageTree(const std::string &title, const std::string &detail);
    bool errorPageMode() const { return errorPageMode_; }

private:
    PlatformWindow &window_;
    Config config_;
    // 每窗口文本域（声明早于 renderThread_：构造时把地址注入 RenderThreadConfig，
    // 析构时渲染线程先停/后端随时销毁，本域缓存与共享字体表生命周期独立）
    TextRenderPipeline textPipeline_;
    RenderThread renderThread_;
    QuickJSContext jsCtx_;
    SourceRegistry sources_;    // 宿主数据源（声明早于 tree_：树/适配器析构时仍存活）
    std::unique_ptr<ClipboardService> clipSvc_;    // 剪贴板服务（每树一份，适配本树窗口）
    std::unique_ptr<TextSelectionService> selectionSvc_;    // 文本选区服务（每树一份，槽 4 接线）
    // 输入会话（每树一份，槽 5 接线；FocusManager 焦点变化钩子发布快照）。
    // 声明序必须早于 tree_：树析构时 Keyboard 析构退订会话，会话须存活
    TextInputSession inputSession_;
    std::unique_ptr<View> tree_;
    EventRouter eventRouter_;
    LayerStack layers_;                  // 本树层树（S2-2 每树一份；根节点服务槽接线）
    AnimationEngine animations_;         // 本树动画引擎（S2-2 每树一份；根节点服务槽接线）
    BindingRegistry bindingRegistry_;    // 绑定注册表（本树增量更新）
    TaskQueue *taskQueue_ = nullptr;     // 主线程任务队列（Application 进程级注入）
    // 运行时存活性令牌：关闭 teardown 置 false，队列表/回调里捕获该令牌，
    // 关闭后待执行任务在解引用 this 前安全退出（防移除运行时后 UAF）
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);

    // ── 帧状态（原 Application 成员平移）──
    bool treeStructureChanged_ = true;   // 结构变化标志，renderFrame 消费后清空
    std::uint64_t frameId_ = 0;               // 单调递增帧序号（FrameSubmit.frameId）
    int resizeBurstFrames_ = 0;
    int pendingResizeW_ = 0;              // 待渲染帧携带的 resize 尺寸（>0 时 renderFrame 装配 needsResize，
    int pendingResizeH_ = 0;              //  resize 与内容帧合并，杜绝只重建交换链不呈现的空窗）
    std::chrono::steady_clock::time_point lastResizeRender_{};    // 上次同步完整帧时刻（WM_SIZE 风暴节流基准）
    Rect dirtyRect_;                     // 脏矩形累加器（每帧被 Graphics 写入）
    bool needsRedraw_ = true;            // 首帧要画
    bool closeRequested_ = false;
    bool errorPageMode_ = false;         // 加载失败降级模式（JS 面全停，静态错误页）
    bool teardownDone_ = false;         // teardown 幂等防护
    WindowInsets insets_{};              // 平台 insets（安全区 + 键盘高度；布局视口收缩用）
    std::chrono::steady_clock::time_point lastFileCheck_;    // HMR 上次轮询时间戳
    // HMR 文件时间戳缓存（存 file_time_type 的 tick 计数，避免接口单元在模块
    // purview 引入 compat.h 与消费者 TU 的同名内联函数冲突；实现侧再经 kwik::fs 转换）
    std::unordered_map<std::string, std::int64_t> fileWatchCache_;
    std::atomic<std::int64_t> dataStampNs_{0};    // 最近宿主数据写入时刻（ns；取走即清）
    std::chrono::steady_clock::time_point lastGcSample_{};    // GC 堆统计上次采样时刻
    // dev 模式 JS 对象计数日志（5s 节流）上次输出时刻与快照基线
    std::chrono::steady_clock::time_point lastJsStatsLog_{};
    std::int64_t lastJsObjectCount_ = 0;
    std::int64_t lastJsMallocCount_ = 0;
    std::int64_t lastJsHeapBytes_ = 0;
    bool hasJsStatsLog_ = false;

    // ── 流程（原 Application 私有方法平移）──
    RuntimeServices runtimeServices() const;
    /** @brief 生成带本运行时作用域/存活令牌的任务派发器（Channel/Source 共用） */
    std::function<void(std::function<void()>)> makeTaskDispatch();
    /** @brief 在当前线程以本运行时作用域执行任务（须存活） */
    void runScopedNow(std::function<void()> task);
    void markDataWriteNs(std::int64_t ns);
    std::int64_t takeDataStampNs();
    void rebuildTree();
    void dumpTreeIfRequested();
    void renderFrame();
    void relayoutTree(Size sz);
    void handleResize(int width, int height);
    void syncTextDpiScale();
    void preloadImageTextures(View *root);
    /** @brief 平台 insets 变化：收缩视口重排（surface 不重建） */
    void applyInsets(const WindowInsets &in);
    /** @brief 把当前焦点目标的输入快照同步到 TextInputSession（每帧去重发布） */
    void refreshInputSession();
    float renderScale();
    Size layoutSize();
    void onHotReloadTriggered(const std::string &path);
    void teardownJsBoundRuntime();
};
#endif // KWIK_APP_KWIK_RUNTIME_H
