// PlatformWindowWayland — libdecor-0 核心 + wl_seat 输入 + evdev 键码/US 文本。
//
// 窗口统一无边框：libdecor 核心管理 xdg_surface/xdg_toplevel 与
// move/resize/minimize/maximize 交互，但不加载任何装饰插件——标题栏
// 由应用自绘（SetDragRegions 声明拖拽区，后端翻译成 libdecor_frame_move/
// resize）。呈现走 Vulkan WSI：GetNativeHandle 交出 wl_surface*。
// 尺寸契约与 win32 后端一致：物理客户区 = 设计稿 × S（density 模型：
// S = wl_output scale，物理 ÷ 逻辑），GetSize 返回 物理 ÷ S 的逻辑尺寸；
// libdecor configure 给的是逻辑尺寸，物理 = 逻辑 × scale。

#include <libdecor-0/libdecor.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wayland-client.h>

#include "kwik/platform/window_wayland.h"

#include "kwik/platform/window.h"
#include "kwik/event/event.h"
#include "kwik/core/log.h"
#include "kwik/std_umbrella.h"

// ============================================================================
// WaylandImpl — 协议对象与输入状态（接口不暴露 Wayland 类型）
// ============================================================================
struct WaylandImpl {
    PlatformWindowWayland *owner = nullptr;

    wl_display *display = nullptr;
    wl_registry *registry = nullptr;
    wl_compositor *compositor = nullptr;
    wl_seat *seat = nullptr;
    wl_pointer *pointer = nullptr;
    wl_keyboard *keyboard = nullptr;
    wl_touch *touch = nullptr;
    wl_output *output = nullptr;
    wl_surface *surface = nullptr;
    libdecor *decor = nullptr;          // libdecor 上下文（仅核心，无装饰插件）
    libdecor_frame *frame = nullptr;    // 无边框 frame：管理 xdg_surface/toplevel
    bool frameVisible = false;          // 恒 false：标题栏由应用自绘

    int outputW = 0;     // 当前输出模式物理宽（0 = 未收到 mode 事件）
    int outputH = 0;
    int scale = 1;       // wl_output scale（HiDPI 整数倍）
    int logicalW = 0;    // libdecor configure 逻辑宽
    int logicalH = 0;
    bool configured = false;
    bool maximized = false;
    bool running = true;
    // 主循环阻塞 poll 的读权标记：BeginBlockingPoll 持有 prepare_read 时置位，
    // FinishBlockingPoll 据此决定 read_events / cancel_read（主线程专用，无需锁）
    bool blockingReadHeld = false;
    // resize 事件合并：一批 PollEvents 内多条 configure 只交付最新尺寸
    bool resizeEventPending = false;
    int resizeEventW = 0;
    int resizeEventH = 0;
    std::uint32_t modsDepressed = 0;    // xkb 修饰位（0=Shift 1=Caps 2=Ctrl 3=Alt 6=Super）
    bool capsLock = false;

    double pointerX = 0.0;    // surface-local 逻辑坐标
    double pointerY = 0.0;
    std::int32_t touchPrimary = -1;    // 主触点 id（其余手指忽略，与 Android 首版同口径）
    float touchX = 0.0f;               // 主触点最后位置（物理坐标；Up 事件不带坐标，用它补）
    float touchY = 0.0f;

    // ── 自绘标题栏交互（对齐 win32 HTCAPTION / 边缘缩放语义）──
    bool titlebarPress = false;            ///< 本次按下已被标题栏/边缘吞掉，release 同吞
    bool pendingMove = false;              ///< 等移动超过阈值再启动合成器 move
    std::uint32_t pendingMoveSerial = 0;
    bool dragPressValid = false;           ///< 上一次按下在拖拽区（双击判定依据）
    std::chrono::steady_clock::time_point lastDragPressTime{};
    double lastDragPressX = 0.0;
    double lastDragPressY = 0.0;

    /// 事件交付：RawEvent 时间戳空缺时补毫秒；回调空则静默丢弃
    void send(RawEvent event) {
        // timestamp 由 EventRouter::feedRawEvent 统一补当前毫秒；平台层不重复取钟
        owner->emit(event);
    }

    bool shiftHeld() const { return (modsDepressed & (1u << 0)) != 0; }
    bool ctrlHeld() const { return (modsDepressed & (1u << 2)) != 0; }
    bool altHeld() const { return (modsDepressed & (1u << 3)) != 0; }

    /// 当前修饰键位（bit0 Ctrl / bit1 Shift / bit2 Alt / bit3 Meta）
    std::uint32_t modBits() const {
        std::uint32_t bits = 0;
        if (ctrlHeld()) bits |= 1;
        if (shiftHeld()) bits |= 2;
        if (altHeld()) bits |= 4;
        if (modsDepressed & (1u << 6)) bits |= 8;
        return bits;
    }

    /// 逻辑尺寸 → 物理客户区（configure 回调与 Create 初始化共用）
    void applyLogicalSize(int w, int h) {
        if (w <= 0 || h <= 0) return;
        logicalW = w;
        logicalH = h;
        owner->width_ = w * scale;
        owner->height_ = h * scale;
    }

    // 监听回调是自由函数（非 WaylandImpl 成员），经下列门面访问 private 状态
    int physicalWidth() const { return owner->width_; }
    int physicalHeight() const { return owner->height_; }
    bool resizable() const { return owner->resizable_; }
    const std::vector<DragRegion> &dragRegions() const { return owner->dragRegions_; }
    void recalcScale() { owner->recomputeScale(); }
};

// ============================================================================
// 键码映射：evdev keycode → win32 虚拟键码 + US 布局文本
// （RawEvent 全库口径见 win32 WndProc；不做 IME/布局切换，首版够用）
// ============================================================================
namespace {
struct KeyDef {
    std::uint32_t evdev;
    std::uint32_t vk;
    char base;       // 无修饰字符（0 = 不产生文本）
    char shifted;    // Shift 字符
};

// Linux evdev keycode 表（KEY_*；US QWERTY 文本）
constexpr KeyDef kKeyDefs[] = {
    {1, 27, 0, 0},      {2, 49, '1', '!'},   {3, 50, '2', '@'},   {4, 51, '3', '#'},   {5, 52, '4', '$'},
    {6, 53, '5', '%'},  {7, 54, '6', '^'},   {8, 55, '7', '&'},   {9, 56, '8', '*'},   {10, 57, '9', '('},
    {11, 48, '0', ')'}, {12, 189, '-', '_'},  {13, 187, '=', '+'}, {14, 8, 0, 0},       {15, 9, 0, 0},
    {16, 81, 'q', 'Q'}, {17, 87, 'w', 'W'},  {18, 69, 'e', 'E'},  {19, 82, 'r', 'R'},  {20, 84, 't', 'T'},
    {21, 89, 'y', 'Y'}, {22, 85, 'u', 'U'},  {23, 73, 'i', 'I'},  {24, 79, 'o', 'O'},  {25, 80, 'p', 'P'},
    {26, 219, '[', '{'}, {27, 221, ']', '}'}, {28, 13, 0, 0},     {29, 17, 0, 0},      {30, 65, 'a', 'A'},
    {31, 83, 's', 'S'}, {32, 68, 'd', 'D'},  {33, 70, 'f', 'F'},  {34, 71, 'g', 'G'},  {35, 72, 'h', 'H'},
    {36, 74, 'j', 'J'}, {37, 75, 'k', 'K'},  {38, 76, 'l', 'L'},  {39, 186, ';', ':'}, {40, 222, '\'', '"'},
    {41, 192, '`', '~'}, {42, 16, 0, 0},     {43, 220, '\\', '|'}, {44, 90, 'z', 'Z'},  {45, 88, 'x', 'X'},
    {46, 67, 'c', 'C'}, {47, 86, 'v', 'V'},  {48, 66, 'b', 'B'},  {49, 78, 'n', 'N'},  {50, 77, 'm', 'M'},
    {51, 188, ',', '<'}, {52, 190, '.', '>'}, {53, 191, '/', '?'}, {54, 16, 0, 0},      {56, 18, 0, 0},
    {57, 32, ' ', ' '}, {58, 20, 0, 0},      {59, 112, 0, 0},     {60, 113, 0, 0},     {61, 114, 0, 0},
    {62, 115, 0, 0},    {63, 116, 0, 0},     {64, 117, 0, 0},     {65, 118, 0, 0},     {66, 119, 0, 0},
    {67, 120, 0, 0},    {68, 121, 0, 0},     {87, 122, 0, 0},     {88, 123, 0, 0},     {96, 13, 0, 0},
    {97, 17, 0, 0},     {100, 18, 0, 0},     {102, 36, 0, 0},     {103, 38, 0, 0},     {104, 33, 0, 0},
    {105, 37, 0, 0},    {106, 39, 0, 0},     {107, 35, 0, 0},     {108, 40, 0, 0},     {109, 34, 0, 0},
    {110, 45, 0, 0},    {111, 46, 0, 0},     {125, 91, 0, 0},     {126, 91, 0, 0},
};

const KeyDef *findKey(std::uint32_t evdev) {
    for (const auto &k : kKeyDefs) {
        if (k.evdev == evdev) return &k;
    }
    return nullptr;
}
}    // namespace

// ============================================================================
// libdecor-0 核心：无边框 frame + 自绘标题栏交互
// ============================================================================
namespace {

/// 统一无边框：禁止 libdecor 扫描装饰插件（GTK/Cairo 都不加载）。
/// 用户显式设置 LIBDECOR_PLUGIN_DIR 时尊重其选择（visibility 仍为 false，
/// 插件即使加载也不会画出标题栏）。
void forceCoreOnlyPluginDir() {
    if (std::getenv("LIBDECOR_PLUGIN_DIR")) return;
    const char *runtime = std::getenv("XDG_RUNTIME_DIR");
    const std::string dir =
        (runtime && *runtime) ? std::string(runtime) + "/kwik-libdecor-plugins" : "/tmp/kwik-libdecor-plugins";
    // 已存在（EEXIST）即复用；空目录 → libdecor 回退到内置 no-decoration
    ::mkdir(dir.c_str(), 0700);
    setenv("LIBDECOR_PLUGIN_DIR", dir.c_str(), 0);
}

/// 拖拽区命中（逻辑窗口坐标，半开区间——与 win32 HTCAPTION 口径一致）
bool inDragRegion(const WaylandImpl *d, double x, double y) {
    for (const auto &r : d->dragRegions()) {
        if (r.width <= 0.0f || r.height <= 0.0f) continue;
        if (x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height) return true;
    }
    return false;
}

/// 边缘缩放命中（四角优先于四边，带宽 6 逻辑 px）
libdecor_resize_edge resizeEdgeAt(const WaylandImpl *d, double x, double y) {
    constexpr double kBand = 6.0;
    const int w = d->logicalW;
    const int h = d->logicalH;
    if (w <= 0 || h <= 0) return LIBDECOR_RESIZE_EDGE_NONE;
    const bool left = x < kBand;
    const bool right = x >= static_cast<double>(w) - kBand;
    const bool top = y < kBand;
    const bool bottom = y >= static_cast<double>(h) - kBand;
    if (top && left) return LIBDECOR_RESIZE_EDGE_TOP_LEFT;
    if (top && right) return LIBDECOR_RESIZE_EDGE_TOP_RIGHT;
    if (bottom && left) return LIBDECOR_RESIZE_EDGE_BOTTOM_LEFT;
    if (bottom && right) return LIBDECOR_RESIZE_EDGE_BOTTOM_RIGHT;
    if (top) return LIBDECOR_RESIZE_EDGE_TOP;
    if (bottom) return LIBDECOR_RESIZE_EDGE_BOTTOM;
    if (left) return LIBDECOR_RESIZE_EDGE_LEFT;
    if (right) return LIBDECOR_RESIZE_EDGE_RIGHT;
    return LIBDECOR_RESIZE_EDGE_NONE;
}

void decorError(libdecor *, libdecor_error error, const char *message) {
    Log::error("libdecor error {}: {}", static_cast<int>(error), message ? message : "");
}

void frameConfigure(libdecor_frame *frame, libdecor_configuration *configuration, void *data) {
    auto *d = static_cast<WaylandImpl *>(data);
    const int oldW = d->physicalWidth();
    const int oldH = d->physicalHeight();
    const bool wasMax = d->maximized;
    const bool first = !d->configured;

    // ① 应用合成器给的 content 尺寸（逻辑）；未给则沿用 Create 的请求值
    int w = 0, h = 0;
    const bool hasSize = configuration && libdecor_configuration_get_content_size(configuration, frame, &w, &h);
    if (hasSize) {
        d->applyLogicalSize(w, h);
    }
    // ② 窗口状态（maximized/tiled/fullscreen 只取 maximized 位）
    libdecor_window_state state = LIBDECOR_WINDOW_STATE_NONE;
    if (configuration && libdecor_configuration_get_window_state(configuration, &state)) {
        d->maximized = (state & LIBDECOR_WINDOW_STATE_MAXIMIZED) != 0;
    }
    if (d->logicalW <= 0 || d->logicalH <= 0) return;    // Create 已定初始值，理论不可达

    // ③ commit state：内部完成 content size 更新、窗口几何与 ack_configure
    auto *s = libdecor_state_new(d->logicalW, d->logicalH);
    libdecor_frame_commit(frame, s, configuration);
    libdecor_state_free(s);
    d->frameVisible = libdecor_frame_is_visible(frame);

    d->configured = true;
    if (!first && (d->physicalWidth() != oldW || d->physicalHeight() != oldH)) {
        // 合并交付：拖动缩放会连发多条 configure，逐条同步重排+重建 swapchain
        // 会让事件队列积压；这里只记录最新尺寸，由 PollEvents 末尾统一派发
        d->resizeEventPending = true;
        d->resizeEventW = d->physicalWidth();
        d->resizeEventH = d->physicalHeight();
    }
    if (wasMax != d->maximized) {
        RawEvent e;
        e.device = RawEvent::Device::Window;
        e.action = RawEvent::Action::WindowStateChanged;
        e.windowState = d->maximized ? 1 : 0;
        d->send(e);
    }
}

void frameClose(libdecor_frame *, void *data) {
    auto *d = static_cast<WaylandImpl *>(data);
    RawEvent e;
    e.device = RawEvent::Device::Window;
    e.action = RawEvent::Action::WindowClose;
    d->send(e);
}

void frameCommit(libdecor_frame *, void *data) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (d->surface) wl_surface_commit(d->surface);    // 同步 subsurface 装饰所需的空提交
}

void frameDismissPopup(libdecor_frame *, const char *, void *) {}

/// 派出合并后的 resize 事件（一批 configure 后只交最新尺寸）
void flushResizeEvent(WaylandImpl *d) {
    if (!d->resizeEventPending) return;
    d->resizeEventPending = false;
    RawEvent e;
    e.device = RawEvent::Device::Window;
    e.action = RawEvent::Action::WindowResize;
    e.width = d->resizeEventW;
    e.height = d->resizeEventH;
    d->send(e);
}

libdecor_interface kDecorInterface = {decorError};
libdecor_frame_interface kFrameInterface = {frameConfigure, frameClose, frameCommit, frameDismissPopup};

}    // namespace

// ============================================================================
// wl_output — 只取 mode 尺寸与整数 scale（S₀ 与 GetDpiScale 依据）
// ============================================================================
static void outputGeometry(void *, wl_output *, std::int32_t, std::int32_t, std::int32_t, std::int32_t, std::int32_t,
                          const char *, const char *, std::int32_t) {}
static void outputMode(void *data, wl_output *, std::uint32_t flags, std::int32_t width, std::int32_t height,
                       std::int32_t) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (flags & WL_OUTPUT_MODE_CURRENT) {
        d->outputW = width;
        d->outputH = height;
        d->recalcScale();
    }
}
static void outputDone(void *data, wl_output *) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (d->outputW <= 0 || d->outputH <= 0) {
        // 合成器未给 mode（虚拟输出）：退回 1920×1080 基准，S₀=1
        d->outputW = 1920;
        d->outputH = 1080;
        d->recalcScale();
    }
}
static void outputScale(void *data, wl_output *, std::int32_t factor) {
    auto *d = static_cast<WaylandImpl *>(data);
    d->scale = factor > 0 ? factor : 1;
    if (d->surface) { wl_surface_set_buffer_scale(d->surface, d->scale); }
}

static const wl_output_listener kOutputListener = {outputGeometry, outputMode, outputDone, outputScale};

// ============================================================================
// wl_pointer — 鼠标移动/按键/滚轮（surface-local 逻辑坐标 × scale = 物理）
// ============================================================================
static void pointerEnter(void *data, wl_pointer *, std::uint32_t, wl_surface *, wl_fixed_t sx, wl_fixed_t sy) {
    auto *d = static_cast<WaylandImpl *>(data);
    d->pointerX = wl_fixed_to_double(sx);
    d->pointerY = wl_fixed_to_double(sy);
    RawEvent e;
    e.device = RawEvent::Device::Mouse;
    e.action = RawEvent::Action::Move;
    e.x = static_cast<float>(d->pointerX * d->scale);
    e.y = static_cast<float>(d->pointerY * d->scale);
    d->send(e);
}
static void pointerLeave(void *, wl_pointer *, std::uint32_t, wl_surface *) {}
static void pointerMotion(void *data, wl_pointer *, std::uint32_t, wl_fixed_t sx, wl_fixed_t sy) {
    auto *d = static_cast<WaylandImpl *>(data);
    d->pointerX = wl_fixed_to_double(sx);
    d->pointerY = wl_fixed_to_double(sy);
    // 标题栏按下后先等移动超过阈值，再交给合成器 move：保留双击最大化判定
    if (d->pendingMove && d->frame && d->seat) {
        const double dx = d->pointerX - d->lastDragPressX;
        const double dy = d->pointerY - d->lastDragPressY;
        if (std::hypot(dx, dy) > 4.0) {
            libdecor_frame_move(d->frame, d->seat, d->pendingMoveSerial);
            d->pendingMove = false;
            d->dragPressValid = false;
        }
    }
    RawEvent e;
    e.device = RawEvent::Device::Mouse;
    e.action = RawEvent::Action::Move;
    e.x = static_cast<float>(d->pointerX * d->scale);
    e.y = static_cast<float>(d->pointerY * d->scale);
    d->send(e);
}
static void pointerButton(void *data, wl_pointer *, std::uint32_t serial, std::uint32_t, std::uint32_t button,
                          std::uint32_t state) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (button == BTN_LEFT) {
        if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
            d->titlebarPress = false;    // 新按下覆盖上一次可能残留的吞入状态
            // 边缘缩放优先于拖拽区（与 win32 frameless 命中同序）
            if (d->frame && d->seat && !d->maximized && d->resizable()) {
                const auto edge = resizeEdgeAt(d, d->pointerX, d->pointerY);
                if (edge != LIBDECOR_RESIZE_EDGE_NONE) {
                    libdecor_frame_resize(d->frame, d->seat, serial, edge);
                    d->titlebarPress = true;
                    d->dragPressValid = false;
                    d->pendingMove = false;
                    return;
                }
            }
            if (d->frame && d->seat && inDragRegion(d, d->pointerX, d->pointerY)) {
                const bool doubleClick =
                    d->dragPressValid &&
                    std::chrono::steady_clock::now() - d->lastDragPressTime < std::chrono::milliseconds(400) &&
                    std::abs(d->pointerX - d->lastDragPressX) <= 4.0 &&
                    std::abs(d->pointerY - d->lastDragPressY) <= 4.0;
                if (doubleClick) {
                    d->dragPressValid = false;
                    d->pendingMove = false;
                    if (d->maximized) libdecor_frame_unset_maximized(d->frame);
                    else libdecor_frame_set_maximized(d->frame);
                } else {
                    d->dragPressValid = true;
                    d->lastDragPressTime = std::chrono::steady_clock::now();
                    d->lastDragPressX = d->pointerX;
                    d->lastDragPressY = d->pointerY;
                    d->pendingMove = true;
                    d->pendingMoveSerial = serial;
                }
                d->titlebarPress = true;    // 标题栏按下/抬起不产生 client 点击
                return;
            }
            d->dragPressValid = false;    // 非标题栏按下：清双击候选
        } else if (d->titlebarPress) {
            d->titlebarPress = false;
            d->pendingMove = false;
            return;
        }
    }

    std::uint8_t btn = 0;
    if (button == BTN_LEFT) {
        btn = 1;
    } else if (button == BTN_RIGHT) {
        btn = 2;
    } else if (button == BTN_MIDDLE) {
        btn = 3;
    } else {
        return;    // 侧键/前进后退暂不映射
    }
    RawEvent e;
    e.device = RawEvent::Device::Mouse;
    e.action = state == WL_POINTER_BUTTON_STATE_PRESSED ? RawEvent::Action::Down : RawEvent::Action::Up;
    e.x = static_cast<float>(d->pointerX * d->scale);
    e.y = static_cast<float>(d->pointerY * d->scale);
    e.button = btn;
    d->send(e);
}
static void pointerAxis(void *data, wl_pointer *, std::uint32_t, std::uint32_t axis, wl_fixed_t value) {
    auto *d = static_cast<WaylandImpl *>(data);
    // 原生轴线值约 10/格；归一为 win32 的 ±1/格（scrollStep 的既有口径）
    const float steps = static_cast<float>(-wl_fixed_to_double(value) / 10.0);
    RawEvent e;
    e.device = RawEvent::Device::Mouse;
    e.action = RawEvent::Action::Scroll;
    if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL) {
        e.scrollY = steps;
    } else {
        e.scrollX = -steps;
    }
    e.x = static_cast<float>(d->pointerX * d->scale);
    e.y = static_cast<float>(d->pointerY * d->scale);
    d->send(e);
}
static void pointerFrame(void *, wl_pointer *) {}
static void pointerAxisSource(void *, wl_pointer *, std::uint32_t) {}
static void pointerAxisStop(void *, wl_pointer *, std::uint32_t, std::uint32_t) {}
static void pointerAxisDiscrete(void *data, wl_pointer *, std::uint32_t axis, std::int32_t discrete) {
    // v5 及以上同时给离散格数；以离散值覆盖 axis 的连续值口径（触控板更稳）
    auto *d = static_cast<WaylandImpl *>(data);
    RawEvent e;
    e.device = RawEvent::Device::Mouse;
    e.action = RawEvent::Action::Scroll;
    if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL) {
        e.scrollY = static_cast<float>(-discrete);
    } else {
        e.scrollX = static_cast<float>(discrete);
    }
    d->send(e);
}

static const wl_pointer_listener kPointerListener = {pointerEnter,      pointerLeave,      pointerMotion,
                                                     pointerButton,     pointerAxis,       pointerFrame,
                                                     pointerAxisSource, pointerAxisStop,   pointerAxisDiscrete};

// ============================================================================
// wl_keyboard — evdev 键码 → 虚拟键码/US 文本；修饰位由 modifiers 事件维护
// ============================================================================
static void keyboardKeymap(void *, wl_keyboard *, std::uint32_t, std::int32_t fd, std::uint32_t) {
    // 首版用 evdev 键码表，不需要 keymap 内容；fd 必须关闭否则泄漏
    if (fd >= 0) close(fd);
}
static void keyboardEnter(void *data, wl_keyboard *, std::uint32_t, wl_surface *, wl_array *) {
    auto *d = static_cast<WaylandImpl *>(data);
    RawEvent e;
    e.device = RawEvent::Device::Window;
    e.action = RawEvent::Action::WindowFocusIn;
    d->send(e);
}
static void keyboardLeave(void *data, wl_keyboard *, std::uint32_t, wl_surface *) {
    auto *d = static_cast<WaylandImpl *>(data);
    RawEvent e;
    e.device = RawEvent::Device::Window;
    e.action = RawEvent::Action::WindowFocusOut;
    d->send(e);
}
static void keyboardKey(void *data, wl_keyboard *, std::uint32_t, std::uint32_t, std::uint32_t key,
                        std::uint32_t state) {
    auto *d = static_cast<WaylandImpl *>(data);
    const bool pressed = state == WL_KEYBOARD_KEY_STATE_PRESSED;
    const KeyDef *def = findKey(key);

    RawEvent e;
    e.device = RawEvent::Device::Keyboard;
    e.action = pressed ? RawEvent::Action::KeyDown : RawEvent::Action::KeyUp;
    e.keyCode = def ? def->vk : 0;
    e.modifiers = d->modBits();
    if (e.keyCode != 0) d->send(e);

    // 文本输入：仅 US 布局可打印键；Ctrl/Alt 组合不产文本（快捷键语义）
    if (pressed && def && def->base != 0 && !d->ctrlHeld() && !d->altHeld()) {
        char c = def->base;
        if (def->base >= 'a' && def->base <= 'z') {
            const bool upper = d->shiftHeld() != d->capsLock;    // Caps 与 Shift 互抵
            c = upper ? static_cast<char>(def->base - 32) : def->base;
        } else {
            c = d->shiftHeld() ? def->shifted : def->base;
        }
        RawEvent t;
        t.device = RawEvent::Device::Keyboard;
        t.action = RawEvent::Action::TextInput;
        t.charCode = static_cast<std::uint32_t>(static_cast<unsigned char>(c));
        d->send(t);
    }
}
static void keyboardModifiers(void *data, wl_keyboard *, std::uint32_t, std::uint32_t depressed,
                              std::uint32_t latched, std::uint32_t locked, std::uint32_t group) {
    (void)latched;
    (void)group;
    auto *d = static_cast<WaylandImpl *>(data);
    d->modsDepressed = depressed;
    d->capsLock = (locked & (1u << 1)) != 0;    // xkb 修饰索引 1 = Caps Lock
}
static void keyboardRepeatInfo(void *, wl_keyboard *, std::int32_t, std::int32_t) {}

static const wl_keyboard_listener kKeyboardListener = {keyboardKeymap,  keyboardEnter,   keyboardLeave,
                                                       keyboardKey,     keyboardModifiers, keyboardRepeatInfo};

// ============================================================================
// wl_touch — 触摸：surface-local 逻辑坐标 × scale = 物理（与 pointer 同口径）
// 首版只跟主触点（与 Android 取 index 0 一致），多点手势后接。
// ============================================================================
static void touchDown(void *data, wl_touch *, std::uint32_t, std::uint32_t, wl_surface *, std::int32_t id,
                      wl_fixed_t sx, wl_fixed_t sy) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (d->touchPrimary != -1) return;    // 已有主触点：其余手指忽略
    d->touchPrimary = id;
    d->touchX = static_cast<float>(wl_fixed_to_double(sx) * d->scale);
    d->touchY = static_cast<float>(wl_fixed_to_double(sy) * d->scale);
    RawEvent e;
    e.device = RawEvent::Device::Touch;
    e.action = RawEvent::Action::Down;
    e.x = d->touchX;
    e.y = d->touchY;
    e.pointerId = static_cast<std::uint32_t>(id);
    e.button = 1;    // 触摸视为左键（与 Android 同口径）
    e.pressure = 1.0f;
    d->send(e);
}
static void touchUp(void *data, wl_touch *, std::uint32_t, std::uint32_t, std::int32_t id) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (id != d->touchPrimary) return;
    d->touchPrimary = -1;
    RawEvent e;
    e.device = RawEvent::Device::Touch;
    e.action = RawEvent::Action::Up;
    // wl_touch.up 不带坐标：用最后触点位置（Tap 判定在 event.cpp 用 Up 的 x/y）
    e.x = d->touchX;
    e.y = d->touchY;
    e.pointerId = static_cast<std::uint32_t>(id);
    e.button = 1;
    e.pressure = 0.0f;
    d->send(e);
}
static void touchMotion(void *data, wl_touch *, std::uint32_t, std::int32_t id, wl_fixed_t sx, wl_fixed_t sy) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (id != d->touchPrimary) return;
    d->touchX = static_cast<float>(wl_fixed_to_double(sx) * d->scale);
    d->touchY = static_cast<float>(wl_fixed_to_double(sy) * d->scale);
    RawEvent e;
    e.device = RawEvent::Device::Touch;
    e.action = RawEvent::Action::Move;
    e.x = d->touchX;
    e.y = d->touchY;
    e.pointerId = static_cast<std::uint32_t>(id);
    e.button = 1;
    e.pressure = 1.0f;
    d->send(e);
}
static void touchFrame(void *, wl_touch *) {}
static void touchCancel(void *data, wl_touch *) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (d->touchPrimary == -1) return;
    d->touchPrimary = -1;
    RawEvent e;
    e.device = RawEvent::Device::Touch;
    e.action = RawEvent::Action::Cancel;
    e.x = d->touchX;
    e.y = d->touchY;
    e.button = 1;
    d->send(e);
}
static const wl_touch_listener kTouchListener = {touchDown, touchUp, touchMotion, touchFrame, touchCancel};

// ============================================================================
// wl_seat — 设备能力 → pointer/keyboard 对象
// ============================================================================
static void seatCapabilities(void *data, wl_seat *seat, std::uint32_t caps) {
    auto *d = static_cast<WaylandImpl *>(data);
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !d->pointer) {
        d->pointer = wl_seat_get_pointer(seat);
        wl_pointer_add_listener(d->pointer, &kPointerListener, d);
    } else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && d->pointer) {
        wl_pointer_release(d->pointer);
        d->pointer = nullptr;
    }
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !d->keyboard) {
        d->keyboard = wl_seat_get_keyboard(seat);
        wl_keyboard_add_listener(d->keyboard, &kKeyboardListener, d);
    } else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && d->keyboard) {
        wl_keyboard_release(d->keyboard);
        d->keyboard = nullptr;
    }
    if ((caps & WL_SEAT_CAPABILITY_TOUCH) && !d->touch) {
        d->touch = wl_seat_get_touch(seat);
        wl_touch_add_listener(d->touch, &kTouchListener, d);
    } else if (!(caps & WL_SEAT_CAPABILITY_TOUCH) && d->touch) {
        wl_touch_release(d->touch);
        d->touch = nullptr;
    }
}
static void seatName(void *, wl_seat *, const char *) {}
static const wl_seat_listener kSeatListener = {seatCapabilities, seatName};

// ============================================================================
// wl_registry — bind 全局对象
// ============================================================================
static void registryGlobal(void *data, wl_registry *registry, std::uint32_t name, const char *iface,
                           std::uint32_t version) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (strcmp(iface, wl_compositor_interface.name) == 0) {
        d->compositor = static_cast<wl_compositor *>(wl_registry_bind(registry, name, &wl_compositor_interface,
                                                                     std::min(version, 4u)));
    } else if (strcmp(iface, wl_seat_interface.name) == 0 && !d->seat) {
        d->seat = static_cast<wl_seat *>(wl_registry_bind(registry, name, &wl_seat_interface,
                                                          std::min(version, 5u)));
        wl_seat_add_listener(d->seat, &kSeatListener, d);
    } else if (strcmp(iface, wl_output_interface.name) == 0 && !d->output) {
        d->output = static_cast<wl_output *>(wl_registry_bind(registry, name, &wl_output_interface,
                                                              std::min(version, 3u)));
        wl_output_add_listener(d->output, &kOutputListener, d);
    }
}
static void registryGlobalRemove(void *, wl_registry *, std::uint32_t) {}
static const wl_registry_listener kRegistryListener = {registryGlobal, registryGlobalRemove};

// ============================================================================
// PlatformWindowWayland — 生命周期
// ============================================================================
PlatformWindowWayland::PlatformWindowWayland() = default;

PlatformWindowWayland::~PlatformWindowWayland() {
    Destroy();
}

bool PlatformWindowWayland::Create(const std::string &title, int width, int height) {
    return Create(title, width, height, WindowOptions{});
}

bool PlatformWindowWayland::Create(const std::string &title, int width, int height,
                                   const WindowOptions &options) {
    if (impl_) Destroy();
    designWidth_ = width > 0 ? width : 1280;
    designHeight_ = height > 0 ? height : 800;
    decoration_ = options.decoration;
    resizable_ = options.resizable;
    fullscreen_ = options.fullscreen;

    auto *d = new WaylandImpl;
    d->owner = this;
    impl_ = d;

    d->display = wl_display_connect(nullptr);
    if (!d->display) {
        Log::error("PlatformWindowWayland::Create: wl_display_connect 失败，"
                   "确认 WAYLAND_DISPLAY 指向可用合成器并在 Wayland 会话内运行");
        Destroy();
        return false;
    }
    d->registry = wl_display_get_registry(d->display);
    wl_registry_add_listener(d->registry, &kRegistryListener, d);
    // 第一次 roundtrip 拿全局；第二次让 seat/output 的初始事件（mode/scale）落定
    if (wl_display_roundtrip(d->display) < 0 || wl_display_roundtrip(d->display) < 0) {
        Log::error("PlatformWindowWayland::Create: wl_display_roundtrip 失败");
        Destroy();
        return false;
    }
    if (!d->compositor) {
        Log::error("PlatformWindowWayland::Create: 缺少 wl_compositor（合成器不支持 Wayland 面）");
        Destroy();
        return false;
    }

    d->surface = wl_compositor_create_surface(d->compositor);
    if (!d->surface) {
        Log::error("PlatformWindowWayland::Create: wl_compositor_create_surface 失败");
        Destroy();
        return false;
    }
    if (d->scale > 1) wl_surface_set_buffer_scale(d->surface, d->scale);

    // ── libdecor-0 核心：只做 xdg_surface/xdg_toplevel 与窗口交互，
    //    不加载装饰插件（统一无边框，标题栏由应用自绘）──
    forceCoreOnlyPluginDir();
    d->decor = libdecor_new(d->display, &kDecorInterface);
    if (!d->decor) {
        Log::error("PlatformWindowWayland::Create: libdecor_new 失败");
        Destroy();
        return false;
    }
    d->frame = libdecor_decorate(d->decor, d->surface, &kFrameInterface, d);
    if (!d->frame) {
        Log::error("PlatformWindowWayland::Create: libdecor_decorate 失败（合成器不支持 xdg-shell？）");
        Destroy();
        return false;
    }
    libdecor_frame_set_title(d->frame, title.c_str());
    libdecor_frame_set_app_id(d->frame, "kwik-ui");
    libdecor_frame_set_capabilities(
        d->frame, static_cast<libdecor_capabilities>(LIBDECOR_ACTION_MOVE | LIBDECOR_ACTION_RESIZE |
                                                     LIBDECOR_ACTION_MINIMIZE | LIBDECOR_ACTION_CLOSE));
    // libdecor 0.1.1（Buildroot 设备）的 xdg_surface 延迟创建：libdecor 自己的
    // registry 收到 xdg_wm_base 后才 get_xdg_surface。此前调 set_visibility 会进
    // frame_set_window_geometry(xdg_surface=NULL) → wl_proxy_get_version 空指针
    // （RK3566 实测 SIGSEGV @0x40）。先 roundtrip 让全局落定，再设可见性；
    // 新 libdecor 已在 frame_set_window_geometry 判空，此处置前无副作用。
    if (!libdecor_frame_get_xdg_surface(d->frame)) {
        if (wl_display_roundtrip(d->display) < 0) {
            Log::error("PlatformWindowWayland::Create: 等待 xdg_wm_base roundtrip 失败");
            Destroy();
            return false;
        }
    }
    libdecor_frame_set_visibility(d->frame, false);    // 无边框：标题栏应用自绘
    d->frameVisible = false;

    // 设计稿 × S₀ → 物理；libdecor configure 口径是逻辑，故再 ÷ scale
    recomputeScale();
    d->logicalW = std::max(1, static_cast<int>(designWidth_ * s0_ / static_cast<float>(d->scale)));
    d->logicalH = std::max(1, static_cast<int>(designHeight_ * s0_ / static_cast<float>(d->scale)));
    width_ = d->logicalW * d->scale;
    height_ = d->logicalH * d->scale;
    // 全屏尺寸由合成器决定，min/max 约束会挡住更大面板的 configure，跳过
    if (!resizable_ && !fullscreen_) {
        libdecor_frame_unset_capabilities(d->frame, static_cast<libdecor_capabilities>(LIBDECOR_ACTION_RESIZE));
        libdecor_frame_set_min_content_size(d->frame, d->logicalW, d->logicalH);
        libdecor_frame_set_max_content_size(d->frame, d->logicalW, d->logicalH);
    }

    // map → 初始 configure；收到并 commit state 后才建 swapchain
    libdecor_frame_map(d->frame);
    // 嵌入式全屏：尺寸交给合成器（configure 下发面板逻辑尺寸），
    // 任意面板分辨率都铺满；桌面默认关闭
    if (fullscreen_) libdecor_frame_set_fullscreen(d->frame, d->output);
    while (!d->configured && d->running) {
        if (libdecor_dispatch(d->decor, -1) < 0) {
            Log::error("PlatformWindowWayland::Create: 等待 libdecor configure 失败");
            Destroy();
            return false;
        }
    }
    if (!d->configured) {
        Log::error("PlatformWindowWayland::Create: 未收到初始 configure");
        Destroy();
        return false;
    }
    // configure 未给尺寸时沿用请求值；给了则 applyLogicalSize 已覆盖
    if (d->logicalW <= 0 || d->logicalH <= 0) d->applyLogicalSize(width, height);
    Log::info("PlatformWindowWayland: 创建成功 {}x{}（逻辑 {}x{}，scale {}，无边框）", width_, height_, d->logicalW,
              d->logicalH, d->scale);
    (void)options.iconPath;    // 首版不接 xdg-toplevel-icon/ico 解码
    return true;
}

void PlatformWindowWayland::Destroy() {
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (!d) return;
    d->running = false;
    if (d->display) {
        // 先撤 buffer 再销毁面，避免合成器持旧内容；flush 失败不阻塞拆卸
        if (d->surface) {
            wl_surface_attach(d->surface, nullptr, 0, 0);
            wl_surface_commit(d->surface);
        }
        wl_display_flush(d->display);
    }
    if (d->keyboard) wl_keyboard_release(d->keyboard);
    if (d->pointer) wl_pointer_release(d->pointer);
    if (d->touch) wl_touch_release(d->touch);
    if (d->seat) wl_seat_release(d->seat);
    if (d->output) wl_output_release(d->output);
    // frame 先于 content surface 销毁（libdecor 内部持有 xdg_surface/toplevel）
    if (d->frame) {
        libdecor_frame_unref(d->frame);
        d->frame = nullptr;
    }
    if (d->decor) {
        libdecor_unref(d->decor);
        d->decor = nullptr;
    }
    if (d->surface) wl_surface_destroy(d->surface);
    if (d->compositor) wl_compositor_destroy(d->compositor);
    if (d->registry) wl_registry_destroy(d->registry);
    if (d->display) wl_display_disconnect(d->display);
    delete d;
    impl_ = nullptr;
    width_ = 0;
    height_ = 0;
}

void PlatformWindowWayland::Show() {
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (!d || !d->surface) return;
    // xdg-shell 无显式 show：提交空状态后由首帧 Vulkan buffer attach 完成映射
    wl_surface_commit(d->surface);
    wl_display_flush(d->display);
}

void PlatformWindowWayland::Hide() {
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (!d || !d->surface) return;
    wl_surface_attach(d->surface, nullptr, 0, 0);
    wl_surface_commit(d->surface);
    wl_display_flush(d->display);
}

void PlatformWindowWayland::GetSize(int *width, int *height) const {
    // 契约：逻辑尺寸 = 物理 ÷ S₀（与 win32 GetSize 同口径）
    const int w = s0_ > 0.0f ? static_cast<int>(width_ / s0_) : width_;
    const int h = s0_ > 0.0f ? static_cast<int>(height_ / s0_) : height_;
    if (width) *width = w;
    if (height) *height = h;
}

void PlatformWindowWayland::GetPhysicalSize(int *width, int *height) const {
    // swapchain 口径：currentExtent 未定义时 Vulkan 用此初始 extent
    if (width) *width = width_;
    if (height) *height = height_;
}

float PlatformWindowWayland::GetDpiScale() const {
    auto *d = static_cast<const WaylandImpl *>(impl_);
    return d ? static_cast<float>(d->scale) : 1.0f;
}

void PlatformWindowWayland::GetDesignSize(int *width, int *height) const {
    if (width) *width = designWidth_;
    if (height) *height = designHeight_;
}

void PlatformWindowWayland::GetScreenWorkArea(int *width, int *height) {
    auto *d = static_cast<WaylandImpl *>(impl_);
    const int w = (d && d->outputW > 0) ? d->outputW : 1920;
    const int h = (d && d->outputH > 0) ? d->outputH : 1080;
    if (width) *width = w;
    if (height) *height = h;
}

bool PlatformWindowWayland::LockBackBuffer(void **pixels, int *stride) {
    (void)pixels;
    (void)stride;
    return false;    // 无软件位图路径：呈现始终经 Vulkan WSI
}

void PlatformWindowWayland::UnlockBackBuffer() {}

void PlatformWindowWayland::Present() {}    // Vulkan WSI 自行呈现；平台层无动作

void *PlatformWindowWayland::GetNativeHandle() const {
    auto *d = static_cast<const WaylandImpl *>(impl_);
    return d ? d->surface : nullptr;
}

void PlatformWindowWayland::PollEvents() {
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (!d || !d->display) return;
    // 非阻塞收包：prepare_read 失败说明渲染线程正在读同一连接——退化为
    // dispatch_pending，不抢 fd（Vulkan WSI 有自己的 event queue）
    wl_display_dispatch_pending(d->display);
    if (wl_display_prepare_read(d->display) != 0) {
        wl_display_dispatch_pending(d->display);
        if (d->decor) libdecor_dispatch(d->decor, 0);
        wl_display_flush(d->display);    // dispatch 期间的出站请求随发随清（见下）
        flushResizeEvent(d);
        return;
    }
    wl_display_flush(d->display);
    pollfd pfd{d->display ? wl_display_get_fd(d->display) : -1, POLLIN, 0};
    if (pfd.fd >= 0 && poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN)) {
        wl_display_read_events(d->display);
    } else {
        wl_display_cancel_read(d->display);
    }
    wl_display_dispatch_pending(d->display);
    // core-only 时是内置 fallback（默认队列），此调用幂等；若环境里存在
    // 插件则保证其私有队列也被清空（visibility=false 不会绘制装饰）
    if (d->decor) libdecor_dispatch(d->decor, 0);
    // dispatch 期间产生的出站请求（ack_configure / frame_commit / move /
    // resize / set_maximized）必须在返回前发出：阻塞式主循环的 poll 不再有
    // 周期性 flush 兜底，滞留请求会让“双击标题栏最大化 / 拖拽启动”等依赖
    // 合成器应答的操作卡到下一次输入才生效。EAGAIN（缓冲满）忽略，下轮重试。
    wl_display_flush(d->display);
    flushResizeEvent(d);
}

void PlatformWindowWayland::WaitEvents() {
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (!d || !d->display) return;
    if (d->decor) {
        if (libdecor_dispatch(d->decor, -1) < 0) {
            Log::error("PlatformWindowWayland: libdecor_dispatch 失败");
            return;
        }
        wl_display_dispatch_pending(d->display);
    } else if (wl_display_dispatch(d->display) < 0) {
        Log::error("PlatformWindowWayland: wl_display_dispatch 失败");
    }
    flushResizeEvent(d);
}

int PlatformWindowWayland::BeginBlockingPoll(bool *readHeld) {
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (readHeld) *readHeld = false;
    if (!d || !d->display) return -1;
    d->blockingReadHeld = false;
    const int fd = wl_display_get_fd(d->display);
    // libwayland 读协议：同一时刻仅一个读者。抢不到说明渲染线程（Vulkan
    // WSI）在读——fd 照常返回参与 poll，但主循环不得无限阻塞（WSI 读到的
    // 主队列事件会滞留在默认队列而 fd 不再可读，靠短超时兜底分发）
    if (wl_display_prepare_read(d->display) == 0) {
        d->blockingReadHeld = true;
        if (readHeld) *readHeld = true;
    }
    return fd;
}

void PlatformWindowWayland::FinishBlockingPoll(bool fdReadable) {
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (!d || !d->display) return;
    if (d->blockingReadHeld) {
        d->blockingReadHeld = false;
        if (fdReadable) {
            // 出错（POLLERR/HUP）也走 read_events：让 display 进入错误态，
            // 上层据 revents 判定退出；否则悬着读权会卡死后续收包
            wl_display_read_events(d->display);
        } else {
            wl_display_cancel_read(d->display);
        }
    }
}

void PlatformWindowWayland::SetDecoration(WindowDecoration decoration) {
    // 单一无边框实现：不区分 Normal/Borderless/Transparent，标题栏一律自绘
    decoration_ = decoration;
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (d && d->frame) {
        libdecor_frame_set_visibility(d->frame, false);
        d->frameVisible = false;
    }
}

void PlatformWindowWayland::SetDragRegions(const std::vector<DragRegion> &regions) {
    dragRegions_ = regions;
}

void PlatformWindowWayland::SetShape(const std::vector<std::pair<int, int>> &polygon) {
    (void)polygon;    // wl_region 只能矩形/区域；任意多边形遮罩暂不支持
}

void PlatformWindowWayland::SetShapeMask(const std::uint8_t *maskData, int width, int height) {
    (void)maskData;
    (void)width;
    (void)height;
}

void PlatformWindowWayland::SetResizable(bool resizable) {
    resizable_ = resizable;
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (!d || !d->frame) return;
    if (!resizable) {
        libdecor_frame_unset_capabilities(d->frame, static_cast<libdecor_capabilities>(LIBDECOR_ACTION_RESIZE));
        libdecor_frame_set_min_content_size(d->frame, d->logicalW, d->logicalH);
        libdecor_frame_set_max_content_size(d->frame, d->logicalW, d->logicalH);
    } else {
        libdecor_frame_set_capabilities(d->frame, static_cast<libdecor_capabilities>(LIBDECOR_ACTION_RESIZE));
        libdecor_frame_set_min_content_size(d->frame, 0, 0);
        libdecor_frame_set_max_content_size(d->frame, 0, 0);
    }
}

void PlatformWindowWayland::MinimizeWindow() {
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (d && d->frame) libdecor_frame_set_minimized(d->frame);
}

void PlatformWindowWayland::MaximizeWindow() {
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (d && d->frame) libdecor_frame_set_maximized(d->frame);
}

void PlatformWindowWayland::RestoreWindow() {
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (d && d->frame) libdecor_frame_unset_maximized(d->frame);
}

bool PlatformWindowWayland::IsWindowMaximized() const {
    auto *d = static_cast<const WaylandImpl *>(impl_);
    return d && d->maximized;
}

void PlatformWindowWayland::CloseWindow() {
    // 等价点关闭按钮：走 WindowClose 生命周期（Application 统一处理），不直接销毁
    emit(RawEvent{.device = RawEvent::Device::Window, .action = RawEvent::Action::WindowClose});
}

void PlatformWindowWayland::SetRawEventCallback(RawEventCallback callback) {
    rawCallback_ = std::move(callback);
}

void PlatformWindowWayland::emit(const RawEvent &event) {
    if (rawCallback_) rawCallback_(event);
}

void PlatformWindowWayland::recomputeScale() {
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (!d) {
        s0_ = 1.0f;
        return;
    }
    // 统一 density 模型：S₀ = 合成器 wl_output scale（物理 ÷ 逻辑）。
    // 逻辑尺寸 = 设计稿，物理 = 设计稿 × scale——480×800 屏（scale=1）
    // 即 1:1 满屏，与 Android dp / 鸿蒙 vp 同口径。
    s0_ = d->scale > 0 ? static_cast<float>(d->scale) : 1.0f;
}
