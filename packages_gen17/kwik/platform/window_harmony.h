#ifndef KWIK_PLATFORM_WINDOW_HARMONY_H
#define KWIK_PLATFORM_WINDOW_HARMONY_H

#include "kwik/platform/window.h"
#include "kwik/std_umbrella.h"

/**
 * @brief 鸿蒙（HarmonyOS）平台窗口实现——XComponent 回调驱动
 *
 * 形态：ArkTS 页面挂 XComponent（type=surface）+ napi 原生模块；壳在
 * napi 初始化时构造本窗口并 attach，XComponent 回调翻译为框架 RawEvent：
 * - surface 就绪/尺寸变化 → 存 OHNativeWindow* + WindowResize（初始）/WindowSurfaceReady（销毁后重建）
 * - surface 销毁           → WindowSurfaceLost（运行时保活、挂起渲染，与 Android 同口径）
 * - 触摸                   → RawEvent::Touch（Down/Move/Up/Cancel）
 * - ArkTS onBackPress      → onBack() → WindowBack（消费与否由树决定）
 *
 * 线程：回调来自 ArkUI 线程，只入队 + eventfd 唤醒；框架主循环（原生
 * 线程）在 PollEvents 出队派发。空闲帧阻塞在 eventfd 上（有 fd 才允许
 * 无限阻塞；无 fd 的平台退回 4ms 轮询钳）。
 *
 * 呈现：Vulkan VK_OHOS_surface（GetNativeHandle 返回 OHNativeWindow*，
 * render 侧 vkCreateSurfaceOHOS）；仅 GPU 路径，软件路径不做。
 * 尺寸口径：GetSize/GetScreenWorkArea 返回 vp（物理 ÷ dpi/160），
 * GetDpiScale = dpi/160；GetPhysicalSize 返回物理 px（swapchain 口径）。
 * 字体：系统 /system/fonts（HarmonyOS Sans），经 createRuntime fontDirs 注入。
 *
 * 参数一律用 void*，不引 SDK 头——本类全平台可编译（骨架/桌面自检用）。
 */
class PlatformWindowHarmony : public PlatformWindow {
public:
    PlatformWindowHarmony();
    ~PlatformWindowHarmony() override;

    // ── 壳桥（napi / XComponent 驱动）────────────────────────
    /** 注入 XComponent 句柄（OH_NativeXComponent*；键盘/IME 后续使用） */
    void attach(void *xComponent);
    /** 注入屏幕密度（dpi；vp 换算：逻辑 = 物理 ÷ dpi/160） */
    void setDensity(float densityDpi);
    /** XComponent surface 就绪（window = OHNativeWindow*；物理 px） */
    void onSurfaceCreated(void *window, int width, int height);
    /** surface 尺寸变化（物理 px；旋转/分屏） */
    void onSurfaceChanged(int width, int height);
    /** surface 销毁（页面退出/切后台）→ WindowSurfaceLost（运行时保活，挂起渲染） */
    void onSurfaceDestroyed();
    /** 触摸（action：0=Down 1=Up 2=Move 3=Cancel；坐标物理 px） */
    void onTouch(int action, float x, float y, std::uint32_t pointerId, float pressure);
    /** 硬件键盘（action：0=Down 1=Up；keyCode 为 OH_NativeXComponent_KeyCode 原值；
     *  modifiers 为框架修饰位 bit0=Ctrl bit1=Shift bit2=Alt）→ 语义键码 + 文本合成 */
    void onKey(int action, int keyCode, std::uint32_t modifiers);
    /** 系统返回（ArkTS onBackPress 转入）→ WindowBack */
    void onBack();
    /** 根级返回未消费时的关闭动作（壳注入：terminateSelf 退出应用） */
    void setCloseHandler(std::function<void()> handler);
    /** surface 是否就绪（壳在原生线程等待后建 Runtime） */
    bool isReady() const { return ready_.load(); }

    // 窗口生命周期
    bool Create(const std::string &title, int width, int height) override;
    void Destroy() override;
    void Show() override;
    void Hide() override;
    void GetSize(int *width, int *height) const override;
    float GetDpiScale() const override;
    void GetScreenWorkArea(int *width, int *height) override;
    /** 物理像素尺寸（swapchain 口径；vp 口径走 GetSize） */
    void GetPhysicalSize(int *width, int *height) const override;
    // 软件渲染（呈现由合成器管理，仅 Vulkan 路径有效）
    bool LockBackBuffer(void **pixels, int *stride) override;
    void UnlockBackBuffer() override;
    void Present() override;
    // GPU 渲染（OHNativeWindow* → VK_OHOS_surface）
    void *GetNativeHandle() const override { return nativeWindow_; }
    // 事件
    void PollEvents() override;
    void WaitEvents() override;
    void SetRawEventCallback(RawEventCallback callback) override;
    // run() 主循环阻塞协议：eventfd 唤醒（事件入队后 signal）
    int BeginBlockingPoll(bool *readHeld) override;
    // 窗口定制（由系统 UI 决定，恒 no-op）
    void SetDecoration(WindowDecoration decoration) override;
    void SetShape(const std::vector<std::pair<int, int>> &polygon) override;
    void SetShapeMask(const std::uint8_t *maskData, int width, int height) override;
    void SetResizable(bool resizable) override;
    /** 根级返回未消费 → 壳关闭应用（EventRouter 默认链的终点） */
    void CloseWindow() override;
    // 系统 IME（IMEKit native 接口；实现见 window_harmony.cpp）
    bool ShowKeyboard(const TextInputTraits &traits) override;
    void HideKeyboard() override;
    void SetImeTextCallback(ImeTextCallback callback) override;
    // 窗口 insets（壳注入：安全区 + 键盘高度，逻辑像素 vp）
    void setInsets(float top, float right, float bottom, float left, float keyboard);
    WindowInsets GetInsets() const override;
    void SetInsetsCallback(InsetsCallback callback) override;

private:
    void enqueue(const RawEvent &ev);    // 入队 + 唤醒（任意线程可调）

    void *xcomponent_ = nullptr;    // OH_NativeXComponent*（壳注入）
    void *nativeWindow_ = nullptr;  // OHNativeWindow*（surface 回调下发）
    void *ime_ = nullptr;           // HarmonyIme*（IMEKit 代理；首次 ShowKeyboard 构造）
    ImeTextCallback imeCallback_ = nullptr;    // 平台→框架最终文本回送
    std::atomic<int> width_{0};
    std::atomic<int> height_{0};
    std::atomic<float> densityDpi_{160.0f};
    std::atomic<bool> visible_{false};
    std::atomic<bool> ready_{false};
    std::atomic<bool> surfaceLost_{false};    ///< 销毁后重建 surface：下次 created 发 WindowSurfaceReady
    int eventFd_ = -1;              // eventfd（Linux/OHOS；其余平台 -1）
    std::mutex queueMutex_;
    std::deque<RawEvent> queue_;
    RawEventCallback rawCallback_ = nullptr;
    std::function<void()> closeHandler_ = nullptr;    // 壳注入（napi 线程安全回调）
    // insets：壳（ArkUI 线程）写、框架线程 PollEvents 派发
    mutable std::mutex insetsMutex_;
    WindowInsets insets_{};
    bool insetsDirty_ = false;
    InsetsCallback insetsCallback_ = nullptr;
};
#endif // KWIK_PLATFORM_WINDOW_HARMONY_H
