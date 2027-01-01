module;
// GCC16 模块边界守卫：C 标准头直取 mingw-w64 纯 C 版本（include_next），
// 绕开 libstdc++ 的 C++ 包装头——否则 windows.h→stdlib.h→mm_malloc→xmmintrin
// 的文本链与 import std 的同名声明产生语言链接冲突
#define _GLIBCXX_INCLUDE_NEXT_C_HEADERS 1
// 内在函数头同因：mingw intrin.h 将 x86intrin 包进 extern "C"（文本侧 C 链接），
// 与 std 模块内 C++ 链接的同名声明冲突——预置 guard 使文本路径落空（声明仍由
// import std 提供，用户代码无感）
#define _MM_MALLOC_H_INCLUDED
#define _X86INTRIN_H_INCLUDED
#define _IMMINTRIN_H_INCLUDED
#define _XMMINTRIN_H_INCLUDED
#define _EMMINTRIN_H_INCLUDED
#define _MMINTRIN_H_INCLUDED
#define _PMMINTRIN_H_INCLUDED
#define _CPUID_H_INCLUDED


#if defined(__linux__)
#include <pthread.h>
#elif defined(_WIN32)
#include <windows.h>
#include <processthreadsapi.h>
#endif

module kwik.render.render_thread;

import kwik.core.types;
import kwik.platform.window;
import kwik.render.backend;
import kwik.render.backend_factory;    // §四：后端选择收口，渲染线程只面向抽象
import kwik.render.command_queue;
import kwik.core.log;
import kwik.core.path; // Vec2 — 三角形网格顶点
import kwik.render.command_buffer;

import std;

// ============================================================================
// RenderThread 实现
// ============================================================================

RenderThread::RenderThread(PlatformWindow &window, const RenderThreadConfig &config) :
    window_(window), config_(config) {
    // 获取原生窗口句柄（必须在主线程调用）
#if defined(KWIK_RENDER_DRM) || defined(KWIK_RENDER_FBDEV)
    // DRM / fbdev：窗口本身就是扫描输出端（KMS 翻页 / fbdev 拷贝），把窗口对象
    // 下发给渲染后端（AsDrmWindow 取 fd/PresentDmabuf；AsFbdevWindow 取 PresentPixels），
    // 没有 wl_surface/HWND
    nativeHandle_ = static_cast<void *>(&window_);
#else
    nativeHandle_ = window_.GetNativeHandle();
#endif

    // 初始化帧统计
    lastFrameTime_ = std::chrono::high_resolution_clock::now();
}

RenderThread::~RenderThread() {
    stop(true);
}

bool RenderThread::start() {
    std::thread previous;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (state_ != RenderThreadState::Stopped && state_ != RenderThreadState::Error) { return false; }
        previous = std::move(thread_);
    }

    // 上一轮线程即使已进入 Stopped/Error 也可能仍 joinable（如仅调用过
    // stop(false)）。先回收再赋值新 std::thread，否则移动赋值 joinable
    // 线程会触发 std::terminate。
    if (previous.joinable()) {
        if (previous.get_id() == std::this_thread::get_id()) {
            std::lock_guard<std::mutex> lock(stateMutex_);
            thread_ = std::move(previous);
            return false;    // 不允许从渲染线程自身回调里重启
        }
        previous.join();
    }

    std::lock_guard<std::mutex> lock(stateMutex_);
    if (state_ != RenderThreadState::Stopped && state_ != RenderThreadState::Error) { return false; }

    state_ = RenderThreadState::Starting;
    lastError_.clear();
    commandQueue_.reset();    // 清除上一轮错误/停止残留，保证重启后可继续消费帧

    try {
        thread_ = std::thread(&RenderThread::threadMain, this);
    } catch (const std::exception &e) {
        state_ = RenderThreadState::Error;
        lastError_ = e.what();
        stateCv_.notify_all();
        return false;
    }

    return true;
}

void RenderThread::stop(bool wait) {
    bool terminal = false;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        terminal = state_ == RenderThreadState::Stopped || state_ == RenderThreadState::Error;
        if (!terminal) {
            state_ = RenderThreadState::Stopping;
            stateCv_.notify_all();
        }
    }

    // 正常停止与异常退出统一停用队列，唤醒可能阻塞在 acquire() 的渲染线程
    // 以及阻塞在 currentFrame()/submit() 的 UI 线程。
    commandQueue_.wake();

    if (!thread_.joinable()) return;
    if (thread_.get_id() == std::this_thread::get_id()) return;    // 回调内自停：跳过自 join

    // 运行中且 wait=false：仅发出停止请求即返回（由析构或后续 stop/start 回收）。
    // 已处于终态时线程正在/已经收尾，无论 wait 都回收 joinable 句柄，避免析构
    // 或重启赋值触发 std::terminate。
    if (wait || terminal) { thread_.join(); }
}

CommandQueue &RenderThread::commandQueue() {
    return commandQueue_;
}

RenderThreadState RenderThread::state() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return state_;
}

bool RenderThread::waitForRunning(int timeoutMs) {
    std::unique_lock<std::mutex> lock(stateMutex_);
    // 离开 Starting 即出结果：Running 返回 true，启动失败/被停止/异常退出返回
    // false（不再白等满超时）。
    stateCv_.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                      [this] { return state_ != RenderThreadState::Starting; });
    return state_ == RenderThreadState::Running;
}

BackendType RenderThread::backendType() const {
    return config_.backendType;
}

RenderThread::FrameStats RenderThread::getFrameStats() const {
    std::lock_guard<std::mutex> lock(statsMutex_);
    FrameStats stats = frameStats_;
    stats.queueDepth = commandQueue_.depth();    // 队列深度取实时值
    return stats;
}

void RenderThread::resetFrameStats() {
    std::lock_guard<std::mutex> lock(statsMutex_);
    frameStats_ = FrameStats{};
}

namespace {
void updateEma(float &field, float sample) {
    if (!(sample >= 0.0f) || !std::isfinite(sample)) return;
    field = field == 0.0f ? sample : 0.9f * field + 0.1f * sample;
}
const char *backendTypeName(BackendType type) {
    switch (type) {
    case BackendType::Vulkan: return "Vulkan";
    case BackendType::OpenGL: return "OpenGL 3.3 Core";
    case BackendType::OpenGLES: return "OpenGL ES 3.0";
    case BackendType::Software: return "Software";
    case BackendType::Metal: return "Metal";
    default: return "unknown";
    }
}
}    // namespace

void RenderThread::suspendSurface() {
    // 先撤掉未消费的重建请求：挂起是更新状态（TERM 之后到达的 INIT 会
    // 重新置位 rebind），避免旧句柄在挂起后又被使用
    rebindSurfacePending_.store(false, std::memory_order_release);
    suspendSurfacePending_.store(true, std::memory_order_release);
    commandQueue_.interrupt();    // 唤醒 acquire 阻塞，尽快执行释放（不停止队列）
}

void RenderThread::rebindSurface(void *nativeHandle, int width, int height) {
    pendingNativeHandle_.store(nativeHandle, std::memory_order_release);
    pendingSurfaceW_.store(width, std::memory_order_release);
    pendingSurfaceH_.store(height, std::memory_order_release);
    rebindSurfacePending_.store(true, std::memory_order_release);
    commandQueue_.interrupt();
}

void RenderThread::updateInputLatency(float ms) {
    std::lock_guard<std::mutex> lock(statsMutex_);
    frameStats_.lastInputToFrameMs = ms;
}

void RenderThread::updateDataLatency(float ms) {
    std::lock_guard<std::mutex> lock(statsMutex_);
    frameStats_.lastDataToFrameMs = ms;
}

void RenderThread::recordJsRenderMs(float ms) {
    std::lock_guard<std::mutex> lock(statsMutex_);
    updateEma(frameStats_.jsRenderMs, ms);
}

void RenderThread::recordReconcileMs(float ms) {
    std::lock_guard<std::mutex> lock(statsMutex_);
    updateEma(frameStats_.reconcileMs, ms);
}

void RenderThread::recordLayoutMs(float ms) {
    std::lock_guard<std::mutex> lock(statsMutex_);
    updateEma(frameStats_.layoutMs, ms);
}

void RenderThread::recordPaintMs(float ms) {
    std::lock_guard<std::mutex> lock(statsMutex_);
    updateEma(frameStats_.paintMs, ms);
}

void RenderThread::updateQueueDepth(std::size_t depth) {
    std::lock_guard<std::mutex> lock(statsMutex_);
    frameStats_.queueDepth = depth;
    if (depth > frameStats_.maxQueueDepth) frameStats_.maxQueueDepth = depth;
}

void RenderThread::updateGcStats(std::int64_t heapBytes, std::int64_t objectCount) {
    std::lock_guard<std::mutex> lock(statsMutex_);
    frameStats_.gcHeapBytes = heapBytes;
    frameStats_.gcObjectCount = objectCount;
}

// ============================================================================
// 私有方法实现
// ============================================================================

void RenderThread::threadMain() {
// 设置线程名称（如果支持）
#ifdef __linux__
    pthread_setname_np(pthread_self(), "kwik-render-thread");
#elif defined(_WIN32)
    SetThreadDescription(GetCurrentThread(), L"kwik-render-thread");
#endif

    bool failed = false;
    std::string failure;

    try {
        // Log::debug("渲染线程主函数开始\n");
        // 初始化后端（保留 initBackend 记录的具体失败原因）
        if (!initBackend()) {
            failure = lastError_.empty() ? "Failed to initialize render backend" : lastError_;
            throw std::runtime_error(failure);
        }
        // Log::debug("渲染后端初始化成功\n");
        // 标记为运行状态
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            state_ = RenderThreadState::Running;
            stateCv_.notify_all();
        }

        // 通知启动完成
        if (config_.callbacks.onStarted) { config_.callbacks.onStarted(); }

        // 主渲染循环
        while (true) {
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                if (state_ == RenderThreadState::Stopping) break;
            }

            // ── surface 生命周期（UI 线程请求 → 渲染线程执行）──
            // 先挂起后重建：TERM/INIT 连续到达时同一轮内按序处理
            if (suspendSurfacePending_.exchange(false, std::memory_order_acq_rel)) {
                if (backend_) backend_->releaseSurface();
                surfaceAvailable_ = false;
                retryCount_ = 0;
            }
            if (rebindSurfacePending_.exchange(false, std::memory_order_acq_rel)) {
                void *handle = pendingNativeHandle_.exchange(nullptr, std::memory_order_acq_rel);
                const int w = pendingSurfaceW_.exchange(0, std::memory_order_acq_rel);
                const int h = pendingSurfaceH_.exchange(0, std::memory_order_acq_rel);
                if (backend_) {
                    nativeHandle_ = handle;
                    surfaceAvailable_ = backend_->rebindSurface(handle, w, h);
                    if (surfaceAvailable_) {
                        Log::info("[render] surface 重建完成，恢复渲染");
                    } else {
                        Log::error("[render] surface 重建失败，暂停渲染（等待下一次 INIT）");
                    }
                }
                retryCount_ = 0;
            }

            // 阻塞等待新帧；stop() 经唤醒序号 + notify 必达（不再 1ms 空转轮询）
            if (commandQueue_.acquire(true)) {
                // 帧耗时只统计渲染线程处理本帧的时间，不含队列空闲等待
                const auto frameStartTime = std::chrono::high_resolution_clock::now();
                const auto &frame = commandQueue_.pendingFrame();
                // 取帧期间到达的 surface 请求：先丢弃本帧回顶部处理，
                // 避免用已失效的原生窗口 present
                if (suspendSurfacePending_.load(std::memory_order_acquire) ||
                    rebindSurfacePending_.load(std::memory_order_acquire)) {
                    commandQueue_.releaseRead();
                    commandQueue_.releaseGPU();
                    continue;
                }
                // 无 surface（后台/挂起）：消费并丢弃帧，释放槽位——
                // 不能停在这让 UI 线程的 submit 阻塞
                if (!surfaceAvailable_) {
                    commandQueue_.releaseRead();
                    commandQueue_.releaseGPU();
                    continue;
                }
                bool ok = processCommands(frame);
                if (ok) {
                    if (retryCount_ > 0) Log::info("frame {} recovered after {} retries", frame.frameId, retryCount_);
                    retryCount_ = 0;
                    commandQueue_.releaseRead();
                    commandQueue_.releaseGPU();
                    updateFrameStats(frameStartTime);
                } else if (++retryCount_ >= kMaxRetries) {
                    Log::error("frame {} dropped after {} retries", frame.frameId, retryCount_);
                    retryCount_ = 0;
                    commandQueue_.releaseRead();
                    commandQueue_.releaseGPU();
                } else {
                    if (retryCount_ == 1)
                        Log::warn("frame {} begin/present failed, retrying (slot kept)", frame.frameId);
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                }
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }

    } catch (const std::exception &e) {
        failed = true;
        failure = e.what();
    } catch (...) {
        failed = true;
        failure = "unknown render thread error";
    }

    // 渲染线程无论正常停止还是异常退出，都先停用命令队列并唤醒 UI：
    // 否则 UI 在 3 槽占满后会永久阻塞在 currentFrame()/waitWritable()。
    commandQueue_.wake();

    // 停机清理路径：解绑本窗口文本域并销毁渲染后端（在后端所属渲染线程
    // 内收口，避免 UI 线程后续经悬空后端指针访问）；cleanup 幂等。
    cleanup();

    // 发布终态并唤醒 waitForRunning 状态等待者（回调一律在锁外执行）
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (failed) {
            state_ = RenderThreadState::Error;
            lastError_ = failure;
        } else {
            state_ = RenderThreadState::Stopped;
        }
        stateCv_.notify_all();
    }

    if (failed) {
        std::cerr << "Render thread error: " << failure << std::endl;
        // 错误回调在锁外调用：回调内查询 state()/stop() 不会与状态锁死锁
        if (config_.callbacks.onError) {
            try {
                config_.callbacks.onError(failure);
            } catch (const std::exception &e) {
                std::cerr << "Render thread onError callback failed: " << e.what() << std::endl;
            } catch (...) {
                std::cerr << "Render thread onError callback failed" << std::endl;
            }
        }
    }

    // 通知停止回调；异常退出保留 Error 终态（不再无条件覆盖为 Stopped）
    if (config_.callbacks.onStopped) {
        try {
            config_.callbacks.onStopped();
        } catch (const std::exception &e) {
            std::cerr << "Render thread onStopped callback failed: " << e.what() << std::endl;
        } catch (...) {
            std::cerr << "Render thread onStopped callback failed" << std::endl;
        }
    }
}

bool RenderThread::initBackend() {
    try {
        // 创建后端实例（具体类型选择集中在 backend_factory，§四）
        backend_ = createBackend(config_.backendType);
        if (!backend_) {
            lastError_ = std::string("unsupported backend type: ") + backendTypeName(config_.backendType);
            return false;
        }
        Log::info("[render] backend = {}", backendTypeName(config_.backendType));

        // 初始化后端（物理尺寸兜底：Wayland currentExtent undefined 时
        // 首次建链必须由窗口侧给出初始 extent，否则全屏绘制越界）
        int physW = 0, physH = 0;
        window_.GetPhysicalSize(&physW, &physH);
        if (!backend_->initialize(nativeHandle_, config_.enable3D, physW, physH)) {
            backend_.reset();
            return false;
        }
        // 显式绑定本窗口文本域（GlyphRenderer 上传队列只归属该域；不依赖线程局部）
        if (config_.textPipeline) backend_->bindTextDomain(config_.textPipeline);

        return true;

    } catch (const std::exception &e) {
        lastError_ = e.what();
        return false;
    }
}

void RenderThread::cleanup() {
    if (!backend_) return;
    backend_->unbindTextDomain();    // 显式解绑本窗口文本域
    backend_.reset();                // 后端资源在本渲染线程内销毁
}

/**
 * @brief 回放复合根清单：叶子命令 dispatch 到 backend（含 PushClip/PopClip 状态命令），
 *        子树按插入位置合并、伤害带剔除（带外整棵跳过）、玻璃带已扩到整块覆盖
 */
bool RenderThread::processCommands(const FrameSubmit &frame) {
    if (!backend_) return true;                       // 无后端：消费丢弃，不重试

    // ── resize（在 beginFrame 之前，需重建 swapchain）──
    if (frame.needsResize) { backend_->resize(frame.resizeWidth, frame.resizeHeight); }

    if (!frame.displayList) return true;                // resize-only 帧：正常消费

    if (frame.structuralChange) { resetRendererCache(); }

    auto t0 = std::chrono::steady_clock::now();

    // ── 玻璃伤害带扩展（不动点）：带与玻璃元素矩形相交 → 扩带到完整覆盖 ──
    // 玻璃合成 = 全元素重捕获 + 写整块矩形，非带幂等：带只盖一部分时带外
    // 子级被剔除不重画（合成覆盖子内容 → "消失"）、带内外捕获时点不同
    // （接缝）。扩到整块后 scissor 覆盖合成区、子级全部在带内重画。
    Rect dirtyPhysical = frame.dirtyRect;
    Rect dirtyLogical = frame.dirtyRectLogical;
    for (int i = 0; i < 8 && frame.displayList->expandDamageForBackdrop(dirtyLogical, dirtyPhysical); ++i) {
    }

    // 直渲 swapchain（无持久画布）：beginFrame 结转 per-image 伤害账本，
    // 可画域 U = 本帧伤害 ∪ 该图历史脏区 H_i（物理+逻辑双域）。回放剔除带
    // 必须用 U 逻辑域——H_i 陈旧区要在剔除带内实际重放，只框 scissor 不画
    // 等于没修（闪烁/残留根因）；带外像素 = 该图未被伤害触及，旧像素即正确
    Rect drawablePhysical{}, drawableLogical{};
    if (!backend_->beginFrame(dirtyPhysical, dirtyLogical, drawablePhysical, drawableLogical)) {
        return false;    // acquire失败/自愈跳帧 → 保槽重试
    }

    // 单一回放路径：复合根清单 + 可画域剔除（带外子树整棵跳过）
    frame.displayList->replay(*backend_, drawableLogical);

    backend_->endFrame();
    bool ok = backend_->present();                       // present失败 → 保槽重试
    if (ok && frame.frameId == 1) {
        Log::info("[startup] first_frame_gpu = {} ms",
                  std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
    }
    return ok;
}

/**
 * @brief 重置后端 GPU 状态缓存
 *
 * 结构变化时调用，清空版本号缓存。
 * 下次遇到所有命令都当作"新命令"处理。
 */
void RenderThread::resetRendererCache() {
    if (!backend_) return;
    backend_->invalidateCaches();    // §四：语义化结构变化通知，不穿透具体后端
}

void RenderThread::updateFrameStats(std::chrono::high_resolution_clock::time_point frameStartTime) {
    auto frameEndTime = std::chrono::high_resolution_clock::now();
    auto frameTime =
        std::chrono::duration_cast<std::chrono::microseconds>(frameEndTime - frameStartTime).count() / 1000.0f;

    std::lock_guard<std::mutex> lock(statsMutex_);

    frameStats_.totalFrames++;

    // 更新平均帧时间（指数移动平均）
    if (frameStats_.totalFrames == 1) {
        frameStats_.averageFrameTimeMs = frameTime;
    } else {
        frameStats_.averageFrameTimeMs = 0.9f * frameStats_.averageFrameTimeMs + 0.1f * frameTime;
    }

    // 检查是否丢帧（帧时间过长）
    if (frameTime > 16.67f) {    // 超过60Hz的帧时间
        frameStats_.droppedFrames++;
    }
}
