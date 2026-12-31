// ============================================================================
// 模块实现: kwik.app
// Application 进程级骨架（S2 终态）：运行时集合 + 逐树主循环。
// 树相关流程全部在 KwikRuntime（kwik_runtime.cpp）。
// ============================================================================
#if !defined(_WIN32)
#include <poll.h>
#include <cerrno>
#endif

#include "kwik/app/application.h"

#include "kwik/platform/window.h"
#include "kwik/event/event.h"
#include "kwik/core/log.h"
#include "kwik/core/scheduler.h"
#include "kwik/core/timer.h"
#include "kwik/app/crash_reporter.h"

#include "kwik/std_umbrella.h"

// ============================================================================
// 构造 / 析构
// ============================================================================
Application::~Application() {
    // 拆卸序契约（0xC000041D 抽发根修）：先摘窗口回调，再清运行时——
    // 窗口实体可能在 Application 之后才析构（demo 以 keepAlive/栈对象持窗
    // 跨 app 析构），DestroyWindow 期间 Windows 会同步回调 WndProc（焦点
    // shift 的 WM_ACTIVATE / WM_CLOSE），届时再进回调即打悬空的
    // rtPtr/Application（jsContext()/quitIfAllClosed() 全 dangling——
    // 对应 JSRuntime 已随 QuickJSContext 释放，resetWatchdog 写已释放块）。
    // 摘回调后空 std::function 直呼也不得崩（win32 侧各调用点判空同批补齐）
    for (auto &rt : runtimes_) {
        rt->window().SetRawEventCallback(nullptr);
        rt->window().SetModalLoopPump(nullptr);
        rt->window().SetImeTextCallback(nullptr);
        rt->window().SetInsetsCallback(nullptr);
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

    // ① 进程级服务先行：Scheduler 须在运行时 init 前绑定真实线程池/主线程
    //    队列（init 内 Channel/协程路径可能调用 postMain/thread_pool；提前
    //    就绪避免落入 getter 的惰性兜底队列）。OSK 注入已随会话中介批次改走
    //    各树 kSvcEventRouter 槽，全局注入器退役。
    Scheduler::init(threadPool_, mainThreadTaskQueue_);

    // ② 初始化全部运行时（渲染线程/JS/树/布局/Channel——见 KwikRuntime::init）
    for (auto &rt : runtimes_) {
        if (!rt->init()) return -1;
    }

    running_ = true;

    // ③ 各运行时窗口的事件回调：生命周期事件特殊处理，其余进本树路由
    for (auto &rt : runtimes_) {
        KwikRuntime *rtPtr = rt.get();
        // 系统返回未被树消费 → 平台默认返回（Android 关 Activity 回桌面；
        // 其余平台等价点关闭按钮，走各自 CloseWindow 生命周期）
        rtPtr->eventRouter().setBackUnconsumedHandler([rtPtr]() { rtPtr->window().CloseWindow(); });
        rt->window().SetRawEventCallback([this, rtPtr](const RawEvent &rawEvent) {
            if (rawEvent.device == RawEvent::Device::Window) {
                if (rawEvent.action == RawEvent::Action::WindowClose) {
                    // 置标志（重活由 ~KwikRuntime 按契约顺序执行，不在
                    // WndProc 内同步 join 渲染线程——防消息泵阻塞）
                    rtPtr->requestClose();
                    quitIfAllClosed();
                    return;
                }
                if (rawEvent.action == RawEvent::Action::WindowSurfaceLost) {
                    // 切后台/挂起：surface 没了但窗口还活着——运行时保活，
                    // 只挂起渲染（移动端 Android/鸿蒙；桌面不产生该事件）
                    rtPtr->onSurfaceLost();
                    return;
                }
                if (rawEvent.action == RawEvent::Action::WindowSurfaceReady) {
                    // 回前台/新 surface：重建 VkSurface+swapchain，恢复渲染
                    rtPtr->onSurfaceReady(rawEvent.width, rawEvent.height);
                    return;
                }
                if (rawEvent.action == RawEvent::Action::WindowResize && rawEvent.width > 0 &&
                    rawEvent.height > 0) {
                    rtPtr->onWindowResize(rawEvent.width, rawEvent.height);
                    return;
                }
            }
            // 其余事件走统一管线（本树路由；运行时作用域 + 看门狗在内部绑定）
            rtPtr->dispatchRawEvent(rawEvent);
        });
    }

    // ── 主循环 ──
    auto startTime = std::chrono::high_resolution_clock::now();
    int frameCount = 0;       // FPS 统计窗口计数（每 2s 清零）
    int totalFrames = 0;      // 单调总帧数（冒烟退出判定专用，勿随 FPS 清零）
    bool forceFrame = true;   // 上一轮渲染过 → 下一轮 poll 超时 0（不阻塞）
    Log::info("渲染循环已启动（{} 个运行时）", runtimes_.size());

    // 模态循环泵接线：win32 拖动/缩放进系统模态循环吞主循环，平台侧
    // 以 ~16ms 定时器回调本泵驱动完整 tick（幂等，静止帧不渲染）
    for (auto &rt : runtimes_) {
        auto *rtRaw = rt.get();
        rt->window().SetModalLoopPump([rtRaw]() {
            if (rtRaw->closeRequested()) return;
            CoreTimer::tickFor(nullptr);    // 模态循环吞主循环：补驱动进程级宿主定时器
            (void)rtRaw->tick(true);
        });
    }

    while (running_) {
        reapClosedRuntimes();
        if (!running_) break;
        // ── ① 事件泵 ──
        // POSIX：把所有窗口 fd 与跨线程唤醒 fd 一起 poll，空闲时无限期阻塞；
        // 超时取最近定时器/动画/HMR 截止（nextWakeupMs）。Windows 消息循环
        // 无统一 fd，保持 PeekMessage + 4ms 轮询。
#if defined(_WIN32)
        for (auto &rt : runtimes_) { rt->window().PollEvents(); }
        if (!forceFrame) {
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
#else
        std::vector<pollfd> fds;
        std::vector<PlatformWindow *> fdWindows;    // 与 fds 一一对应（唤醒 fd 项为 nullptr）
        fds.reserve(runtimes_.size() + 1);
        bool anyFdWindow = false;   // 存在 fd 型窗口（Wayland）才允许 idle 无限阻塞
        bool allReadHeld = true;    // 全部窗口持 Wayland 读权才允许无限阻塞
        for (auto &rt : runtimes_) {
            bool readHeld = false;
            const int fd = rt->window().BeginBlockingPoll(&readHeld);
            if (fd >= 0) {
                anyFdWindow = true;
                fds.push_back({fd, POLLIN, 0});
                fdWindows.push_back(&rt->window());
                if (!readHeld) allReadHeld = false;
            }
        }
        const int wakeFd = mainThreadTaskQueue_.wakeup().fd();
        if (wakeFd >= 0) fds.push_back({wakeFd, POLLIN, 0});

        if (fds.empty()) {
            // 平台未提供 poll fd：退回轮询（保持既有行为）
            for (auto &rt : runtimes_) { rt->window().PollEvents(); }
            if (!forceFrame) {
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
            }
        } else {
            int timeout = forceFrame ? 0 : -1;
            if (!forceFrame) {
                auto consider = [&timeout](std::int64_t d) {
                    if (d < 0 || timeout == 0) return;
                    if (d == 0) {
                        timeout = 0;
                        return;
                    }
                    const auto clamped = std::min<std::int64_t>(d, std::numeric_limits<int>::max());
                    if (timeout < 0 || clamped < timeout) timeout = static_cast<int>(clamped);
                };
                for (auto &rt : runtimes_) consider(rt->nextWakeupMs());
                consider(CoreTimer::nextDelayMsFor(nullptr));    // 进程级宿主定时器截止
            }
            // ① 有窗口未持读权：渲染线程（Vulkan WSI）正在读同一连接，读到
            //    的主队列事件可能滞留而 fd 不再可读——本次不得无限阻塞
            // ② 冒烟模式按帧计数退出：空闲阻塞会让 totalFrames 停滞，封顶 4ms
            // 无 fd 窗口平台（Android glue：输入/命令在自有 looper，fd 不入
            // 本 poll 集）idle 帧同样钳 4ms 轮询——否则 poll(wakeFd) 无限
            // 阻塞，glue 输入永不消费（MotionEvent 不 finish → ANR + 画面
            // 停摆，实测 FPS 0.4）
            if ((timeout < 0 || timeout > 4) &&
                (!anyFdWindow || !allReadHeld || smokeMaxFrames_ > 0))
                timeout = 4;
            const int n = ::poll(fds.data(), static_cast<nfds_t>(fds.size()), timeout);
            if (n < 0 && errno != EINTR) {
                Log::warn("主循环 poll 失败: errno={}", errno);
            }
            // 持读权窗口收尾（read_events / cancel_read）；POLLERR/HUP =
            // 合成器断开——阻塞 poll 会退化成立即返回的空转，记日志退出
            bool connLost = false;
            for (std::size_t i = 0; i < fdWindows.size(); ++i) {
                const short rev = fds[i].revents;
                fdWindows[i]->FinishBlockingPoll((rev & (POLLIN | POLLERR | POLLHUP)) != 0);
                if (rev & (POLLERR | POLLHUP)) connLost = true;
            }
            if (connLost) {
                // Wayland 与 X11 共用 fd poll 路径：任一连接断开（POLLERR/HUP）退出
                Log::error("窗口连接断开（POLLERR/HUP），退出主循环");
                running_ = false;
            }
            // eventfd 计数读空（否则会持续 POLLIN 空转）
            mainThreadTaskQueue_.wakeup().drain();
            // 事件可能落在任一个窗口：逐窗口非阻塞泵一次（分发 + flush + resize 交付）
            for (auto &rt : runtimes_) { rt->window().PollEvents(); }
        }
#endif
        // 事件泵期间可能收了关闭事件并置 closeRequested：在主循环安全点
        // 移除/停止已关闭运行时（之后不再 poll/tick，避免悬垂回调与空转）
        reapClosedRuntimes();
        if (!running_) break;
        for (auto &rt : runtimes_) {
            if (rt->closeRequested()) continue;
            rt->pollEvents();    // 事件派发（内部绑定本运行时作用域/文本域）
        }

        // 消费跨线程任务（协程恢复、respond 回调；进程级）。KwikRuntime 投递的
        // 任务体内部各自绑定所属窗口文本域/运行时作用域，这里无需也不能指定单窗口域
        mainThreadTaskQueue_.flush();
        if (!running_) break;
        reapClosedRuntimes();    // 任务体内请求关闭的运行时在本轮消费前移除
        if (!running_) break;

        // 进程级宿主定时器（作用域外创建，归属 nullptr）：每帧只驱动一次
        CoreTimer::tickFor(nullptr);

        // 逐树一帧（Channel flush → 微任务 → 定时器 → 动画 → 布局 → 渲染）
        bool anyRendered = false;
        for (auto &rt : runtimes_) {
            if (rt->closeRequested()) continue;
            if (rt->tick(true)) anyRendered = true;
        }
        forceFrame = anyRendered;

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
    if (runtimes_.empty()) {
        running_ = false;
        return;
    }
    for (auto &rt : runtimes_) {
        if (!rt->closeRequested()) return;
    }
    running_ = false;
}

void Application::reapClosedRuntimes() {
    for (auto it = runtimes_.begin(); it != runtimes_.end();) {
        if (!(*it)->closeRequested()) {
            ++it;
            continue;
        }
        KwikRuntime &rt = **it;
        rt.window().SetRawEventCallback(nullptr);
        rt.window().SetModalLoopPump(nullptr);
        rt.window().SetImeTextCallback(nullptr);
        rt.window().SetInsetsCallback(nullptr);
        rt.teardown();    // 幂等：停渲染线程/清 JS 树/清本树定时器/摘上下文回调
        it = runtimes_.erase(it);
    }
    if (runtimes_.empty()) running_ = false;
}
