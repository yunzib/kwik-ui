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

#include <stdint.h>

export module kwik.render.render_thread;

import kwik.core.types;
import kwik.platform.window;
import kwik.render.backend;
import kwik.render.command_queue;
import kwik.render.text.pipeline;    // 按窗口文本域指针（初始化/停机显式绑定/解绑）
import std;

/**
 * @brief 渲染线程事件回调
 */
export struct RenderThreadCallbacks {
    /**
     * @brief 渲染错误回调
     * @param error 错误信息
     */
    std::function<void(const std::string &error)> onError;

    /**
     * @brief 渲染线程启动完成回调
     */
    std::function<void()> onStarted;

    /**
     * @brief 渲染线程停止回调
     */
    std::function<void()> onStopped;
};

/**
 * @brief 渲染线程状态
 */
export enum class RenderThreadState {
    Stopped,     // 已停止
    Starting,    // 正在启动
    Running,     // 运行中
    Stopping,    // 正在停止
    Error        // 错误状态
};

/**
 * @brief 渲染线程配置
 */
export struct RenderThreadConfig {
    BackendType backendType = defaultBackendType();
    int initialWidth = 800;
    int initialHeight = 600;
    bool vsync = true;
    int maxFrameLatency = 2;    // 最大帧延迟（用于交换链）
    /** 本窗口是否使用 3D mesh（114 静态声明）：false = 后端不建全屏 depth
     *  附件（省 4.6M @1920×1200），drawMesh 为 no-op。启动定死不可切换 */
    bool enable3D = false;
    /** 本窗口文本域（KwikRuntime 注入）：渲染线程在 initBackend 成功后显式
     *  bindTextDomain，停机路径显式 unbindTextDomain；GlyphRenderer 只消费该域
     *  上传队列，不走 UI 线程的线程局部作用域 */
    TextRenderPipeline *textPipeline = nullptr;
    RenderThreadCallbacks callbacks;
};

/**
 * @brief 渲染线程
 *
 * 负责：
 * 1. 管理渲染后端生命周期
 * 2. 消费命令队列执行绘制
 * 3. 处理窗口事件（resize、present等）
 * 4. 与窗口系统交互（surface创建、swapchain管理等）
 */
export class RenderThread {
public:
    /**
     * @brief 构造函数
     * @param window 平台窗口引用
     * @param config 渲染线程配置
     */
    RenderThread(PlatformWindow &window, const RenderThreadConfig &config);

    ~RenderThread();

    // 禁用拷贝
    RenderThread(const RenderThread &) = delete;
    RenderThread &operator=(const RenderThread &) = delete;

    /**
     * @brief 启动渲染线程
     * @return 启动是否成功
     */
    bool start();

    /**
     * @brief 停止渲染线程
     *
     * 停止请求立即生效并同步停用命令队列（唤醒阻塞的 UI 提交方）。
     * @param wait 是否等待运行中的线程完全停止；线程已处于 Stopped/Error
     *             终态时无论如何都回收线程句柄，避免残留 joinable 线程
     *             在析构或重启赋值时触发 std::terminate
     */
    void stop(bool wait = true);

    /**
     * @brief 获取命令队列（用于主线程提交命令）
     */
    CommandQueue &commandQueue();

    /**
     * @brief 获取当前状态
     */
    RenderThreadState state() const;

    /**
     * @brief 等待渲染线程进入运行状态
     *
     * 启动失败/停止请求/线程异常退出会立即唤醒等待并返回 false，不空等超时。
     * @param timeoutMs 超时时间（毫秒）
     * @return 是否成功进入运行状态（已处于 Running 才返回 true）
     */
    bool waitForRunning(int timeoutMs = 5000);

    /**
     * @brief 获取当前后端类型
     */
    BackendType backendType() const;

    /**
     * @brief 获取帧统计信息
     */
    struct FrameStats {
        std::uint64_t totalFrames = 0;              // 已完成渲染的帧数
        std::uint64_t droppedFrames = 0;            // 渲染线程单帧超 16.67ms 的帧数
        float averageFrameTimeMs = 0.0f;            // 渲染线程帧耗时 EMA（ms）
        std::size_t queueDepth = 0;                 // 当前在途帧队列深度
        std::size_t maxQueueDepth = 0;              // 在途帧队列深度峰值
        float lastInputToFrameMs = 0.0f;            // 最近一次键入到渲染提交的间隔（近似口径）
        float jsRenderMs = 0.0f;                    // JS 根渲染函数执行耗时 EMA（ms）
        float reconcileMs = 0.0f;                   // View 树 reconcile 耗时 EMA（ms）
        float layoutMs = 0.0f;                      // measure + layout 耗时 EMA（ms）
        float paintMs = 0.0f;                       // UI 线程清单录制/装配耗时 EMA（ms）
        float lastDataToFrameMs = 0.0f;             // 最近一次宿主数据写入到帧提交的间隔（ms）
        std::int64_t gcHeapBytes = 0;               // QuickJS 堆占用快照（字节）
        std::int64_t gcObjectCount = 0;             // QuickJS 对象数快照
    };

    FrameStats getFrameStats() const;

    /**
     * @brief 写入最近键入→渲染提交延迟（UI 线程打点；渲染出方读取）
     */
    void updateInputLatency(float ms);

    /** @brief 写入宿主数据写入→帧提交延迟 */
    void updateDataLatency(float ms);

    /** @brief 记录各 UI 阶段耗时（EMA），供 frameStats 读取 */
    void recordJsRenderMs(float ms);
    void recordReconcileMs(float ms);
    void recordLayoutMs(float ms);
    void recordPaintMs(float ms);

    /** @brief 记录命令队列深度（当前值 + 峰值） */
    void updateQueueDepth(std::size_t depth);

    /** @brief 记录 QuickJS 堆/对象统计快照 */
    void updateGcStats(std::int64_t heapBytes, std::int64_t objectCount);

    /**
     * @brief 重置帧统计信息
     */
    void resetFrameStats();

    /**
     * @brief 挂起 surface（移动端切后台/挂起）
     *
     * 渲染线程异步释放 surface 绑定资源（swapchain/VkSurface），期间继续
     * 消费并丢弃帧（不阻塞 UI 线程提交）；设备/管线/纹理/字形图集保留。
     * 需在原生窗口失效前调用（Android TERM_WINDOW / 鸿蒙 surfaceDestroyed）。
     */
    void suspendSurface();

    /**
     * @brief 用新原生窗口重建 surface 并恢复渲染（回前台/窗口重建）
     * @param nativeHandle 新原生窗口句柄
     * @param width/height 新 surface 物理尺寸（0 = 后端从 surface 读取）
     */
    void rebindSurface(void *nativeHandle, int width, int height);

    // render_thread.cppm — 暴露 backend 访问器
    RenderBackend *backend() { return backend_.get(); }

    /** @brief 指定本渲染线程消费的窗口文本域（须在 start 前调用；线程初始化
     *         后端成功时显式 bindTextDomain，停机 cleanup 时 unbindTextDomain） */
    void setTextPipeline(TextRenderPipeline *pipeline) { config_.textPipeline = pipeline; }

private:
    /**
     * @brief 渲染线程主函数
     */
    void threadMain();

    /**
     * @brief 初始化渲染后端
     */
    bool initBackend();

    /**
     * @brief 清理渲染资源
     */
    void cleanup();

    /**
     * @brief 执行一帧的层树遍历
     * 含 commandBuffer 命令流 / 回放 CommandBuffer 命令流到 backend。
     */
    bool processCommands(const FrameSubmit &frame);

    /**
     * @brief 重置后端 GPU 状态缓存（结构变化时调用）
     */
    void resetRendererCache();

    /**
     * @brief 更新帧统计信息
     * @param frameStartTime 帧开始时间
     */
    void updateFrameStats(std::chrono::high_resolution_clock::time_point frameStartTime);

    // 配置和状态
    RenderThreadConfig config_;
    RenderThreadState state_ = RenderThreadState::Stopped;

    // 窗口引用
    PlatformWindow &window_;
    void *nativeHandle_ = nullptr;

    // ── surface 挂起/重建（UI 线程置位，渲染线程消费）──
    std::atomic<bool> suspendSurfacePending_{false};
    std::atomic<bool> rebindSurfacePending_{false};
    std::atomic<void *> pendingNativeHandle_{nullptr};
    std::atomic<int> pendingSurfaceW_{0};
    std::atomic<int> pendingSurfaceH_{0};
    bool surfaceAvailable_ = true;    // 渲染线程私有：当前后端是否有可用 surface

    // 渲染资源
    std::unique_ptr<RenderBackend> backend_;

    // 命令系统
    CommandQueue commandQueue_;

    // 线程管理
    std::thread thread_;
    mutable std::mutex stateMutex_;
    std::condition_variable stateCv_;

    // 帧统计
    mutable std::mutex statsMutex_;
    FrameStats frameStats_;
    std::chrono::high_resolution_clock::time_point lastFrameTime_;

    // 错误处理
    std::string lastError_;

    std::uint32_t retryCount_ = 0;
    static constexpr std::uint32_t kMaxRetries = 240;    // ≈0.5s，兜底最小化等持久失败
};
