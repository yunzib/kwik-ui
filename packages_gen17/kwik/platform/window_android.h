#ifndef KWIK_PLATFORM_WINDOW_ANDROID_H
#define KWIK_PLATFORM_WINDOW_ANDROID_H

#include "kwik/platform/window.h"
#include "kwik/core/input_session.h"
#include "kwik/std_umbrella.h"

/**
 * @brief Android 平台窗口实现——NativeActivity + native_app_glue 路径
 *
 * 集成形态：应用侧 android_main 创建本窗口并 attach(app) 交出 glue 句柄；
 * 生命周期命令（APP_CMD_*）由 glue 保证在 android_main 线程按序派发——
 * 即框架主线程（线程桥口径见 docs/Android开发指南.md）。
 *
 * - 窗口：surface 由 Activity 侧下发——KwikActivity 壳（NativeActivity
 *   子类）把窗口 surface 交还框架、另挂全屏 SurfaceView，其 Surface 经
 *   JNI（surfaceChanged）转成 ANativeWindow*（主路径）；普通
 *   android.app.NativeActivity 壳仍走 glue 的 APP_CMD_INIT_WINDOW（兼容）。
 *   就绪前 isReady() 为 false；Create 的 title/width/height 被忽略（窗口
 *   由 Activity 全屏给定）。Surface 与 Activity 生命周期分离：surface 回收
 *   （切后台/锁屏/分屏）只发 WindowSurfaceLost——运行时保活、渲染挂起；
 *   新 surface 就绪发 WindowSurfaceReady，用新 ANativeWindow 重建 VkSurface/
 *   swapchain；APP_CMD_DESTROY 才发 WindowClose（应用真正退出）
 * - 呈现：Vulkan VK_KHR_android_surface（GetNativeHandle 返回
 *   ANativeWindow*）；软件路径不可用（呈现由合成器管理）
 * - 输入：AInputQueue（Motion/Key 事件）→ RawEvent 翻译；多点触控逐指针
 *   下发 pointerId（支持 Pinch/Rotate 双指手势；ACTION_CANCEL 对全部活跃
 *   指针逐个发 Cancel）；滚轮 ACTION_SCROLL → RawEvent::Scroll（Line 单位）；
 *   软键盘经 JNI InputMethodManager（后置）
 * - DPI：AConfiguration 密度 ÷ 160 基准（与 win32 GetDpiScale 同口径）
 */
class PlatformWindowAndroid : public PlatformWindow {
public:
    PlatformWindowAndroid();
    ~PlatformWindowAndroid() override;

    // 窗口生命周期
    bool Create(const std::string &title, int width, int height) override;
    void Destroy() override;
    void Show() override;
    void Hide() override;
    /** 根返回未被消费的默认行为：任务级回退（moveTaskToBack，与底部上滑
     *  同一任务过渡，保留运行时）；系统销毁 Activity 时另由
     *  APP_CMD_DESTROY → WindowClose 收口 */
    void CloseWindow() override;
    void GetSize(int *width, int *height) const override;
    float GetDpiScale() const override;
    void GetScreenWorkArea(int *width, int *height) override;
    // 软件渲染（Android 上不可用——合成器管理呈现，仅 Vulkan 路径有效）
    bool LockBackBuffer(void **pixels, int *stride) override;
    void UnlockBackBuffer() override;
    void Present() override;
    // GPU 渲染
    void *GetNativeHandle() const override { return nativeWindow_; }
    // 事件
    void PollEvents() override;
    void WaitEvents() override;
    void SetRawEventCallback(RawEventCallback callback) override;
    // 系统输入法（Android IME）
    bool ShowKeyboard(const TextInputTraits &traits) override;
    void HideKeyboard() override;
    void SetImeTextCallback(ImeTextCallback callback) override;
    // 窗口 insets（安全区 + 软键盘遮挡高度，逻辑 dp）
    WindowInsets GetInsets() const override;
    void SetInsetsCallback(InsetsCallback callback) override;
    /// 系统键盘当前是否可见（Java insets 回调维护；收键盘归因用）
    bool isImeVisible() const { return imeVisible_.load(std::memory_order_acquire); }
    // run() 主循环阻塞协议：无 fd（glue 输入走 4ms 轮询钳，防 ANR）
    int BeginBlockingPoll(bool *readHeld) override;
    // 窗口定制（移动端全屏无装饰/异形——空实现）
    void SetDecoration(WindowDecoration decoration) override;
    void SetShape(const std::vector<std::pair<int, int>> &polygon) override;
    void SetShapeMask(const std::uint8_t *maskData, int width, int height) override;
    void SetResizable(bool resizable) override;

    // ── glue 桥（android_main 线程驱动；参数用 void* 免引 glue 头）──
    /// 交出 glue 句柄（android_main 的 android_app*）——接线命令/输入回调
    void attach(void *app);
    /// INIT_WINDOW 已到（ANativeWindow 可建 swapchain/surface）
    bool isReady() const { return ready_; }
    /// 窗口已被销毁/被新 Activity 实例接管（等待循环据此退出）
    bool isClosing() const;
    /// 本实例被新 Activity 实例接管（requestClose 来源）；退出时不得杀进程
    bool isSuperseded() const { return superseded_.load(std::memory_order_acquire); }
    /// Activity 已销毁（APP_CMD_DESTROY）：进程应结束，防止进程复用后
    /// 重启第二套运行时（进程级字形图集/纹理缓存不适合二次初始化）
    bool isActivityDestroyed() const;
    /// 请求本窗口尽快退出（新实例构造时对上一实例调用；异步，PollEvents 派发）
    void requestClose();
    /// glue 命令转发（onAppCmd 回调 → 静态处理器调用）
    void onNativeWindowReady(void *window);
    void onNativeWindowTerm();    void onFocus(bool gained);
    /// 输入翻译（onInputEvent 回调 → 返回 1 表示已消费）
    std::int32_t onInputEvent(void *event);

    // ── JNI 回调（Java UI 线程 → 本窗口；PollEvents 统一派发）──
    /// ANativeActivity*（JNI 桥用；void* 免引 NDK 头）
    void *androidActivity() const;
    /// 隐藏 EditText 文本/选区回送（offset 为 UTF-16 下标，已由 JNI 转为 UTF-8）
    void onImeTextFromJava(const std::string &text, std::size_t start, std::size_t end, bool textChanged);
    /// IME 回车/完成动作（合成 TextInput '\n'，走框架既有 onEnter 链）
    void onImeActionFromJava();
    /// 键盘可见性（BACK 优先收键盘用）
    void onImeVisibilityFromJava(bool visible);
    /// Java 侧 insets（逻辑 dp；安全区 + 键盘高度）
    void onInsetsFromJava(float top, float right, float bottom, float left, float keyboard);
    /// Android 13+ OnBackInvokedCallback：系统返回手势（不再注入 BACK 键）
    void onBackFromJava();

private:
    struct PendingImeText {
        std::string text;
        std::size_t start = 0;
        std::size_t end = 0;
        bool changed = true;
    };

    void deliverIme();
    void deliverInsets();
    /// 取/建 IME 桥 shared_ptr（跨 JNI 线程与框架析构安全共享生命周期）
    std::shared_ptr<void> ensureIme();
    std::shared_ptr<void> getIme();

    /// surface 应用（glue/Java 两路来源；javaOwned=引用计数归框架 release）
    void applySurface(void *window, bool javaOwned);
    /// 按序消费 Java SurfaceView 交接队列（PollEvents 框架线程）
    void deliverSurface();
    /// Java 窗口引用延迟归还（渲染线程可能仍用它建 VkSurface）
    void retireSurface(void *window);
    void releaseRetiredSurfaces(bool all);

    struct RetiredSurface {
        void *window = nullptr;
        std::chrono::steady_clock::time_point at;
    };

    void *nativeWindow_ = nullptr;    // ANativeWindow*（glue 窗口）
    int width_ = 0;
    int height_ = 0;
    bool visible_ = false;
    RawEventCallback rawCallback_ = nullptr;
    void *app_ = nullptr;             // android_app*（glue 句柄）
    bool ready_ = false;              // INIT_WINDOW 已到（surface 可用）
    bool javaWindowOwned_ = false;    // nativeWindow_ 引用归 Java 路径（需 release）
    std::vector<RetiredSurface> retiredSurfaces_;    // 延迟归还的 Java 窗口引用
    bool geometryConfigured_ = false;    // 首次 INIT 的 buffer 几何配置已完成（恢复时不再触碰 BufferQueue）
    std::atomic<bool> closeRequested_{false};    // 新实例接管：尽快退出
    std::atomic<bool> superseded_{false};        // closeRequested 的来源标记（退出策略用）
    bool closeDelivered_ = false;                // WindowClose 已派发（框架线程）
    float density_ = 160.0f;          // 屏幕密度（DPI 基准 160）

    // ── 系统 IME（AndroidIme，JNI 桥；shared_ptr 防 Java 回调与框架析构竞态）──
    std::shared_ptr<void> ime_;
    ImeTextCallback imeCallback_ = nullptr;
    mutable std::mutex imeMutex_;
    std::deque<PendingImeText> imeQueue_;
    std::atomic<bool> imeVisible_{false};
    std::atomic<bool> imeActionPending_{false};
    std::atomic<bool> backPending_{false};    // Java 返回手势 → PollEvents 派发 WindowBack

    // ── insets：Java UI 线程写、框架线程 PollEvents 派发 ──
    mutable std::mutex insetsMutex_;
    WindowInsets insets_{};
    bool insetsDirty_ = false;
    InsetsCallback insetsCallback_ = nullptr;
};
#endif // KWIK_PLATFORM_WINDOW_ANDROID_H
