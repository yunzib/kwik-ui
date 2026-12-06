// PlatformWindowAndroid 实现——NativeActivity + native_app_glue 壳。
// 线程桥口径：生命周期命令由 glue 保证在 android_main 线程（=框架主线程）
// 按序派发，就地消费；渲染线程归框架自有（ANativeWindow 引用计数安全可
// 跨线程）。集成形态见 docs/Android开发指南.md。
// 本 TU 仅 Android 构建参与（KwikCxx17Packages 的平台过滤），桌面树不编。
#include <android/native_window.h>
#include <android/log.h>
#include <android/input.h>
#include <android_native_app_glue.h>

#include "kwik/platform/window_android.h"

#include "kwik/core/log.h"
#include "kwik/std_umbrella.h"

// ── glue C 回调 ↔ 窗口实例互认（NativeActivity 单窗口语义：静态单例）──
static PlatformWindowAndroid *g_androidWindow = nullptr;

/// 生命周期命令处理（onAppCmd 回调转发；android_main 线程）
static void android_cmd_handler(android_app *app, std::int32_t cmd) {
    auto *w = g_androidWindow;
    if (!w) return;
    (void)app;
    switch (cmd) {
    case APP_CMD_INIT_WINDOW:
        w->onNativeWindowReady(app->window);    // surface 就绪
        break;
    case APP_CMD_TERM_WINDOW:
        w->onNativeWindowTerm();                // surface 失效 → WindowClose
        break;
    case APP_CMD_GAINED_FOCUS:
        w->onFocus(true);
        break;
    case APP_CMD_LOST_FOCUS:
        w->onFocus(false);
        break;
    case APP_CMD_RESUME:
    case APP_CMD_PAUSE:
        // 首版不做挂起暂停渲染（后台被杀可接受，Activity 重建 = 冷启动重入）
        break;
    default:
        break;
    }
}

/// 输入事件处理（onInputEvent 回调转发；返回 1 = 已消费）
static std::int32_t android_input_handler(android_app *app, AInputEvent *event) {
    auto *w = g_androidWindow;
    if (!w) return 0;
    (void)app;
    return w->onInputEvent(event);
}

PlatformWindowAndroid::PlatformWindowAndroid() {
    g_androidWindow = this;
}

PlatformWindowAndroid::~PlatformWindowAndroid() {
    if (g_androidWindow == this) g_androidWindow = nullptr;
    Destroy();
}

void PlatformWindowAndroid::attach(void *app) {
    app_ = app;
    auto *a = static_cast<android_app *>(app_);
    a->onAppCmd = android_cmd_handler;
    a->onInputEvent = android_input_handler;
}

bool PlatformWindowAndroid::Create(const std::string &title, int width, int height) {
    // Android 窗口由 Activity 全屏给定（title/期望尺寸被忽略）——真实
    // ANativeWindow 在 glue INIT_WINDOW 时异步下发（isReady() 查询）
    (void)title;
    width_ = width;
    height_ = height;
    Log::info("[android] window attach ok，等待 INIT_WINDOW（surface 异步就绪）");
    return true;
}

void PlatformWindowAndroid::Destroy() {
    // ANativeWindow 归 glue 管理（引用计数），框架侧只清 ready 标志
    ready_ = false;
}

void PlatformWindowAndroid::onNativeWindowReady(void *window) {
    auto *nw = static_cast<ANativeWindow *>(window);
    if (!nw) return;
    nativeWindow_ = nw;    // 引用计数归 glue；框架不 acquire/release
    width_ = ANativeWindow_getWidth(nw);
    height_ = ANativeWindow_getHeight(nw);
    // glue INIT 时窗口 buffer 默认**半分辨率**（NativeActivity 已知坑：
    // swapchain currentExtent 随之减半，画面占屏 1/4）——显式设为窗口
    // 全尺寸（format 保持窗口当前值）
    ANativeWindow_setBuffersGeometry(nw, width_, height_, ANativeWindow_getFormat(nw));
    if (app_) {
        auto *a = static_cast<android_app *>(app_);
        std::int32_t density = AConfiguration_getDensity(a->config);
        if (density > 0) density_ = static_cast<float>(density);
    }
    ready_ = true;
    Log::info("[android] surface 就绪 {}x{} density={:.0f}", width_, height_, density_);
    if (rawCallback_) {
        RawEvent ev;
        ev.device = RawEvent::Device::Window;
        ev.action = RawEvent::Action::WindowResize;
        ev.width = width_;
        ev.height = height_;
        rawCallback_(ev);
    }
}

void PlatformWindowAndroid::onNativeWindowTerm() {
    ready_ = false;
    nativeWindow_ = nullptr;
    Log::info("[android] surface 失效（TERM_WINDOW）→ WindowClose");
    if (rawCallback_) {
        RawEvent ev;
        ev.device = RawEvent::Device::Window;
        ev.action = RawEvent::Action::WindowClose;
        rawCallback_(ev);
    }
}

void PlatformWindowAndroid::onFocus(bool gained) {
    if (rawCallback_) {
        RawEvent ev;
        ev.device = RawEvent::Device::Window;
        ev.action = gained ? RawEvent::Action::WindowFocusIn : RawEvent::Action::WindowFocusOut;
        rawCallback_(ev);
    }
}

std::int32_t PlatformWindowAndroid::onInputEvent(void *event) {
    auto *ev = static_cast<AInputEvent *>(event);
    if (rawCallback_ == nullptr) return 0;
    std::int32_t type = AInputEvent_getType(ev);
    if (type == AINPUT_EVENT_TYPE_MOTION) {
        // 首版取主指针（index 0）；多点经 pointerId 扩展后置
        size_t p = 0;
        RawEvent out;
        out.device = RawEvent::Device::Touch;
        out.pointerId = static_cast<std::uint32_t>(AMotionEvent_getPointerId(ev, p));
        out.x = AMotionEvent_getX(ev, p);
        out.y = AMotionEvent_getY(ev, p);
        out.pressure = AMotionEvent_getPressure(ev, p);
        out.button = 1;    // 触摸视为左键
        switch (AMotionEvent_getAction(ev) & AMOTION_EVENT_ACTION_MASK) {
        case AMOTION_EVENT_ACTION_DOWN:    out.action = RawEvent::Action::Down; break;
        case AMOTION_EVENT_ACTION_MOVE:    out.action = RawEvent::Action::Move; break;
        case AMOTION_EVENT_ACTION_UP:      out.action = RawEvent::Action::Up; break;
        case AMOTION_EVENT_ACTION_CANCEL:  out.action = RawEvent::Action::Cancel; break;
        default: return 0;    // 多点 POINTER_DOWN/UP 细节后置
        }
        Log::debug("[android] motion -> {} @ {:.0f},{:.0f} (event={})",
                   static_cast<int>(out.action), out.x, out.y,
                   static_cast<const void *>(ev));
        rawCallback_(out);
        return 1;
    }
    if (type == AINPUT_EVENT_TYPE_KEY) {
        std::uint32_t code = static_cast<std::uint32_t>(AKeyEvent_getKeyCode(ev));
        // 系统返回（侧滑手势/BACK 键合成 AKEYCODE_BACK）：UP 动作产
        // WindowBack（根 onBack 消费返回上一级；无消费者 → 系统默认行为）。
        // 不透传 Key——back 语义独立于键盘管线。DOWN 一并吞掉（防系统
        // 提前响应默认行为）
        if (code == AKEYCODE_BACK) {
            if (AKeyEvent_getAction(ev) == AKEY_EVENT_ACTION_UP) {
                if (rawCallback_) {
                    RawEvent out;
                    out.device = RawEvent::Device::Window;
                    out.action = RawEvent::Action::WindowBack;
                    Log::debug("[android] system back -> WindowBack");
                    rawCallback_(out);
                }
            }
            return 1;
        }
        RawEvent out;
        out.device = RawEvent::Device::Keyboard;
        out.action = AKeyEvent_getAction(ev) == AKEY_EVENT_ACTION_DOWN
                         ? RawEvent::Action::KeyDown
                         : RawEvent::Action::KeyUp;
        out.keyCode = code;
        Log::debug("[android] key {} code={}", static_cast<int>(out.action), out.keyCode);
        rawCallback_(out);
        return 1;
    }
    return 0;
}

void PlatformWindowAndroid::Show() { visible_ = true; }
void PlatformWindowAndroid::Hide() { visible_ = false; }

void PlatformWindowAndroid::CloseWindow() {
    // 默认返回 = 关 Activity 回桌面（系统随后发 APP_CMD_DESTROY →
    // destroyRequested → WindowClose 由壳端统一收口）
    auto *a = static_cast<android_app *>(app_);
    if (a && a->activity) {
        Log::info("[android] CloseWindow → ANativeActivity_finish");
        ANativeActivity_finish(a->activity);
    }
}

void PlatformWindowAndroid::GetSize(int *width, int *height) const {
    // surface 就绪时以 ANativeWindow 实时尺寸为准（旋转/resize 由系统给）；
    // const 语义——实时读出，不回写缓存成员。出口口径 = 逻辑 dp（物理 ÷
    // density 系数，与系统 sw411dp 一致；框架 px=逻辑像素模型）。
    int pw = width_, ph = height_;
    if (ready_ && nativeWindow_) {
        auto *nw = static_cast<ANativeWindow *>(nativeWindow_);
        pw = ANativeWindow_getWidth(nw);
        ph = ANativeWindow_getHeight(nw);
    }
    float s = density_ / 160.0f;
    if (s <= 0) s = 1.0f;
    if (width) *width = static_cast<int>(pw / s);
    if (height) *height = static_cast<int>(ph / s);
}

float PlatformWindowAndroid::GetDpiScale() const {
    return density_ / 160.0f;    // dp 换算系数：物理 ÷ 此值 = 逻辑 dp
}

void PlatformWindowAndroid::GetScreenWorkArea(int *width, int *height) {
    // Android 全屏窗口：工作区 = 窗口自身（dp 口径，系统栏遮挡由合成器处理）
    int pw = 0, ph = 0;
    GetSize(&pw, &ph);
    if (width) *width = pw;
    if (height) *height = ph;
}

bool PlatformWindowAndroid::LockBackBuffer(void **pixels, int *stride) {
    (void)pixels;
    (void)stride;
    return false;    // CPU 直写 Surface 不可用——Android 呈现只走 GPU 路径
}

void PlatformWindowAndroid::UnlockBackBuffer() {}
void PlatformWindowAndroid::Present() {}    // 呈现由 vkQueuePresentKHR 完成

void PlatformWindowAndroid::PollEvents() {
    // glue 主循环消费：命令源（LOOPER_ID_MAIN）+ 输入源（LOOPER_ID_INPUT）
    // ——超时 0 = 非阻塞 drain（框架空闲事件驱动主循环每帧调用）。
    // pollOnce（pollAll 在 NDK 头中标记废弃——可能吞唤醒）
    auto *app = static_cast<android_app *>(app_);
    if (!app) return;
    std::int32_t events = 0;
    android_poll_source *src = nullptr;
    while (ALooper_pollOnce(0, nullptr, &events, reinterpret_cast<void **>(&src)) >= 0) {
        if (src) src->process(app, src);
        if (app->destroyRequested != 0) {
            // Activity 销毁 → 框架 run() 退出（android_main 返回）
            if (rawCallback_) {
                RawEvent ev;
                ev.device = RawEvent::Device::Window;
                ev.action = RawEvent::Action::WindowClose;
                rawCallback_(ev);
            }
            return;
        }
    }
}

void PlatformWindowAndroid::WaitEvents() {
    // 阻塞版：等下一个事件（框架空闲阻塞语义；glue 命令同样由 looper 唤醒）
    auto *app = static_cast<android_app *>(app_);
    if (!app) return;
    std::int32_t events = 0;
    android_poll_source *src = nullptr;
    if (ALooper_pollOnce(-1, nullptr, &events, reinterpret_cast<void **>(&src)) >= 0 && src) {
        src->process(app, src);
        if (app->destroyRequested != 0 && rawCallback_) {
            RawEvent ev;
            ev.device = RawEvent::Device::Window;
            ev.action = RawEvent::Action::WindowClose;
            rawCallback_(ev);
        }
    }
}

void PlatformWindowAndroid::SetRawEventCallback(RawEventCallback callback) {
    rawCallback_ = std::move(callback);
}

// glue 输入/命令不接入 run() 的 fd poll 集（fd 只含跨线程唤醒）——返回
// "无 fd + 未持读权"，让主循环 idle 帧走 4ms 轮询钳（win32 同款语义）。
// 否则 idle 帧 poll(wakeFd) 无限阻塞：glue 输入永远不被 PollEvents 消费，
// MotionEvent 无法 finish → ANR，渲染线程同步饿死（实测 FPS 0.4）
int PlatformWindowAndroid::BeginBlockingPoll(bool *readHeld) {
    if (readHeld) *readHeld = false;
    return -1;
}

void PlatformWindowAndroid::SetDecoration(WindowDecoration decoration) {
    (void)decoration;    // Activity 主题决定系统栏，运行时不可改
}

void PlatformWindowAndroid::SetShape(const std::vector<std::pair<int, int>> &polygon) {
    (void)polygon;    // 不可表达
}

void PlatformWindowAndroid::SetShapeMask(const std::uint8_t *maskData, int width, int height) {
    (void)maskData;
    (void)width;
    (void)height;
}

void PlatformWindowAndroid::SetResizable(bool resizable) {
    (void)resizable;    // Android 窗口由系统全屏给定，无语义
}
