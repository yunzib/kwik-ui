// ============================================================================
// 模块实现: kwik.app
// Application 进程级骨架（S2 终态）：运行时集合 + 逐树主循环。
// 树相关流程全部在 KwikRuntime（kwik_runtime.cpp）。
// ============================================================================
module;

module kwik.app;

import kwik.platform.window;
import kwik.event;
import kwik.core.log;
import kwik.core.scheduler;
import kwik.core.timer;
import kwik.app.crash_reporter;

import std;

// ============================================================================
// 构造 / 析构
// ============================================================================
Application::~Application() {
    // 拆卸序契约（0xC000041D 抽发根修）：先摘窗口回调，再清运行时——
    // 窗口实体可能在 Application 之后才析构（demo 以 keepAlive/栈对象持窗
    // 跨 app 析构），DestroyWindow 期间 Windows 会同步回调 WndProc（焦点
    // shift 的 WM_ACTIVATE / WM_CLOSE），届时再进回调即打悬空的
    // rtPtr/Application（jsContext()/quitIfAllClosed() 全 dangling——
    // QuickJSRuntime singleton 已随最后一个 ctx 释放，resetWatchdog 写
    // 已释放块）。摘回调后空 std::function 直呼也不得崩（win32 侧各
    // 调用点判空同批补齐）
    for (auto &rt : runtimes_) {
        rt->window().SetRawEventCallback(nullptr);
        rt->window().SetModalLoopPump(nullptr);
    }
    // 各运行时 teardown（渲染线程停 → 动画/图层清理 → Channel 关闭 → 纹理销毁）
    // 由 ~KwikRuntime 按序执行；CoreTimer 全局清场在树销毁后补一次（进程退出）
    runtimes_.clear();
    CoreTimer::stopAll();
}

// ============================================================================
// createRuntime — 创建运行时（窗口 + 一棵 UI 树的全部运行状态）
// ============================================================================
KwikRuntime &Application::createRuntime(PlatformWindow &window, const RunConfig &config) {
    // RunConfig → KwikRuntime::Config
    KwikRuntime::Config rc;
    rc.jsPath = config.jsPath;
    rc.enableHotReload = config.enableHotReload;
    rc.fontDirs = config.fontDirs;
    rc.width = config.width;
    rc.height = config.height;
    rc.backend = config.backend;
    rc.enable3D = config.enable3D;
    auto rt = std::make_unique<KwikRuntime>(window, rc);
    rt->setTaskQueue(&mainThreadTaskQueue_);
    runtimes_.push_back(std::move(rt));
    return *runtimes_.back();
}

// ============================================================================
// run — 主循环（进程级骨架；树内一帧处理在 KwikRuntime::tick）
// ============================================================================
int Application::run() {
    if (runtimes_.empty()) { Log::error("run(): 未创建任何运行时（先 createRuntime）"); return -1; }

    // ⓪ 进程级崩溃报告：未处理异常 → minidump 落盘（幂等；受控自检见
    //    KWIK_CRASH_TEST 环境变量说明）
    install_crash_reporter();

    // ① 初始化全部运行时（渲染线程/JS/树/布局/Channel——见 KwikRuntime::init）
    for (auto &rt : runtimes_) {
        if (!rt->init()) return -1;
    }
    // ② 进程级服务：Scheduler（OSK 注入已随会话中介批次改走各树
    //    kSvcEventRouter 槽——KwikRuntime::init 内接线，全局注入器退役）
    Scheduler::init(threadPool_, mainThreadTaskQueue_);

    running_ = true;

    // ③ 各运行时窗口的事件回调：生命周期事件特殊处理，其余进本树路由
    for (auto &rt : runtimes_) {
        KwikRuntime *rtPtr = rt.get();
        rt->window().SetRawEventCallback([this, rtPtr](const RawEvent &rawEvent) {
            if (rawEvent.device == RawEvent::Device::Window) {
                if (rawEvent.action == RawEvent::Action::WindowClose) {
                    // 置标志（重活由 ~KwikRuntime 按契约顺序执行，不在
                    // WndProc 内同步 join 渲染线程——防消息泵阻塞）
                    rtPtr->requestClose();
                    quitIfAllClosed();
                    return;
                }
                if (rawEvent.action == RawEvent::Action::WindowResize && rawEvent.width > 0 &&
                    rawEvent.height > 0) {
                    rtPtr->onWindowResize(rawEvent.width, rawEvent.height);
                    return;
                }
            }
            // 其余事件走统一管线（本树路由）
            rtPtr->jsContext().resetExecWatchdog();    // 事件回调 JS 共享 1s 预算（防死循环冻结）
            rtPtr->eventRouter().feedRawEvent(rawEvent);
        });
    }

    // ── 主循环 ──
    auto startTime = std::chrono::high_resolution_clock::now();
    int frameCount = 0;       // FPS 统计窗口计数（每 2s 清零）
    int totalFrames = 0;      // 单调总帧数（冒烟退出判定专用，勿随 FPS 清零）
    Log::info("渲染循环已启动（{} 个运行时）", runtimes_.size());

    // 模态循环泵接线：win32 拖动/缩放进系统模态循环吞主循环，平台侧
    // 以 ~16ms 定时器回调本泵驱动完整 tick（幂等，静止帧不渲染）
    for (auto &rt : runtimes_) {
        auto *rtRaw = rt.get();
        rt->window().SetModalLoopPump([rtRaw]() { (void)rtRaw->tick(true); });
    }

    while (running_) {
        // 消息泵：泵一次即覆盖全部窗口（PeekMessage 不过滤 HWND）；
        // 逐树轮询事件（长按检测等）
        runtimes_.front()->window().PollEvents();
        for (auto &rt : runtimes_) { rt->eventRouter().poll(); }

        // 消费跨线程任务（协程恢复、respond 回调；进程级）
        mainThreadTaskQueue_.flush();

        // 逐树一帧（Channel flush → 微任务 → 定时器 → 动画 → 布局 → 渲染）
        bool anyRendered = false;
        for (auto &rt : runtimes_) {
            if (rt->tick(true)) anyRendered = true;
        }
        if (!anyRendered) {
            // ─ 全部树静止: 短暂休眠避免空转 ─
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }

        frameCount++;
        totalFrames++;

        // 冒烟模式：达到帧数上限自动退出（example.cpp 以 Log::errorCount 为退出码）
        // 用单调 totalFrames 判定：frameCount 每 2s 被 FPS 统计清零，>~120
        // 的帧数上限会永远等不到（400 帧冒烟曾因此挂住不退出）
        if (smokeMaxFrames_ > 0 && totalFrames >= smokeMaxFrames_) {
            Log::info("[smoke] reached {} frames, exiting (errors={})", totalFrames, Log::errorCount());
            running_ = false;
        }

        auto now = std::chrono::high_resolution_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - startTime).count();
        if (elapsed >= 2000) {
            float fps = frameCount * 1000.0f / elapsed;
            Log::info("FPS: {:.1f}", fps);
            frameCount = 0;
            startTime = now;
        }
    }
    return 0;
}

// ============================================================================
// quitIfAllClosed — 全部运行时请求关闭 → 退出主循环（多窗口语义）
// ============================================================================
void Application::quitIfAllClosed() {
    for (auto &rt : runtimes_) {
        if (!rt->closeRequested()) return;
    }
    running_ = false;
}
