#ifndef KWIK_PLATFORM_WINDOW_ANDROID_H
#define KWIK_PLATFORM_WINDOW_ANDROID_H

#include "kwik/platform/window.h"
#include "kwik/std_umbrella.h"

/**
 * @brief Android 平台窗口实现——NativeActivity + native_app_glue 路径
 *
 * 集成形态：应用侧 android_main 创建本窗口并 attach(app) 交出 glue 句柄；
 * 生命周期命令（APP_CMD_*）由 glue 保证在 android_main 线程按序派发——
 * 即框架主线程（线程桥口径见 docs/Android开发指南.md）。
 *
 * - 窗口：glue 的 APP_CMD_INIT_WINDOW 下发 ANativeWindow*（异步就绪，
 *   isReady() 查询）；Create 的 title/width/height 被忽略（窗口由 Activity
 *   全屏给定）；TERM_WINDOW 产 WindowClose——框架 run() 退出
 * - 呈现：Vulkan VK_KHR_android_surface（GetNativeHandle 返回
 *   ANativeWindow*）；软件路径不可用（呈现由合成器管理）
 * - 输入：AInputQueue（Motion/Key 事件）→ RawEvent 翻译；首版取主指针
 *   （RawEvent.pointerId 天然支持多点，扩展后置）；软键盘经 JNI
 *   InputMethodManager（后置）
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
    /** 关闭请求（系统返回未被消费的默认行为）：finish Activity → 系统
     *  随后发 APP_CMD_DESTROY，走 WindowClose 正常收口路径 */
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
    /// glue 命令转发（onAppCmd 回调 → 静态处理器调用）
    void onNativeWindowReady(void *window);
    void onNativeWindowTerm();
    void onFocus(bool gained);
    /// 输入翻译（onInputEvent 回调 → 返回 1 表示已消费）
    std::int32_t onInputEvent(void *event);

private:
    void *nativeWindow_ = nullptr;    // ANativeWindow*
    int width_ = 0;
    int height_ = 0;
    bool visible_ = false;
    RawEventCallback rawCallback_ = nullptr;
    void *app_ = nullptr;             // android_app*（glue 句柄）
    bool ready_ = false;              // INIT_WINDOW 已到（surface 可用）
    float density_ = 160.0f;          // 屏幕密度（DPI 基准 160）
};
#endif // KWIK_PLATFORM_WINDOW_ANDROID_H
