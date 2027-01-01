// ============================================================================
// 模块实现: kwik.app.runtime
// KwikRuntime — 树相关流程自 Application 平移（S2-1a，行为零变化）：
//   init 树相关段 / rebuildTree / renderFrame / relayoutTree / handleResize /
//   HMR / teardown / tick（原主循环树内段）
// 未随迁（进程级，留 Application）：ThreadPool/Scheduler/虚拟键盘注入器/
//   主循环骨架与帧率统计
// ============================================================================
#include "kwik/bytecode_module.h"

#include "kwik/app/kwik_runtime.h"

#include "kwik/platform/window.h"
#include "kwik/engine/quickjs_context.h"
#include "kwik/render/render_thread.h"
#include "kwik/render/graphics.h"
#include "kwik/render/command_queue.h"
#include "kwik/render/command_buffer.h"
#include "kwik/event/event.h"
#include "kwik/element/view.h"
#include "kwik/element/text.h"
#include "kwik/core/props.h"
#include "kwik/element/clipboard_service.h"
#include "kwik/element/selection.h"
#include "kwik/element/layer_view.h"
#include "kwik/bridge/element_parser.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/backend.h"
#include "kwik/core/log.h"
#include "kwik/render/texture_manager.h"
#include "kwik/element/image.h"
#include "kwik/bridge/binding_registry.h"
#include "kwik/bridge/host_state.h"
#include "kwik/bridge/host_prop.h"
#include "kwik/engine/channel.h"
#include "kwik/engine/vm_callbacks.h"
#include "kwik/core/task_queue.h"
#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/element/animation/animation_engine.h"
#include "kwik/bridge/bindings.h"
#include "kwik/core/timer.h"

#include "kwik/std_umbrella.h"

#include "kwik/compat.h"    // kwik::print/println（KWIK_DUMP_TREE 布局 dump）

// ============================================================================
// 字节码模块表注册（自 application.cpp 迁入——仅 KwikRuntime::init 消费）
// 由 kwik_js_reg.cpp 静态初始化时调用，注入字节码指针
// ============================================================================
namespace {
const BytecodeModule *s_bytecodeModules = nullptr;
int s_bytecodeModuleCount = 0;

std::int64_t steadyNowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

float elapsedMs(std::chrono::steady_clock::time_point start, std::chrono::steady_clock::time_point end) {
    return static_cast<float>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count() / 1e6);
}
}    // namespace

extern "C" void kwik_register_app_js(const BytecodeModule *modules, int count) {
    s_bytecodeModules = modules;
    s_bytecodeModuleCount = count;
}

// ============================================================================
// RuntimeClipboardService — ClipboardService → 本树平台窗口转发
// 每树一份（构造时以本窗初始化）；窗口侧未提供剪贴板能力（接口默认
// 实现）时安全失败返回 false，组件层跳过
//
// 富文本 runs 走自定义注册格式（kwik/text-runs-v2，见 clipboard_service
// 模块接口的布局注释：magic + runCount + 每 run recordLen 定界记录），
// 字节编解码在 serializeTextRuns/deserializeTextRuns（纯逻辑，core_tests
// 直测读写一致性）；本类只负责纯文本先行 + 自定义格式追加的写入顺序
// ============================================================================
namespace {
class RuntimeClipboardService : public ClipboardService {
public:
    explicit RuntimeClipboardService(PlatformWindow &w) : window_(&w) {}
    bool getText(std::string &out) override {
        if (window_->GetClipboardText(out)) return true;
        Log::debug("[Clipboard] 读取失败（剪贴板打开失败/无文本数据）");
        return false;
    }
    bool setText(const std::string &text) override {
        if (text.empty()) return false;    // 空文本写入=清空剪贴板，组件层无此需求
        return window_->SetClipboardText(text);    // 平台不支持/打开失败时如实返回 false
    }
    bool setRuns(const std::vector<TextRun> &runs, const std::string &plainFallback) override {
        // 顺序约定：先纯文本（内部 EmptyClipboard），再追加自定义格式——
        // 两次写入共存，外部应用读到纯文本，本框架读到完整样式
        if (!setText(plainFallback)) return false;
        return window_->SetClipboardCustom(kTextRunsClipboardFormat, serializeTextRuns(runs));
    }
    bool getRuns(std::vector<TextRun> &out) override {
        std::string b;
        if (!window_->GetClipboardCustom(kTextRunsClipboardFormat, b)) return false;
        // 畸形数据（magic 不符/截断/字段越界）返回 false → 组件层回落纯文本粘贴
        return deserializeTextRuns(b, out);
    }

private:
    PlatformWindow *window_;
};
}    // namespace

// ============================================================================
// 构造 / 析构 / 生命周期
// ============================================================================
// GCC7 兼容：低版本逐字段装配 RenderThreadConfig；GCC8+ 保留聚合指定初始化器
static RenderThreadConfig makeRenderThreadConfig(const KwikRuntime::Config &config,
                                                 TextRenderPipeline *pipeline) {
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 8
    RenderThreadConfig cfg;
    cfg.backendType = config.backend;
    cfg.initialWidth = config.width;
    cfg.initialHeight = config.height;
    cfg.enable3D = config.enable3D;
    cfg.textPipeline = pipeline;
    cfg.callbacks.onError = [](const std::string &e) { Log::error("渲染线程错误: {}", e); };
    cfg.callbacks.onStarted = []() { Log::info("渲染线程启动"); };
    cfg.callbacks.onStopped = []() { Log::info("渲染线程停止"); };
    return cfg;
#else
    return RenderThreadConfig{
        .backendType = config.backend,
        .initialWidth = config.width,
        .initialHeight = config.height,
        .enable3D = config.enable3D,
        .textPipeline = pipeline,
        .callbacks = {
            .onError = [](const std::string &e) { Log::error("渲染线程错误: {}", e); },
            .onStarted = []() { Log::info("渲染线程启动"); },
            .onStopped = []() { Log::info("渲染线程停止"); },
        },
    };
#endif
}

KwikRuntime::KwikRuntime(PlatformWindow &window, const Config &config)
    : window_(window), config_(config), textPipeline_(),
      renderThread_(window, makeRenderThreadConfig(config, &textPipeline_)),
      jsCtx_{},
      clipSvc_(std::make_unique<RuntimeClipboardService>(window)),
      selectionSvc_(std::make_unique<TextSelectionService>()) {}

KwikRuntime::~KwikRuntime() { teardown(); }

RuntimeServices KwikRuntime::runtimeServices() const {
    return RuntimeServices{
        const_cast<BindingRegistry *>(&bindingRegistry_),
        const_cast<PlatformWindow *>(&window_),
        const_cast<RenderThread *>(&renderThread_),
        const_cast<ClipboardService *>(clipSvc_.get()),
        const_cast<SourceRegistry *>(&sources_),
    };
}

void KwikRuntime::runScopedNow(std::function<void()> task) {
    RuntimeScope scope(runtimeServices(), this);
    TextRenderPipeline::Scope textScope(textPipeline_);
    if (task) task();
}

std::function<void(std::function<void()>)> KwikRuntime::makeTaskDispatch() {
    auto token = alive_;
    TaskQueue *q = taskQueue_;
    return [this, token, q](std::function<void()> task) {
        if (!token->load(std::memory_order_acquire)) return;
        auto run = [this, token, task = std::move(task)]() mutable {
            if (!token->load(std::memory_order_acquire)) return;
            runScopedNow(std::move(task));
        };
        if (q) {
            q->post(std::move(run));
        } else {
            run();
        }
    };
}

void KwikRuntime::teardown() {
    if (teardownDone_) return;
    teardownDone_ = true;
    alive_->store(false, std::memory_order_release);    // 待执行任务/回调先失效
    TextRenderPipeline::Scope textScope(textPipeline_);
    RuntimeScope runtimeScope(runtimeServices(), this);
    window_.HideKeyboard();    // 运行时关闭：先收系统输入法，避免面板悬留
    // 摘窗口侧回调：窗口由调用方持有，可能活过运行时（关闭后不再回调本对象）
    window_.SetRawEventCallback(nullptr);
    window_.SetModalLoopPump(nullptr);
    window_.SetImeTextCallback(nullptr);
    window_.SetInsetsCallback(nullptr);
    // ① 先摘本树纹理域并停渲染线程：摘域向本后端入队销毁（线程安全，
    //    只清本树域并摘除域键）；随后渲染线程停机路径解绑本窗口文本域并
    //    销毁后端（cleanup 在渲染线程内完成，避免 UI 线程触碰已释放后端）。
    if (RenderBackend *backend = renderThread_.backend()) {
        TextureManager::instance().destroyBackend(backend);
    }
    renderThread_.stop(true);    // 停机路径解绑本窗口文本域并销毁后端
    renderThread_.setTextPipeline(nullptr);
    // ② 按契约顺序释放 JS/树绑定服务（含本树归属 CoreTimer/上下文回调）
    teardownJsBoundRuntime();
    // 树/适配器已随 teardown 摘除；最终释放本运行时数据源
    sources_.clear();
    Channel::shutdown(jsCtx_.getPtr());
}

// ============================================================================
// 宿主数据直写 — HostState / C++ setProp
// ============================================================================

bool KwikRuntime::StateHandle::valid() const {
    return rt_ && HostStateRegistry::has(rt_->jsContext().getPtr(), name_);
}

void KwikRuntime::markDataWriteNs(std::int64_t ns) {
    if (ns <= 0) return;
    std::int64_t current = dataStampNs_.load(std::memory_order_relaxed);
    while ((current == 0 || ns < current) &&
           !dataStampNs_.compare_exchange_weak(current, ns, std::memory_order_relaxed)) {
    }
}

std::int64_t KwikRuntime::takeDataStampNs() {
    const std::int64_t own = dataStampNs_.exchange(0, std::memory_order_relaxed);
    const std::int64_t source = sources_.consumeNotifyStampNs();
    if (own == 0) return source;
    if (source == 0) return own;
    return std::min(own, source);
}

bool KwikRuntime::StateHandle::setNumber(std::string_view key, double value) {
    if (!rt_ || !rt_->alive_->load(std::memory_order_acquire)) return false;
    const std::int64_t stampNs = steadyNowNs();
    auto token = rt_->alive_;
    auto apply = [rt = rt_, token, name = name_, key = std::string(key), value, stampNs]() {
        if (!token->load(std::memory_order_acquire)) return;
        RuntimeScope scope(rt->runtimeServices(), rt);
        TextRenderPipeline::Scope textScope(rt->textPipeline());
        HostStateRegistry::setNumber(rt->jsContext().getPtr(), name, key, value);
        rt->markDataWriteNs(stampNs);
    };
    if (auto *q = rt_->taskQueue(); q && !q->isMainThread()) {
        q->post([apply = std::move(apply)]() { apply(); });
        return true;
    }
    apply();
    return true;
}

bool KwikRuntime::StateHandle::setBool(std::string_view key, bool value) {
    if (!rt_ || !rt_->alive_->load(std::memory_order_acquire)) return false;
    const std::int64_t stampNs = steadyNowNs();
    auto token = rt_->alive_;
    auto apply = [rt = rt_, token, name = name_, key = std::string(key), value, stampNs]() {
        if (!token->load(std::memory_order_acquire)) return;
        RuntimeScope scope(rt->runtimeServices(), rt);
        TextRenderPipeline::Scope textScope(rt->textPipeline());
        HostStateRegistry::setBool(rt->jsContext().getPtr(), name, key, value);
        rt->markDataWriteNs(stampNs);
    };
    if (auto *q = rt_->taskQueue(); q && !q->isMainThread()) {
        q->post([apply = std::move(apply)]() { apply(); });
        return true;
    }
    apply();
    return true;
}

bool KwikRuntime::StateHandle::setString(std::string_view key, std::string value) {
    if (!rt_ || !rt_->alive_->load(std::memory_order_acquire)) return false;
    const std::int64_t stampNs = steadyNowNs();
    auto token = rt_->alive_;
    auto apply = [rt = rt_, token, name = name_, key = std::string(key), value = std::move(value), stampNs]() {
        if (!token->load(std::memory_order_acquire)) return;
        RuntimeScope scope(rt->runtimeServices(), rt);
        TextRenderPipeline::Scope textScope(rt->textPipeline());
        HostStateRegistry::setString(rt->jsContext().getPtr(), name, key, value);
        rt->markDataWriteNs(stampNs);
    };
    if (auto *q = rt_->taskQueue(); q && !q->isMainThread()) {
        q->post([apply = std::move(apply)]() { apply(); });
        return true;
    }
    apply();
    return true;
}

bool KwikRuntime::setPropNumber(const char *id, const char *prop, double value) {
    if (!id || !prop || !alive_->load(std::memory_order_acquire)) return false;
    std::string sid = id, sprop = prop;
    const std::int64_t stampNs = steadyNowNs();
    auto token = alive_;
    auto apply = [this, token, sid = std::move(sid), sprop = std::move(sprop), value, stampNs]() {
        if (!token->load(std::memory_order_acquire)) return false;
        RuntimeScope scope(runtimeServices(), this);
        TextRenderPipeline::Scope textScope(textPipeline_);
        const bool ok = HostProp::setNumber(jsCtx_.getPtr(), sid.c_str(), sprop.c_str(), value);
        if (ok) markDataWriteNs(stampNs);
        return ok;
    };
    if (taskQueue_ && !taskQueue_->isMainThread()) {
        taskQueue_->post([apply = std::move(apply)]() { apply(); });
        return true;
    }
    return apply();
}

bool KwikRuntime::setPropBool(const char *id, const char *prop, bool value) {
    if (!id || !prop || !alive_->load(std::memory_order_acquire)) return false;
    std::string sid = id, sprop = prop;
    const std::int64_t stampNs = steadyNowNs();
    auto token = alive_;
    auto apply = [this, token, sid = std::move(sid), sprop = std::move(sprop), value, stampNs]() {
        if (!token->load(std::memory_order_acquire)) return false;
        RuntimeScope scope(runtimeServices(), this);
        TextRenderPipeline::Scope textScope(textPipeline_);
        const bool ok = HostProp::setBool(jsCtx_.getPtr(), sid.c_str(), sprop.c_str(), value);
        if (ok) markDataWriteNs(stampNs);
        return ok;
    };
    if (taskQueue_ && !taskQueue_->isMainThread()) {
        taskQueue_->post([apply = std::move(apply)]() { apply(); });
        return true;
    }
    return apply();
}

bool KwikRuntime::setPropString(const char *id, const char *prop, const char *value) {
    if (!id || !prop || !value || !alive_->load(std::memory_order_acquire)) return false;
    std::string sid = id, sprop = prop, sval = value;
    const std::int64_t stampNs = steadyNowNs();
    auto token = alive_;
    auto apply = [this, token, sid = std::move(sid), sprop = std::move(sprop), sval = std::move(sval), stampNs]() {
        if (!token->load(std::memory_order_acquire)) return false;
        RuntimeScope scope(runtimeServices(), this);
        TextRenderPipeline::Scope textScope(textPipeline_);
        const bool ok = HostProp::setString(jsCtx_.getPtr(), sid.c_str(), sprop.c_str(), sval.c_str());
        if (ok) markDataWriteNs(stampNs);
        return ok;
    };
    if (taskQueue_ && !taskQueue_->isMainThread()) {
        taskQueue_->post([apply = std::move(apply)]() { apply(); });
        return true;
    }
    return apply();
}


// ============================================================================
// teardownJsBoundRuntime — 按契约顺序释放绑定 JS/树 的运行时服务
// （dtor 与 HMR 共用；顺序契约唯一权威）
//
//   ① AnimationEngine::stopAll —— 动画 onComplete 会 resolve JS Promise，
//      必须先于 JS 上下文销毁（跳过则退出时 gc_obj_list 非空 → quickjs 断言）
//   ② LayerStack::clear+setBase(nullptr) —— borrowed View*，先于树析构
//   ③ Channel::shutdown 由调用方随后调用（先于 JS_FreeContext）
// ============================================================================
void KwikRuntime::teardownJsBoundRuntime() {
    animations_.stopAll();
    layers_.clear();
    layers_.setBase(nullptr);
    // 解除根节点层树/动画引擎接线：成员析构序 layers_/animations_ 均先于
    // tree_，随后的 tree_.reset() 期间各浮层 dtor 硬注销与 ~View 动画
    // 反注册经 layersOf/treeService 判空跳过，不再触碰已析构成员
    // （rebuild 路径随后重接线，见 :292）
    if (tree_) {
        tree_->setTreeService(View::kSvcLayerStack, nullptr);
        tree_->setTreeService(View::kSvcAnimEngine, nullptr);
        tree_->setTreeService(View::kSvcRenderBackend, nullptr);    // 后端可能已随渲染线程销毁
        tree_->setTreeService(View::kSvcClipboard, nullptr);
        tree_->setTreeService(View::kSvcSelection, nullptr);
        tree_->setTreeService(View::kSvcInputSession, nullptr);
        tree_->setTreeService(View::kSvcEventRouter, nullptr);
    }
    // 树即将销毁：选区宿主随之悬空，显式清空会话（pruneIfDead 之外的双保险）
    selectionSvc_->clear();
    // 会话订阅不在此清场：Keyboard 实例随树析构时经 dtor→deactivate 退订
    // （会话声明序早于 tree_，整个树析构期存活）；零强制关闭、零多余回调
    // 整树先显式销毁（expr 槽/绑定反向引用在 ctx 与注册表存活期释放），
    // 再清空绑定注册表：残留条目不会在 State 地址复用时悬空。
    tree_.reset();
    bindingRegistry_.clear();
    HostStateRegistry::clear(jsCtx_.getPtr());    // 宿主 State 句柄随本树注销
    // 旧树的 Source 适配器即将析构；先摘回调（数据源本身跨 HMR 保留）
    sources_.clearAttachments();
    // 清本上下文回调（render/rootScope/incremental 捕获 this，防 HMR/teardown 悬垂）
    clear_context_callbacks(jsCtx_.getPtr());
    // 仅清本运行时归属的定时器（不误伤其他树/进程级宿主定时器）
    CoreTimer::clearOwner(this);
}

// ============================================================================
// init — 启动渲染线程、解析 JS、首次布局（原 Application::init 树相关段）
// ============================================================================
bool KwikRuntime::init() {
    // 本窗口文本域作用域：init 内全部 TextRenderPipeline::instance() 解析到
    // 本运行时独立域（共享字体表，独立字形缓存/图集/上传队列/DPI 上下文）
    TextRenderPipeline::Scope textScope(textPipeline_);
    // 本运行时服务作用域：桥面/JS 回调/定时器归属均解析到本运行时
    RuntimeScope runtimeScope(runtimeServices(), this);
    // ① 渲染线程：启动前显式注入本窗口文本域（线程内后端初始化后绑定）
    renderThread_.setTextPipeline(&textPipeline_);
    if (!renderThread_.start()) {
        Log::error("渲染线程启动失败");
        return false;
    }
    auto tWait = std::chrono::steady_clock::now();
    if (!renderThread_.waitForRunning(5000)) {
        Log::error("渲染线程启动失败或超时");
        renderThread_.stop(true);    // 失败快速返回路径同步回收渲染线程与队列
        return false;
    }
    Log::info("[startup] wait_render_ready = {} ms",
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - tWait).count());

    TextureManager::instance().registerBackend(renderThread_.backend());

    // ② 注册字体目录 + 加载字体
    auto &pipe = TextRenderPipeline::instance();
    for (auto &dir : config_.fontDirs) pipe.addFontDir(dir);
    auto tFont = std::chrono::steady_clock::now();
    // 混合字体策略（Flutter/Qt 式）：主字体优先平台系统默认（Win=微软雅黑 /
    // macOS=苹方 / Linux=Noto CJK）——观感与系统一致、零捆绑驻留、自带文件
    // 不进内存；仅无系统字体环境（嵌入式 drm/fbdev）回退仓库自带 NotoSansSC
    // （TTF glyf 按需读取；请求名不带扩展名，resolveFontPath 扩展序 .ttf 优先）
    FontId mainFont = pipe.loadSystemDefaultFont();
    if (mainFont == kInvalidFontId) mainFont = pipe.loadFont("NotoSansSC-Regular");
    Log::info("[startup] font_load = {} ms",
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - tFont).count());
    if (mainFont == kInvalidFontId) { Log::error("字体加载失败: 系统默认与自带 NotoSansSC 均不可用"); }
    // 系统回退链：主字体缺字形（emoji 等）时塑形按码点逐级回退，
    // 激活 FontManager 的回退查找（此前 setFallback 全仓零调用 = 死代码）
    TextRenderPipeline::instance().registerSystemFallbacks(mainFont);

    // ③ 注册 kwikui C 模块（在 evalFile 之前，确保 JS import 'kwikui' 能找到）
    if (!register_kwikui_module(jsCtx_)) {
        Log::error("kwikui C module registration failed");
        buildErrorPageTree("运行时初始化失败", "kwikui C 模块注册失败（内部缺陷或资源不足）");
        relayoutTree(layoutSize());
        errorPageMode_ = true;
        // Channel 对称初始化（teardown 释放路径期望有绑定实例）
        Channel::init(jsCtx_.getPtr(), makeTaskDispatch(), taskQueue_);
        needsRedraw_ = true;
        return true;
    }

    // ④ 加载 JS（文件系统=开发 / 字节码=生产）。任一失败不再闪退——
    //    渲染内置错误页后以降级模式存活（tick 跳过 JS 面，页静态重绘）。
    auto degradeToErrorPage = [&](const std::string &title, const std::string &detail) {
        buildErrorPageTree(title, detail);
        relayoutTree(layoutSize());
        errorPageMode_ = true;
        // Channel 仍初始化：teardown 对称释放 + 错误页模式 tick 不触碰其面
        Channel::init(jsCtx_.getPtr(), makeTaskDispatch(), taskQueue_);
        needsRedraw_ = true;
        return true;
    };
    // ⑤a 窗口/数据源查询面提前接线：JS 模块顶层（evalFile/字节码初始化）
    // 即可使用 getWindowSize/getViewport 与 getSourceSnapshot（RuntimeScope 提供）
    sources_.setDispatch(makeTaskDispatch());

    if (config_.enableHotReload) {
        if (!jsCtx_.evalFile(config_.jsPath.c_str())) {
            Log::error("JS 加载失败: {}", config_.jsPath);
            return degradeToErrorPage("JS 入口加载失败", "文件: " + config_.jsPath);
        }
        lastFileCheck_ = std::chrono::steady_clock::now();
    } else {
        if (!s_bytecodeModules || s_bytecodeModuleCount == 0) {
            Log::error("生产模式需要嵌入字节码，请在 CMake 中添加 kwik_js()");
            return degradeToErrorPage("构建错误：缺少嵌入字节码",
                                      "CMake 需添加 kwik_js() 嵌入 JS 模块（生产模式）");
        }
        jsCtx_.registerBytecodeModules(s_bytecodeModules, s_bytecodeModuleCount);
        if (!jsCtx_.evalBytecodeModule(s_bytecodeModules[0].name.data())) {
            Log::error("JS bytecode 加载失败");
            return degradeToErrorPage("JS 模块初始化失败",
                                      "字节码计算/顶层执行失败（常见：顶层抛异常，详见启动日志）");
        }
    }

    // ⑤ 增量更新/窗口/帧统计/剪贴板/数据源均由 RuntimeScope 路由到本运行时

    // ⑥ 解析 View 树
    tree_ = ElementParser::parse(jsCtx_.getPtr(), jsCtx_.getRootView());
    jsCtx_.releaseExpandedRoot();    // 静态描述符解析后释放，只保留动态 expr 函数/绑定
    if (!tree_) {
        Log::error("UI parsing failed!");
        return degradeToErrorPage("UI 构建失败",
                                  "根视图解析失败（常见：creator 抛异常，详见启动日志）");
    }
    jsCtx_.setUserPointer(tree_.get());
    layers_.setBase(tree_.get());    // 多图层管理器：base 指向主树根

    // 根节点服务槽接线（须在 preloadImageTextures 之前：Image 预建纹理
    // 经 kSvcRenderBackend 槽路由本树后端——晚接则 preload 拿到 null 后端）
    tree_->setTreeService(View::kSvcLayerStack, &layers_);
    tree_->setTreeService(View::kSvcAnimEngine, &animations_);
    tree_->setTreeService(View::kSvcRenderBackend, renderThread_.backend());
    tree_->setTreeService(View::kSvcClipboard, clipSvc_.get());
    tree_->setTreeService(View::kSvcSelection, selectionSvc_.get());
    tree_->setTreeService(View::kSvcInputSession, &inputSession_);
    tree_->setTreeService(View::kSvcEventRouter, &eventRouter_);
    tree_->notifyTreeServicesReady();    // 初始 active 图层等服务依赖组件补注册

    // px = 逻辑像素：布局空间与文字密度统一跟随 S 因子
    TextRenderPipeline::instance().setDpiScale(renderScale());
    Log::info("[demo] runtime: layoutSize={}x{} renderScale={:.3f}",
              layoutSize().width, layoutSize().height, renderScale());

    // ⑦ measure 循环 + layout
    relayoutTree(layoutSize());
    dumpTreeIfRequested();    // KWIK_DUMP_TREE 布局 dump（首屏布局完成后一次）

    // 预创建所有 Image 纹理：首屏图片当帧就绪（资源通道入队线程安全，
    // 渲染线程帧首批量上传，无 UI 线程 GPU 提交）
    preloadImageTextures(tree_.get());

    // ⑧ 事件系统
    eventRouter_.setRootTarget(&layers_);    // 事件路由根：LayerStack
    eventRouter_.setContentTransform(renderScale(), 0.0f, 0.0f);

    // 输入会话发布接线（焦点变化 → 快照发布）：实例级 hook，每树一份不串扰
    // （旧进程级全局 hook 的多树串扰，就此消除）。发布内容=当前聚焦目标的
    // publishedTraits()（聚焦编辑器发全量快照，非编辑器/无焦点发 nullopt）
    eventRouter_.focusManager().setFocusChangeHook([this](EventTarget *t) {
        std::optional<TextInputTraits> snap;
        if (t) snap = t->publishedTraits();
        inputSession_.publish(snap);
    });

    // 系统 IME 接线（移动端）：快照有值且非只读 → 拉起/更新键盘；无聚焦
    // 编辑器或只读 → 收起。桌面平台 ShowKeyboard 默认 no-op，应用内
    // Keyboard OSK 仍由 JS 显式控制，不受此链路影响。
    inputSession_.addListener([this](const TextInputSession::Snapshot &snap) {
        if (snap && !snap->readOnly)
            window_.ShowKeyboard(*snap);
        else
            window_.HideKeyboard();
    });

    // 系统 IME 最终文本回送（Android/HarmonyOS 隐藏编辑视图 → 焦点编辑器）。
    // 平台在自身事件泵线程调用，与本运行时 tick 同线程（Android PollEvents）。
    window_.SetImeTextCallback([this, token = alive_](const std::string &text, std::size_t selStart,
                                                      std::size_t selEnd, bool textChanged) {
        if (!token->load(std::memory_order_acquire)) return;
        RuntimeScope scope(runtimeServices(), this);
        TextRenderPipeline::Scope textScope(textPipeline_);
        if (EventTarget *t = eventRouter_.focusManager().focused())
            t->applyImeText(text, selStart, selEnd, textChanged);
    });

    // 平台 insets（安全区/键盘高度）→ 布局视口收缩重排（surface 不重建）。
    // 回调经平台事件泵在本线程派发；初值由壳在首帧前注入，这里取一次兜底。
    window_.SetInsetsCallback([this](const WindowInsets &in) { applyInsets(in); });
    applyInsets(window_.GetInsets());

    // 桌面悬停指针形状：EventRouter 沿命中链取最近 cursor 声明 → 平台下发
    //（移动端 SetCursorShape 默认 no-op，触屏无指针形状语义）
    eventRouter_.setCursorHook([this](CursorShape shape) { window_.SetCursorShape(shape); });

    // 生命周期: 首树挂载通知（前序遍历，仅新建节点触发 handlers.onMount）
    ElementParser::firePendingMounts(tree_.get());

    // ⑨ Channel（绑本树 ctx；taskQueue 由 Application 注入的进程级队列）
    Channel::init(jsCtx_.getPtr(), makeTaskDispatch(), taskQueue_);

    needsRedraw_ = true;    // 首帧必画
    return true;
}

// ============================================================================
// refreshInputSession — 当前焦点编辑器快照同步（每帧去重发布）
//
// 焦点钩子只在焦点切换时发布；光标移动/选区变化/滚动导致 caretRect 变化
// 需要持续刷新。快照相等时 TextInputSession::publish 直接返回，不做通知，
// 因此每帧调用只承担一次 publishedTraits() 取值成本。
// ============================================================================
void KwikRuntime::refreshInputSession() {
    if (errorPageMode_) {
        inputSession_.publish(std::nullopt);
        return;
    }
    if (!tree_) return;
    // 只有本帧可能有光标/选区/文本/滚动变化时才重取快照：这些变更都会
    // markDirty；静止帧跳过可避免每帧复制整段文本。
    if (!needsRedraw_ && !tree_->hasDirtySubtree()) return;
    std::optional<TextInputTraits> snap;
    if (EventTarget *t = eventRouter_.focusManager().focused()) snap = t->publishedTraits();
    inputSession_.publish(snap);
}

// ============================================================================
// tick — 一帧的树内处理（原 Application::run 主循环树内段平移）
// 返回值：true=本帧渲染了（调用方勿休眠）；false=静止（可短休眠）
// ============================================================================
void KwikRuntime::pollEvents() {
    if (!alive_->load(std::memory_order_acquire)) return;
    RuntimeScope scope(runtimeServices(), this);
    TextRenderPipeline::Scope textScope(textPipeline_);
    eventRouter_.poll();
}

void KwikRuntime::dispatchRawEvent(const RawEvent &rawEvent) {
    if (!alive_->load(std::memory_order_acquire)) return;
    RuntimeScope scope(runtimeServices(), this);
    TextRenderPipeline::Scope textScope(textPipeline_);
    jsCtx_.resetExecWatchdog();    // 事件回调 JS 共享 1s 预算（防死循环冻结）
    eventRouter_.feedRawEvent(rawEvent);
}

bool KwikRuntime::tick(bool hotReloadEnabled) {
    if (!alive_->load(std::memory_order_acquire)) return false;
    TextRenderPipeline::Scope textScope(textPipeline_);    // 本窗口文本域作用域
    RuntimeScope scope(runtimeServices(), this);           // 本运行时服务/定时器归属
    jsCtx_.resetExecWatchdog();    // 本帧全部 JS（dispatch/rAF/微任务/工厂）共享 1s 预算，防死循环冻结
    {
        // GC/堆观测：按 500ms 节流采样，避免每帧遍历 QuickJS 分配器
        const auto now = std::chrono::steady_clock::now();
        if (lastGcSample_ == std::chrono::steady_clock::time_point{} ||
            now - lastGcSample_ >= std::chrono::milliseconds(500)) {
            const auto mem = jsCtx_.memoryStats();
            renderThread_.updateGcStats(mem.heapBytes, mem.objectCount);
            lastGcSample_ = now;
            // dev 模式（源码/热重载）每 5s 输出 JS 对象/堆趋势，便于长跑观察
            // 对象或内存只增不减；生产字节码模式静默（零日志噪音）。
            if (config_.enableHotReload &&
                (lastJsStatsLog_ == std::chrono::steady_clock::time_point{} ||
                 now - lastJsStatsLog_ >= std::chrono::seconds(5))) {
                const std::int64_t objDelta = hasJsStatsLog_ ? mem.objectCount - lastJsObjectCount_ : 0;
                const std::int64_t mallocDelta = hasJsStatsLog_ ? mem.mallocCount - lastJsMallocCount_ : 0;
                const std::int64_t heapDelta = hasJsStatsLog_ ? mem.heapBytes - lastJsHeapBytes_ : 0;
                Log::info("[dev:js] objects={} (delta={}) heapBytes={} (delta={}) mallocCount={} (delta={})",
                          mem.objectCount, objDelta, mem.heapBytes, heapDelta, mem.mallocCount, mallocDelta);
                lastJsObjectCount_ = mem.objectCount;
                lastJsMallocCount_ = mem.mallocCount;
                lastJsHeapBytes_ = mem.heapBytes;
                lastJsStatsLog_ = now;
                hasJsStatsLog_ = true;
            }
        }
    }
    refreshInputSession();         // 焦点编辑器快照（光标/选区随事件更新）
    // Debug 热重载：JS 文件轮询（内部 300ms 节流；此前从未接线，HMR 不可达）。
    // 错误页降级模式下也跑——修补后的文件经 HMR 成功路径接管错误页
    if (hotReloadEnabled) pollHotReload();
    // 错误页降级模式：JS 引擎面全停（ctx 为空/树为静态错误页），仅响应
    // resize 重排与其余重绘请求，页不再有任何动态行为
    if (errorPageMode_) {
        if (pendingResizeW_ <= 0 && !needsRedraw_) return false;
        if (pendingResizeW_ > 0) {
            relayoutTree(layoutSize());
            needsRedraw_ = true;
        }
        needsRedraw_ = false;
        renderFrame();
        return true;
    }
    // ② Channel flush（C++→JS dispatch + 帧合并 + 定时器）
    Channel::flush(jsCtx_.getPtr());
    // rAF: 每帧回调（flush 后、微任务前——回调内改 State 经下方 isRenderNeeded
    // 当帧消费；产生的 Promise 续体由下方 processMicrotasks 同帧消化）
    bool rafRan = jsCtx_.runAnimationFrameCallbacks();
    // ③ 微任务（Promise.then / async 恢复）——必须在 rebuildTree 前消费
    jsCtx_.processMicrotasks();

    CoreTimer::tick();    // 驱动本运行时归属的定时器（RuntimeScope 已设归属=this）

    animations_.update(
        std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(),
        static_cast<void *>(tree_.get()));
    // 布局属性动画中 → 重新布局 + 全量重编
    if (animations_.hasLayoutAnimation()) {
        relayoutTree(layoutSize());
        // tree_ 防护：树重建窗口中途/错误页路径下可为空，此分支别处调用点
        // （rebuildTree/resize/DPI）均有 if (tree_) 兜底，唯此处裸调
        if (tree_) tree_->markAllDirty();
        needsRedraw_ = true;
    }

    // 节点级动态表达式按帧合并求值：直写 View 属性/局部 children 槽位，
    // 不重跑根渲染函数；必须在根重建与布局请求处理之前消费。
    if (exprHasPendingUpdates()) {
        if (exprFlushPending(jsCtx_.getPtr())) treeStructureChanged_ = true;
    }

    if (jsCtx_.isRenderNeeded()) {
        // 重建树前先停止所有动画，避免 target_ 悬空
        animations_.stopAll();
        rebuildTree();
    }

    // 常规布局请求（无布局动画时）
    if (!animations_.hasLayoutAnimation() && tree_ && tree_->hasLayoutRequest()) {
        relayoutTree(layoutSize());
        tree_->clearLayoutRequest();
    }

    if (resizeBurstFrames_ > 0) {
        resizeBurstFrames_--;
        needsRedraw_ = true;
    }

    if (needsRedraw_ || (tree_ && tree_->hasDirtySubtree())) {
        renderFrame();
        return true;
    }
    // rAF 本帧有回调执行或仍待触发 → 保持帧节奏（调用方勿休眠）
    if (rafRan || jsCtx_.hasPendingAnimationFrame()) return true;
    return false;
}

bool KwikRuntime::needsFrame() const {
    if (!alive_->load(std::memory_order_acquire)) return false;
    RuntimeScope scope(runtimeServices(), this);    // expr 队列按本运行时桶查询
    return needsRedraw_ || (tree_ && tree_->hasDirtySubtree()) || jsCtx_.hasPendingAnimationFrame()
           || exprHasPendingUpdates();
}

std::int64_t KwikRuntime::nextWakeupMs() const {
    if (!alive_->load(std::memory_order_acquire)) return -1;
    RuntimeScope scope(runtimeServices(), this);    // expr/CoreTimer 归属按本运行时
    const auto now = std::chrono::steady_clock::now();
    std::int64_t best = -1;
    auto take = [&best](std::int64_t d) {
        if (d >= 0 && (best < 0 || d < best)) best = d;
    };

    // HMR：pollHotReload 内部按 300ms 节流；空闲阻塞后必须靠该截止时间
    // 重新检查文件，否则热重载在无输入时永不触发
    if (config_.enableHotReload) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastFileCheck_).count();
        take(elapsed >= 300 ? 0 : 300 - elapsed);
    }

    if (errorPageMode_) {
        if (pendingResizeW_ > 0 || needsRedraw_) take(0);
        return best;
    }

    if (needsRedraw_ || jsCtx_.isRenderNeeded() || jsCtx_.hasPendingAnimationFrame() ||
        exprHasPendingUpdates() || pendingResizeW_ > 0 || resizeBurstFrames_ > 0 ||
        (tree_ && (tree_->hasDirtySubtree() || tree_->hasLayoutRequest()))) {
        take(0);
    }
    take(eventRouter_.nextDelayMs());
    take(CoreTimer::nextDelayMs());
    const double nowSec = std::chrono::duration<double>(now.time_since_epoch()).count();
    take(animations_.nextDelayMs(nowSec));
    // Channel 截止查询需拷贝定时器队列，仅在尚无 0 截止时执行
    if (best != 0) take(Channel::nextTimerDelayMs());
    return best;
}

// ============================================================================
// rebuildTree — State 变更后重建树
// ============================================================================
void KwikRuntime::rebuildTree() {
    const auto jsStart = std::chrono::steady_clock::now();
    jsCtx_.expandRootView();
    const auto jsEnd = std::chrono::steady_clock::now();

    // ── 增量 reconcile：旧树传入，类型一致的原位更新，不一致的自动析构 ──
    tree_ = ElementParser::reconcile(jsCtx_.getPtr(), jsCtx_.getRootView(),
                                     std::move(tree_)    // 旧树所有权转移
    );
    jsCtx_.releaseExpandedRoot();    // 静态描述符解析后释放
    const auto reconcileEnd = std::chrono::steady_clock::now();
    renderThread_.recordJsRenderMs(elapsedMs(jsStart, jsEnd));
    renderThread_.recordReconcileMs(elapsedMs(jsEnd, reconcileEnd));

    // P1b 精准标脏：不再全树 markAllMeasureDirty/markAllDirty——reconcile 的
    // 各 props 应用路径已按值 diff 逐节点 markDirty + requestLayout（含结构
    // 变化的父级标脏），测量/布局沿 subtreeMeasure_/needsMeasure_ 冒泡增量
    // 收敛。relayoutTree 保留（根干净时 measure 首行短路、layout 无位移即
    // 跳过，成本 O(1)+O(根直接子)）；改动面与伤害带随之从全屏缩到变更区。
    // 全量兜底仅剩两处显式全量场景：themeChanged（element_parser 内已标）
    // 与错误页/HMR 重建路径。
    if (tree_) {
        relayoutTree(layoutSize());
        if (tree_) tree_->clearLayoutRequest();    // 防标志残留导致重复 relayout
        dumpTreeIfRequested();                     // 树重建后补一次布局 dump
    }

    layers_.setBase(tree_.get());            // base 跟随 reconcile 后的新树
    if (tree_) tree_->setTreeService(View::kSvcLayerStack, &layers_);
    if (tree_) tree_->setTreeService(View::kSvcAnimEngine, &animations_);      // 新根重接线
    if (tree_) tree_->setTreeService(View::kSvcRenderBackend, renderThread_.backend());
    if (tree_) tree_->setTreeService(View::kSvcClipboard, clipSvc_.get());
    if (tree_) tree_->setTreeService(View::kSvcSelection, selectionSvc_.get());
    if (tree_) tree_->setTreeService(View::kSvcInputSession, &inputSession_);
    if (tree_) tree_->setTreeService(View::kSvcEventRouter, &eventRouter_);
    if (tree_) tree_->notifyTreeServicesReady();    // reconnect 后补激活初始 active 图层
    // 焦点/指针跨展开保留：State 驱动的 reconcile 复用聚焦节点（原位更新），
    // reset 后按活性恢复——打字触发的连续重渲染不再丢焦点（键入即断）。
    // 走软复位：拖拽中的指针按压/pan 状态必须跨帧存活，整表 reset 会让
    // Slider 等拖动控件每帧只吃到一个 PanMove（"拖一下就停"）。
    EventTarget *prevFocus = eventRouter_.focusManager().focused();
    eventRouter_.resetForTreeRebuild(&layers_);
    if (prevFocus) eventRouter_.focusManager().restoreFocus(prevFocus);
    jsCtx_.clearRenderFlag();
    jsCtx_.setUserPointer(tree_.get());
    // P1b：结构变化才标记（GPU 缓存重置 + 全屏重绘）；纯 props 更新轮次
    // 走增量伤害带（各节点 markDirty 已上报自身区域）
    treeStructureChanged_ = ElementParser::lastReconcileStructural();
    // 生命周期: reconcile 新建节点挂载通知（复用节点无 pending 标记，不重触发）
    if (tree_) ElementParser::firePendingMounts(tree_.get());
}

std::string KwikRuntime::dumpTreeText(const std::string &rootId) const {
    if (!tree_) return {};
    return tree_->dumpTreeText(rootId);
}

// ============================================================================
// dumpTreeIfRequested — KWIK_DUMP_TREE 启动/环境变量布局 dump 出口
//
// 取值：1/true/on/yes/all = 整树；其他非空值 = 子树 id（如 KWIK_DUMP_TREE=root）。
// 0/false/off/no/empty = 关闭。首屏 init 布局完成后、以及 HMR rebuildTree 布局
// 后各输出一次（stdout，格式与 JS dumpTree 同源，含 frame 与属性表）。
// ============================================================================
void KwikRuntime::dumpTreeIfRequested() {
    if (!tree_) return;
    const char *raw = std::getenv("KWIK_DUMP_TREE");
    if (!raw || !*raw) return;
    std::string mode(raw);
    std::string lower;
    lower.reserve(mode.size());
    for (char c : mode) lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    if (lower == "0" || lower == "false" || lower == "off" || lower == "no" || lower == "none") return;
    std::string rootId;
    if (!(lower == "1" || lower == "true" || lower == "on" || lower == "yes" || lower == "all")) {
        rootId = mode;    // 非布尔值按组件 id 作为子树根
    }
    const std::string text = tree_->dumpTreeText(rootId);
    if (text.empty()) {
        Log::warn("KWIK_DUMP_TREE: 未找到组件 id='{}'，跳过布局 dump", rootId);
        return;
    }
    kwik::println("── View 树布局 dump（{}）──", rootId.empty() ? "全树" : "id=" + rootId);
    kwik::print("{}", text);
}

// ============================================================================
// buildErrorPageTree — 加载失败内置错误页（红底 + 标题 + 详情）
//
// JS 入口不可用（启动 evalFile/字节码失败、树解析失败、HMR 三失败点）时
// 以纯 C++ 静态页接管树：进程不再闪退/冻结，屏上可见错误。下一次成功
// HMR 重载将以本页为旧树经 reconcile 被 JS 树整体替换（errorPageMode_
// 由成功路径复位）。
// ============================================================================
void KwikRuntime::buildErrorPageTree(const std::string &title, const std::string &detail) {
    Size sz = layoutSize();
    auto root = std::make_unique<View>(ViewProps{});
    root->props.background = Color{0x9B, 0x1B, 0x1B, 255};    // 深红底（错误强对照）
    root->props.width = sz.width;
    root->props.height = sz.height;
    root->props.padding = EdgeInsets(24);

    TextContent tc;
    tc.text = title;
    tc.fontSize = 20.0f;
    tc.textColor = Color{255, 255, 255, 255};
    tc.wordWrap = true;
    auto titleText = std::make_unique<Text>(ViewProps{}, tc);

    TextContent dc;
    dc.text = detail;
    dc.fontSize = 13.0f;
    dc.textColor = Color{255, 170, 170, 255};
    dc.wordWrap = true;
    auto detailText = std::make_unique<Text>(ViewProps{}, dc);

    root->addChild(std::move(titleText));
    root->addChild(std::move(detailText));

    tree_ = std::move(root);
    layers_.setBase(tree_.get());    // base 指向错误页（LayerStack 单例形态切换跟进）
    tree_->setTreeService(View::kSvcLayerStack, &layers_);
    tree_->setTreeService(View::kSvcAnimEngine, &animations_);
    tree_->setTreeService(View::kSvcRenderBackend, renderThread_.backend());
    tree_->setTreeService(View::kSvcClipboard, clipSvc_.get());
    tree_->setTreeService(View::kSvcSelection, selectionSvc_.get());
    tree_->setTreeService(View::kSvcInputSession, &inputSession_);
    tree_->setTreeService(View::kSvcEventRouter, &eventRouter_);
    tree_->notifyTreeServicesReady();
    eventRouter_.setRootTarget(&layers_);
    eventRouter_.reset();
    eventRouter_.setContentTransform(renderScale(), 0.0f, 0.0f);
    needsRedraw_ = true;
}

// ============================================================================
// renderFrame — 录制并提交一帧（复合根清单路径）
// ============================================================================
void KwikRuntime::renderFrame() {
    TextRenderPipeline::Scope textScope(textPipeline_);
    auto t0 = std::chrono::steady_clock::now();
    const auto paintStart = t0;
    float S = renderScale();
    syncTextDpiScale();

    bool structural = treeStructureChanged_;
    treeStructureChanged_ = false;

    Graphics canvas;
    // 帧命令流通道已退役：绘制全部落各 View 的保留式清单，
    // 帧槽只携带复合根快照引用 + 伤害带（背压由 currentFrame 的 waitWritable 承担）
    canvas.setDirtyRectAccum(&dirtyRect_);
    canvas.beginFrame(structural);
    canvas.setRenderScale(S);    // 等价 scale(S,S) + 记录基准（清单 bounds 逻辑域换算剥离 dpi 用）

    layers_.drawAll(canvas, &dirtyRect_);    // 多图层统一绘制

    canvas.endFrame();    // 帧会话关闭 + 平衡校验

    // 键入→渲染提交延迟打点：有键入在途（戳未消费）时记录本次帧提交为
    // 链路终点。近似口径——同帧若由其他动效触发，延迟含同帧合并的误差；
    // 超过 500ms 的陈旧戳（键入被丢弃、无渲染跟随）不计
    if (std::int64_t stampNs = eventRouter_.consumeInputStampNs(); stampNs > 0) {
        auto nowNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch()).count();
        double ms = static_cast<double>(nowNs - stampNs) / 1e6;
        if (ms >= 0.0 && ms < 500.0) renderThread_.updateInputLatency(static_cast<float>(ms));
    }

    // 脏矩形处理：dirtyRect_ 已由 View::draw 中的 accumulateDirtyRect 收集完毕
    Rect dr = dirtyRect_;
    if (dr.isEmpty()) {
        Size vs = layoutSize();
        dr = Rect{0, 0, vs.width, vs.height};    // 全量脏区（逻辑空间）
    }

    // ── 复合根清单（唯一渲染路径的回放源）──
    // base 树 + 各弹层（与 drawAll 同序）。引用各 View 的不可变快照。
    std::shared_ptr<const DisplayList> rootList;
    if (auto *base = layers_.base()) {
        auto root = std::make_shared<DisplayList>();
        if (base->publishedList()) root->appendSubtree(base->publishedList());
        layers_.forEachLayer([&](View *layer) {
            if (layer->publishedList()) root->appendSubtree(layer->publishedList());
        });
        rootList = std::move(root);
    }
    renderThread_.recordPaintMs(elapsedMs(paintStart, std::chrono::steady_clock::now()));

    auto &frame = renderThread_.commandQueue().currentFrame();
    frame.frameId = ++frameId_;
    frame.dirtyRect = {dr.x * S, dr.y * S, dr.width * S, dr.height * S};
    frame.dirtyRectLogical = dr;    // 清单 bounds 同为逻辑坐标（回放剔除用）
    frame.structuralChange = structural;
    // resize 与内容同帧：handleResize 挂起的尺寸在此装配（重建+回放+present
    // 一次完成）；无挂起时清残留，防槽位复用误触发重建
    frame.needsResize = pendingResizeW_ > 0;
    if (frame.needsResize) {
        frame.resizeWidth = pendingResizeW_;
        frame.resizeHeight = pendingResizeH_;
        pendingResizeW_ = pendingResizeH_ = 0;
    }
    frame.displayList = std::move(rootList);    // 槽位复用：先清残留再装配

    const bool submitted = renderThread_.commandQueue().submit();
    if (submitted) renderThread_.updateQueueDepth(renderThread_.commandQueue().depth());

    // 宿主数据写入→帧提交延迟：覆盖 HostState / setProp / Native Source 通知；
    // 陈旧戳（无对应渲染/超过 500ms）丢弃，与键入延迟同口径
    if (std::int64_t stampNs = takeDataStampNs(); stampNs > 0) {
        const double ms = static_cast<double>(steadyNowNs() - stampNs) / 1e6;
        if (ms >= 0.0 && ms < 500.0) renderThread_.updateDataLatency(static_cast<float>(ms));
    }

    if (frameId_ == 1) {
        Log::info("[startup] first_frame_cpu = {} ms",
                  std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
    }

    dirtyRect_ = {};    // 清零，准备下一帧
    needsRedraw_ = false;
}

// ============================================================================
// relayoutTree — measure 循环 + layout (共用)
// ============================================================================
void KwikRuntime::relayoutTree(Size sz) {
    TextRenderPipeline::Scope textScope(textPipeline_);
    const auto layoutStart = std::chrono::steady_clock::now();
    View::setMeasurePhase(false);    // 内容测量阶段 (content 槽)
    tree_->measure(Constraints::loose(sz));
    View::setMeasurePhase(true);    // 布局阶段 (layout 槽 + 就地清测量脏)
    tree_->layout(Rect(0, 0, sz.width, sz.height));
    View::setMeasurePhase(false);
    if (tree_) tree_->clearMeasureFlagsSelf();    // 根节点自身标记在布局阶段不重测，这里清零
    renderThread_.recordLayoutMs(elapsedMs(layoutStart, std::chrono::steady_clock::now()));
}

// ============================================================================
// handleResize — 窗口大小变化处理
// ============================================================================
void KwikRuntime::handleResize(int width, int height) {
    TextRenderPipeline::Scope textScope(textPipeline_);
    // resize 尺寸挂到 pending，由下一次 renderFrame 装配进同一内容帧：
    // 渲染线程单帧内完成 重建 swapchain → 回放 → present，不产生
    // "只重建不呈现"的黑屏空窗
    pendingResizeW_ = width;
    pendingResizeH_ = height;

    treeStructureChanged_ = true;

    TextRenderPipeline::instance().setDpiScale(renderScale());
    if (tree_) tree_->markAllMeasureDirty();

    relayoutTree(layoutSize());
    if (tree_) {
        tree_->markAllDirty();            // 全树脏标记：全量重编清单
    }

    // G7：resize 是纯重排（树未重建），不再 reset 事件路由——原实现逐
    // WM_SIZE 清空 FocusManager/PointerTracker/GestureRecognizer，任何
    // 窗口缩放（含最大化/拖角）即失焦、IME 断。setContentTransform 保留
    eventRouter_.setContentTransform(renderScale(), 0.0f, 0.0f);

    needsRedraw_ = true;
    resizeBurstFrames_ = 10;

    // Wayland 等无模态循环平台：只挂 pending/脏标记，主循环本批 configure
    // 处理完后的 tick 会合并渲染最新尺寸；逐条同步渲染会让事件队列积压，
    // 表现为边缘拖动缩放"发钝"（Win32 模态循环必须同步，默认仍走下面）
    if (!window_.NeedsSyncResizeRender()) return;

    // WM_SIZE 风暴节流：距上次完整帧 <10ms 只保留挂起状态（布局/脏标记已是
    // 最新，pending 待下次 renderFrame 装配），跳过编码+提交——中间尺寸帧
    // 是无效功（下一帧即被覆盖）。松手模态循环结束，主循环 tick 见
    // needsRedraw_ 自动补最终精确帧，无丢帧窗口
    auto now = std::chrono::steady_clock::now();
    if (now - lastResizeRender_ < std::chrono::milliseconds(10)) return;
    lastResizeRender_ = now;

    // 同步驱动完整帧：WM_SIZE 在移动/缩放模态循环内照常分发（模态循环只
    // 吞主循环 tick），这里直接渲染即可让拖动全程有画面——无需定时器泵帧
    renderFrame();
}

// ============================================================================
// onSurfaceLost / onSurfaceReady — 移动端 surface 生命周期（运行时保活）
//
// Android TERM_WINDOW / 鸿蒙 surfaceDestroyed 只表示图形 surface 被系统
// 回收（切后台/挂起），Activity/页面与运行时仍在。与桌面 WindowClose 的
// 语义分离：这里不退出运行时，只挂起渲染；回前台用新原生窗口重建
// VkSurface + swapchain，UI 状态/JS 状态/字形图集全部保留。
// ============================================================================
void KwikRuntime::onSurfaceLost() {
    if (!alive_->load(std::memory_order_acquire)) return;
    window_.HideKeyboard();          // 面板随 surface 一起收走，防悬留
    renderThread_.suspendSurface();    // 渲染线程异步释放 surface 资源并丢帧
    Log::info("[surface] 失效 → 运行时保活，挂起渲染");
}

void KwikRuntime::onSurfaceReady(int width, int height) {
    if (!alive_->load(std::memory_order_acquire)) return;
    TextRenderPipeline::Scope textScope(textPipeline_);
    RuntimeScope scope(runtimeServices(), this);
    renderThread_.rebindSurface(window_.GetNativeHandle(), width, height);
    if (width > 0 && height > 0) {
        handleResize(width, height);    // 视口/排版跟随新 surface 尺寸
    } else if (tree_) {
        tree_->markAllMeasureDirty();
        tree_->markAllDirty();
    }
    needsRedraw_ = true;
    Log::info("[surface] 就绪 {}x{} → 重建 surface/swapchain，恢复渲染", width, height);
}

// ============================================================================
// 热重载 — Debug 模式 JS 文件轮询
// ============================================================================
void KwikRuntime::pollHotReload() {
    if (!config_.enableHotReload) return;
    TextRenderPipeline::Scope textScope(textPipeline_);
    // 每 300ms 检查一次
    auto now = std::chrono::steady_clock::now();
    if (now - lastFileCheck_ < std::chrono::milliseconds(300)) return;
    lastFileCheck_ = now;

    for (const auto &path : jsCtx_.loadedModuleFiles()) {
        std::error_code ec;
        auto mtime = kwik::fs::last_write_time(path, ec);
        if (ec) continue;
        const auto mtimeKey = static_cast<std::int64_t>(mtime.time_since_epoch().count());

        auto it = fileWatchCache_.find(path);
        if (it != fileWatchCache_.end() && it->second != mtimeKey) {
            it->second = mtimeKey;
            onHotReloadTriggered(path);
            return;    // 一次只处理一个变更
        }
        fileWatchCache_[path] = mtimeKey;
    }
}

// ══════════════════════════════════════════════════════════════
// onHotReloadTriggered — 检测到 JS 文件变更时的热重载处理
// ══════════════════════════════════════════════════════════════
void KwikRuntime::onHotReloadTriggered(const std::string &path) {
    if (!alive_->load(std::memory_order_acquire)) return;
    TextRenderPipeline::Scope textScope(textPipeline_);
    RuntimeScope runtimeScope(runtimeServices(), this);
    Log::info("[HMR] 文件变更: {} — 重新加载 UI", path);

    // ── 前置：排空跨线程任务队列 ──
    // 在途 responder 捕获旧 ctx 裸指针，dataToJS 在任务体首行求值——ctx
    // 销毁后执行即悬垂解引用。此刻 ctx 仍存活，就地执行即安全
    if (taskQueue_) taskQueue_->flush();

    // ── 清理旧 JS 引擎的外部引用 ──
    // 按契约顺序停动画/清图层/销毁树（见 teardownJsBoundRuntime 注释）
    teardownJsBoundRuntime();

    // 关闭 Channel（内部持 JS context 指针，须在 JS_FreeContext 前 shutdown）
    Channel::shutdown(jsCtx_.getPtr());

    // ── 重建 JS 引擎（销毁旧 context+runtime，绕开 JSRuntime 级模块缓存）──
    jsCtx_.reload();

    // 重新初始化 Channel（新 context 需要新的 Channel 实例）
    Channel::init(jsCtx_.getPtr(), makeTaskDispatch(), taskQueue_);

    // 数据源查询面提前接线：新 JS 模块顶层即可读 getSourceSnapshot
    sources_.setDispatch(makeTaskDispatch());

    // 重新注册 kwikui C 模块（新 context）。失败点改渲染错误页降级
    // 存活（此前 return：tree_ 已在 reload 前销毁，tick 空转画面冻结）
    auto hmrDegrade = [&](const std::string &title, const std::string &detail) {
        errorPageMode_ = true;
        buildErrorPageTree(title, detail);
        relayoutTree(layoutSize());
        needsRedraw_ = true;
    };
    if (!register_kwikui_module(jsCtx_)) {
        Log::error("[HMR] kwikui 模块注册失败");
        hmrDegrade("热重载失败（模块注册）", config_.jsPath);
        return;
    }

    // 重新加载 JS 入口文件
    if (!jsCtx_.evalFile(config_.jsPath.c_str())) {
        Log::error("[HMR] JS 重载失败");
        hmrDegrade("热重载失败（JS 编译/执行）", config_.jsPath);
        return;
    }

    // 绑定注册表/窗口/帧统计/剪贴板/数据源由 RuntimeScope 持续路由到本运行时

    // 解析 View 树（旧树已销毁，用 parse 而非 reconcile）
    tree_ = ElementParser::parse(jsCtx_.getPtr(), jsCtx_.getRootView());
    jsCtx_.releaseExpandedRoot();    // 静态描述符解析后释放
    if (!tree_) {
        Log::error("[HMR] UI 解析失败");
        hmrDegrade("热重载失败（UI 树构建）", config_.jsPath);
        return;
    }
    errorPageMode_ = false;    // 重载成功退出错误页降级（旧错误页树被 parse 整体替换）

    jsCtx_.setUserPointer(tree_.get());

    layers_.setBase(tree_.get());    // base 指向新树
    tree_->setTreeService(View::kSvcLayerStack, &layers_);
    tree_->setTreeService(View::kSvcAnimEngine, &animations_);
    tree_->setTreeService(View::kSvcRenderBackend, renderThread_.backend());    // 新根重接线服务槽
    tree_->setTreeService(View::kSvcClipboard, clipSvc_.get());
    tree_->setTreeService(View::kSvcSelection, selectionSvc_.get());
    tree_->setTreeService(View::kSvcInputSession, &inputSession_);
    tree_->setTreeService(View::kSvcEventRouter, &eventRouter_);
    tree_->notifyTreeServicesReady();
    eventRouter_.setRootTarget(&layers_);
    eventRouter_.reset();

    relayoutTree(layoutSize());    // 重新布局

    // 生命周期: 新树全量挂载通知（HMR 重建 = 全部节点视为新建）
    ElementParser::firePendingMounts(tree_.get());

    // 刷新文件时间戳缓存
    fileWatchCache_.clear();
    for (const auto &p : jsCtx_.loadedModuleFiles()) {
        std::error_code ec;
        auto mtime = kwik::fs::last_write_time(p, ec);
        fileWatchCache_[p] = static_cast<std::int64_t>(mtime.time_since_epoch().count());
    }

    // 强制全屏重绘
    needsRedraw_ = true;
    renderFrame();
}

// ============================================================================
// 辅助
// ============================================================================
void KwikRuntime::syncTextDpiScale() {
    TextRenderPipeline::Scope textScope(textPipeline_);
    auto &pipe = TextRenderPipeline::instance();
    float s = renderScale();
    if (pipe.dpiScale() == s) return;    // 一致则零开销退出
    pipe.setDpiScale(s);                 // epoch++ + atlas 失效
    if (tree_) {
        tree_->markAllMeasureDirty();
        tree_->markAllDirty();
    }
    treeStructureChanged_ = true;
    needsRedraw_ = true;
}

float KwikRuntime::renderScale() {
    // [测试专用] golden image：固定渲染比例优先于平台密度（跨机基线可比）
    if (const char *forced = std::getenv("KWIK_FORCE_SCALE")) {
        float s = std::strtof(forced, nullptr);
        if (s > 0.0f) return s;
    }
    // 显示系数 S = 物理 ÷ 逻辑：移动/嵌入按 density（Android density/160、
    // 鸿蒙 dpi/160、Wayland wl_output scale、DRM 1:1）；Windows 桌面按屏占比
    // （整屏 ÷ 基准屏）——两条策略都由 GetDpiScale 给出，GetSize 返回逻辑
    // 尺寸，渲染 ×S 落物理 buffer，此处不区分平台
    return window_.GetDpiScale();
}

void KwikRuntime::applyInsets(const WindowInsets &in) {
    if (!alive_->load(std::memory_order_acquire)) return;
    TextRenderPipeline::Scope textScope(textPipeline_);
    RuntimeScope scope(runtimeServices(), this);
    if (insets_ == in) return;
    insets_ = in;
    if (!tree_) return;
    // 视口高度变了：文字换行/滚动边界/底部锚定全部重算；surface 不重建，
    // 键盘遮挡区在布局视口之外（被键盘覆盖，无需重绘）
    tree_->markAllMeasureDirty();
    relayoutTree(layoutSize());
    tree_->markAllDirty();
    needsRedraw_ = true;
}

Size KwikRuntime::layoutSize() {
    // 布局空间=设计稿坐标系（px=设计稿像素）。客户区逻辑尺寸由平台窗口
    // 出口 GetSize（物理 ÷ 屏固有系数 S₀）动态跟随窗口：resize → 逻辑
    // 尺寸伸缩 → 树真正重排（响应式核心）。旧实现取 Create 冻结的
    // designWidth_，resize 后布局/事件载荷恒为初始值 → 内容锚定旧尺寸不跟窗
    int dw, dh;
    window_.GetSize(&dw, &dh);
    // 移动端：键盘遮挡高度从布局视口扣除（surface 保持全屏，底部输入区
    // 随键盘抬起）；安全区四边不扣——内容可画到状态栏/手势条下，
    // 交互控件由 JS 经 getSafeArea() 自行让位
    float usableH = std::max(0.0f, static_cast<float>(dh) - std::max(0.0f, insets_.keyboard));
    return Size{static_cast<float>(dw), usableH};
}

void KwikRuntime::preloadImageTextures(View *view) {
    if (!view) return;
    if (auto *img = dynamic_cast<Image *>(view)) {
        if (img->isLoaded() && !img->pixelsEmpty()) { img->uploadTexture(); }
    }
    for (auto &child : view->children) { preloadImageTextures(child.get()); }
}
