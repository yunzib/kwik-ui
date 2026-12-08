#ifndef KWIK_APP_KWIK_RUNTIME_H
#define KWIK_APP_KWIK_RUNTIME_H
// ============================================================================
// 模块: kwik.app.runtime
// KwikRuntime — 一个 kwik 运行时实例（每窗口/每呈现场景一个）
//
// 多呈现目标支持（当前优化任务清单 §十四，约束推导定稿）：
//   聚合一棵 UI 树运行的全部状态：平台窗口引用 + 渲染线程 + JS 上下文 +
//   树根 + 层树/动画/事件路由 + 帧状态。Application 持有 N 个运行时
//   （多窗口 = N 个；单窗口旧构造 = 1 个）。
//
// 已知限制（多树下，§十四 遗留项）：
//   - Channel 为全局静态且绑定单一 JS ctx —— 多树时跨树共用一条通道，
//     完整按树拆分属后续项
//   - （已消除）原"虚拟键盘注入器全局单份/焦点钩子全局单份"——OSK 注入
//     经树服务槽 kSvcEventRouter 直取本树路由，焦点钩子改 FocusManager
//     实例成员 + TextInputSession 每树一份（kwik.core.input_session）
//   - CoreTimer 全局：树级 teardown 不清场（防误杀其它树），防线为组件
//     析构 clear（已审计补齐）；stopAll 仅进程退出时调用
// ============================================================================

#include "kwik/platform/window.h"
#include "kwik/engine/quickjs_context.h"
#include "kwik/render/render_thread.h"
#include "kwik/render/backend.h"
#include "kwik/render/graphics.h"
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

#include "kwik/std_umbrella.h"

class KwikRuntime {
public:
    /** @brief 运行配置（与 Application::RunConfig 的树相关字段同构，每运行时一份） */
    struct Config {
        std::string jsPath;                   // JS 入口文件
        bool enableHotReload = true;          // true=文件系统+热重载，false=嵌入式字节码
        std::vector<std::string> fontDirs;    // 字体搜索目录
        int width = 800;                      // 窗口逻辑宽度
        int height = 600;                     // 窗口逻辑高度
        BackendType backend = BackendType::Vulkan;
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
     *         CoreTimer 全局不清场——多树防误杀，见文件头已知限制） */
    void teardown();

    /** @brief 一帧的完整处理：动画驱动 → 布局 → 渲染提交（原主循环树内段）。
     *  @return true=本树仍存活；false=已请求关闭（调用方移除本运行时） */
    bool tick(bool hotReloadEnabled);

    /** @brief 请求关闭本运行时（WM_CLOSE 等；下一 tick 生效） */
    void requestClose() { closeRequested_ = true; }
    bool closeRequested() const { return closeRequested_; }

    /** @brief 窗口尺寸变化入口（Application 的平台事件回调转发；
     *         内部走 handleResize：swapchain 重建帧 + 全量重排重绘；
     *         并以根为预设目标补派 JS 视口感知事件——窗口事件非坐标
     *         事件，绕过 dispatcher 的 hitTest 路径） */
    void onWindowResize(int width, int height) {
        handleResize(width, height);
        // JS 视口感知事件的载荷转设计稿坐标（与 layoutSize 同源）：
        // 各件均为物理像素，DPI>1 时比布局空间大 scale 倍，直喂会造成
        // JS 侧尺寸错位（main.js 的 winSize 是布局 px 语义）
        Size ls = layoutSize();
        eventRouter_.feedWindowResize(static_cast<int>(ls.width), static_cast<int>(ls.height));
    }

    // ═══════════════ 访问器 ═══════════════
    QuickJSContext &jsContext() { return jsCtx_; }
    PlatformWindow &window() { return window_; }
    View *rootView() { return tree_.get(); }
    EventRouter &eventRouter() { return eventRouter_; }
    TaskQueue *taskQueue() { return taskQueue_; }         // 主线程任务队列（Application 注入）
    void setTaskQueue(TaskQueue *q) { taskQueue_ = q; }

    /** @brief 标记需要重新解析 JS 并重建 View 树 */
    void requestRender() { jsCtx_.requestRender(); }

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
    RenderThread renderThread_;
    QuickJSContext jsCtx_;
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
    std::unordered_map<std::string, std::filesystem::file_time_type> fileWatchCache_;    // HMR 文件时间戳缓存

    // ── 流程（原 Application 私有方法平移）──
    void rebuildTree();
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
