// PlatformWindowHarmony 实现——XComponent 回调 → RawEvent（eventfd 唤醒）。
// 壳（napi）负责拿 OH_NativeXComponent / OHNativeWindow 并调用本类方法；
// 本 TU 不引 SDK 头，全平台可编译（骨架自检），实际回调由壳驱动。
// 线程口径：壳回调（ArkUI 线程）只入队 + 写 eventfd；框架主循环
// （原生线程）在 PollEvents 出队派发。空闲帧阻塞在 eventfd 上，事件到达
// 即唤醒——与 Wayland 的事件驱动模型同构，无 4ms 轮询开销。

#if defined(__linux__) || defined(__OHOS__)
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>
#endif

#include "kwik/platform/window_harmony.h"

#include "kwik/core/log.h"
#include "kwik/std_umbrella.h"

PlatformWindowHarmony::PlatformWindowHarmony() {
#if defined(__linux__) || defined(__OHOS__)
    eventFd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
#endif
    Log::info("[harmony] window 构造（eventfd={}）", eventFd_);
}

PlatformWindowHarmony::~PlatformWindowHarmony() {
#if defined(__linux__) || defined(__OHOS__)
    if (eventFd_ >= 0) {
        ::close(eventFd_);
        eventFd_ = -1;
    }
#endif
    Destroy();
}

// ============================================================================
// 壳桥（napi / XComponent 驱动）
// ============================================================================
void PlatformWindowHarmony::attach(void *xComponent) {
    xcomponent_ = xComponent;
}

void PlatformWindowHarmony::setDensity(float densityDpi) {
    if (densityDpi <= 0) return;
    densityDpi_.store(densityDpi);
#if defined(__linux__) || defined(__OHOS__)
    // 唤醒等待线程（壳在 surface/密度两者就绪后才建 Runtime）
    if (eventFd_ >= 0) {
        std::uint64_t one = 1;
        [[maybe_unused]] auto n = ::write(eventFd_, &one, sizeof one);
    }
#endif
}

void PlatformWindowHarmony::enqueue(const RawEvent &ev) {
    {
        std::lock_guard<std::mutex> lk(queueMutex_);
        queue_.push_back(ev);
    }
#if defined(__linux__) || defined(__OHOS__)
    if (eventFd_ >= 0) {
        std::uint64_t one = 1;
        [[maybe_unused]] auto n = ::write(eventFd_, &one, sizeof one);
    }
#endif
}

void PlatformWindowHarmony::onSurfaceCreated(void *window, int width, int height) {
    nativeWindow_ = window;
    width_.store(width);
    height_.store(height);
    ready_.store(true);
    Log::info("[harmony] surface 就绪 {}x{} density={:.0f}", width, height, densityDpi_.load());
    RawEvent ev;
    ev.device = RawEvent::Device::Window;
    ev.action = RawEvent::Action::WindowResize;
    ev.width = width;
    ev.height = height;
    enqueue(ev);
}

void PlatformWindowHarmony::onSurfaceChanged(int width, int height) {
    width_.store(width);
    height_.store(height);
    Log::info("[harmony] surface 变化 {}x{}", width, height);
    RawEvent ev;
    ev.device = RawEvent::Device::Window;
    ev.action = RawEvent::Action::WindowResize;
    ev.width = width;
    ev.height = height;
    enqueue(ev);
}

void PlatformWindowHarmony::onSurfaceDestroyed() {
    ready_.store(false);
    nativeWindow_ = nullptr;
    Log::info("[harmony] surface 销毁 → WindowClose");
    RawEvent ev;
    ev.device = RawEvent::Device::Window;
    ev.action = RawEvent::Action::WindowClose;
    enqueue(ev);
}

void PlatformWindowHarmony::onTouch(int action, float x, float y, std::uint32_t pointerId, float pressure) {
    RawEvent ev;
    ev.device = RawEvent::Device::Touch;
    switch (action) {
    case 0: ev.action = RawEvent::Action::Down; break;
    case 1: ev.action = RawEvent::Action::Up; break;
    case 2: ev.action = RawEvent::Action::Move; break;
    case 3: ev.action = RawEvent::Action::Cancel; break;
    default: return;
    }
    ev.pointerId = pointerId;
    ev.x = x;
    ev.y = y;
    ev.pressure = pressure;
    ev.button = 1;    // 触摸视为左键（与 Android 壳同口径）
    enqueue(ev);
}

void PlatformWindowHarmony::onBack() {
    RawEvent ev;
    ev.device = RawEvent::Device::Window;
    ev.action = RawEvent::Action::WindowBack;
    enqueue(ev);
}

void PlatformWindowHarmony::setCloseHandler(std::function<void()> handler) {
    closeHandler_ = std::move(handler);
}

void PlatformWindowHarmony::CloseWindow() {
    // 与 Android 的 ANativeActivity_finish 同口径：根级未消费返回 = 退出应用。
    // 壳注入的回调经 napi 线程安全函数转 ArkTS terminateSelf（本调用来自框架线程）
    Log::info("[harmony] CloseWindow → 壳关闭应用");
    if (closeHandler_) closeHandler_();
}

// ============================================================================
// PlatformWindow 接口
// ============================================================================
bool PlatformWindowHarmony::Create(const std::string &title, int width, int height) {
    // 窗口由 Ability/XComponent 全屏给定：title/期望尺寸忽略，surface 异步下发
    (void)title;
    (void)width;
    (void)height;
    Log::info("[harmony] window attach ok，等待 XComponent surface（异步就绪）");
    return true;
}

void PlatformWindowHarmony::Destroy() {
    ready_.store(false);
    nativeWindow_ = nullptr;
}

void PlatformWindowHarmony::Show() { visible_.store(true); }
void PlatformWindowHarmony::Hide() { visible_.store(false); }

void PlatformWindowHarmony::GetSize(int *width, int *height) const {
    // 出口口径 = 逻辑 vp（物理 ÷ dpi/160；与 ArkUI 的 vp 一致）
    float s = densityDpi_.load() / 160.0f;
    if (s <= 0) s = 1.0f;
    if (width) *width = static_cast<int>(width_.load() / s);
    if (height) *height = static_cast<int>(height_.load() / s);
}

float PlatformWindowHarmony::GetDpiScale() const {
    float s = densityDpi_.load() / 160.0f;
    return s > 0 ? s : 1.0f;    // vp → px 换算系数（物理 ÷ 此值 = 逻辑）
}

void PlatformWindowHarmony::GetScreenWorkArea(int *width, int *height) {
    // 全屏窗口：工作区 = 窗口自身（系统栏遮挡由合成器处理）
    GetSize(width, height);
}

void PlatformWindowHarmony::GetPhysicalSize(int *width, int *height) const {
    if (width) *width = width_.load();
    if (height) *height = height_.load();
}

bool PlatformWindowHarmony::LockBackBuffer(void **pixels, int *stride) {
    (void)pixels;
    (void)stride;
    return false;    // 呈现仅 GPU（VK_OHOS_surface）路径
}

void PlatformWindowHarmony::UnlockBackBuffer() {}
void PlatformWindowHarmony::Present() {}    // 呈现由 vkQueuePresentKHR 完成

void PlatformWindowHarmony::PollEvents() {
#if defined(__linux__) || defined(__OHOS__)
    // 唤醒计数读空（否则会持续 POLLIN 空转）
    if (eventFd_ >= 0) {
        std::uint64_t v = 0;
        while (::read(eventFd_, &v, sizeof v) > 0) {}
    }
#endif
    if (!rawCallback_) return;    // 回调未挂（壳等待期）：保留队列，稍后派发
    std::deque<RawEvent> local;
    {
        std::lock_guard<std::mutex> lk(queueMutex_);
        local.swap(queue_);
    }
    for (auto &ev : local) rawCallback_(ev);
}

void PlatformWindowHarmony::WaitEvents() {
#if defined(__linux__) || defined(__OHOS__)
    if (eventFd_ >= 0) {
        // 只等可读、不消费计数、不动队列——事件留给框架主循环的
        // PollEvents 统一派发（壳"等 surface 就绪"循环用）
        pollfd p{eventFd_, POLLIN, 0};
        ::poll(&p, 1, -1);
        return;
    }
#endif
    std::this_thread::sleep_for(std::chrono::milliseconds(4));
}

void PlatformWindowHarmony::SetRawEventCallback(RawEventCallback callback) {
    rawCallback_ = std::move(callback);
}

// 有 eventfd 的窗口允许无限阻塞（事件入队即唤醒）；无 fd 平台退回 4ms 钳
int PlatformWindowHarmony::BeginBlockingPoll(bool *readHeld) {
    if (eventFd_ >= 0) {
        if (readHeld) *readHeld = true;
        return eventFd_;
    }
    if (readHeld) *readHeld = false;
    return -1;
}

void PlatformWindowHarmony::SetDecoration(WindowDecoration decoration) {
    (void)decoration;    // 系统 UI 决定
}
void PlatformWindowHarmony::SetShape(const std::vector<std::pair<int, int>> &polygon) {
    (void)polygon;
}
void PlatformWindowHarmony::SetShapeMask(const std::uint8_t *maskData, int width, int height) {
    (void)maskData;
    (void)width;
    (void)height;
}
void PlatformWindowHarmony::SetResizable(bool resizable) {
    (void)resizable;    // 窗口由系统全屏给定
}
