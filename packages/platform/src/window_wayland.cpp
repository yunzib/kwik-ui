// PlatformWindowWayland — libdecor-0 核心 + wl_seat 输入 + evdev 键码/US 文本。
//
// 窗口统一无边框：libdecor 核心管理 xdg_surface/xdg_toplevel 与
// move/resize/minimize/maximize 交互，但不加载任何装饰插件——标题栏
// 由应用自绘（SetDragRegions 声明拖拽区，后端翻译成 libdecor_frame_move/
// resize）。呈现走 Vulkan WSI：GetNativeHandle 交出 wl_surface*。
// 尺寸契约与 win32 后端一致：物理客户区 = 设计稿 × S（density 模型：
// S = 有效缩放（wp_fractional_scale_v1.preferred_scale ÷ 120，缺扩展回退
// wl_output 整数 scale），物理 ÷ 逻辑），GetSize 返回 物理 ÷ S 的逻辑尺寸；
// libdecor configure 给的是逻辑尺寸，物理 = round(逻辑 × 有效缩放)，分数路径
// 经 wp_viewport 映射回逻辑尺寸（buffer_scale 固定 1）。
// 光标：wp_cursor_shape_v1 枚举光标；悬停形状由 SetCursorShape 下发，窗口
// 边缘缩放形状优先（合成器缺该扩展时回落默认箭头）。
module;

#include <errno.h>
#include <libdecor-0/libdecor.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wayland-client.h>

#include "cursor-shape-v1-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "input_evdev.h"    // evdev→VK/文本键表（DRM 后端共用，见该头注释）
#include "text-input-unstable-v3-client-protocol.h"
#include "viewporter-client-protocol.h"

module kwik.platform.wayland_window;

import kwik.platform.window;
import kwik.event;
import kwik.core.types;    // Point（多指触点位置表）
import kwik.core.input_session;    // TextInputTraits（系统 IME 契约）
import kwik.core.log;
import std;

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

    int outputW = 0;      // 当前输出模式物理宽（0 = 未收到 mode 事件）
    int outputH = 0;
    int outputScale = 1;  // wl_output 整数 scale（无分数扩展 / preferred 到达前回退）
    float fractionalScaleFactor = 1.0f;    // wp_fractional_scale_v1.preferred_scale ÷ 120
    bool fractionalActive = false;   // 已收到 preferred_scale：启用 wp_viewport 分数路径
    int logicalW = 0;     // libdecor configure 逻辑宽
    int logicalH = 0;

    // ── 分数缩放（wp_fractional_scale_v1 + wp_viewporter）──
    wp_fractional_scale_manager_v1 *fractionalScaleManager = nullptr;
    wp_fractional_scale_v1 *fractionalScale = nullptr;
    wp_viewporter *viewporter = nullptr;
    wp_viewport *viewport = nullptr;

    // ── 光标形状（wp_cursor_shape_v1）──
    wp_cursor_shape_manager_v1 *cursorShapeManager = nullptr;
    wp_cursor_shape_device_v1 *cursorShapeDevice = nullptr;    ///< 绑定 pointer 的光标设备
    std::uint32_t pointerEnterSerial = 0;       ///< 最近 wl_pointer.enter serial（set_shape 凭证）
    CursorShape hoverCursorShape = CursorShape::Default;    ///< 框架悬停链下发的形状
    std::uint32_t edgeCursorShape = 0;          ///< 窗口边缘缩放形状（0 = 无，优先于悬停形状）
    std::uint32_t appliedCursorShape = 0;       ///< 已下发 shape（去重；0 = 未下发）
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
    bool pointerButtonDown = false;    // 任一映射按钮按下（pointerLeave 合成取消用）
    // wl_pointer.frame 轴聚合：axis / axis_discrete 同帧合并为一条 Scroll，
    // 离散值优先（v5+ 同帧双发不再重复滚动；deltaMode=Line 归一）
    float axisContinuousX = 0.0f, axisContinuousY = 0.0f;
    float axisDiscreteX = 0.0f, axisDiscreteY = 0.0f;
    bool axisHasContinuousX = false, axisHasContinuousY = false;
    bool axisHasDiscreteX = false, axisHasDiscreteY = false;
    std::unordered_map<std::int32_t, Point> touches;    // 多点触控活跃触点（id → 物理 px）

    double pointerX = 0.0;    // surface-local 逻辑坐标
    double pointerY = 0.0;

    // ── 自绘标题栏交互（对齐 win32 HTCAPTION / 边缘缩放语义）──
    bool titlebarPress = false;            ///< 本次按下已被标题栏/边缘吞掉，release 同吞
    bool pendingMove = false;              ///< 等移动超过阈值再启动合成器 move
    std::uint32_t pendingMoveSerial = 0;
    bool dragPressValid = false;           ///< 上一次按下在拖拽区（双击判定依据）
    std::chrono::steady_clock::time_point lastDragPressTime{};
    double lastDragPressX = 0.0;
    double lastDragPressY = 0.0;

    // ── 剪贴板（wl_data_device_manager 核心协议，绑定版本 ≤3）──
    wl_data_device_manager *dataDeviceManager = nullptr;
    wl_data_device *dataDevice = nullptr;          ///< 绑定 seat 的数据设备（selection 事件入口）
    wl_data_source *selectionSource = nullptr;     ///< 本进程持有 selection 时的数据源（serve send）
    std::string clipboardText;                     ///< 本进程 selection 的 UTF-8 文本
    std::unordered_map<std::string, std::string> clipboardCustom;    ///< 自定义格式（mime→字节）
    wl_data_offer *selectionOffer = nullptr;       ///< 其他客户端 selection 的 offer（读路径）
    std::unordered_map<wl_data_offer *, std::vector<std::string>> offerMimes;    ///< offer → 声明 mime
    std::uint32_t lastInputSerial = 0;             ///< 最近输入事件 serial（set_selection 触发凭证）

    // ── 系统 IME（zwp_text_input_v3）──
    zwp_text_input_manager_v3 *textInputManager = nullptr;
    zwp_text_input_v3 *textInput = nullptr;
    bool imeSurfaceEntered = false;     ///< text-input.enter 已到达（本 surface 持有文本输入焦点）
    bool imeDesiredActive = false;      ///< 框架要求启用（ShowKeyboard 且焦点在可编辑控件）
    bool imeEnabled = false;            ///< 已向合成器提交 enable（尚未 disable/leave）
    bool imeStateDirty = false;         ///< 有待发送的状态（ShowKeyboard / IME 结算后）
    std::uint32_t imeCommitsSent = 0;   ///< 已发 commit 计数（done.serial 对齐）
    std::uint32_t imeDoneSerial = 0;    ///< 最近一次 done.serial
    std::string imeText;                ///< 镜像最终文本（不含 preedit）
    std::size_t imeSelectionStart = 0;  ///< 选区锚点（UTF-8 字节）
    std::size_t imeSelectionEnd = 0;    ///< 选区活动端/光标（UTF-8 字节）
    TextInputCaretRect imeCaretRect{};  ///< 光标矩形（窗口逻辑坐标，候选窗定位）
    TextInputType imeInputType = TextInputType::Text;
    bool imeMultiline = false;
    bool imeCauseOther = false;         ///< true=下次 cause 为 other，false=input_method
    // done 前暂存的 IME 事件（协议双缓冲，在 done 时按顺序结算）
    std::string imePendingCommit;
    bool imeHasPendingCommit = false;
    std::uint32_t imePendingDeleteBefore = 0;
    std::uint32_t imePendingDeleteAfter = 0;
    bool imeHasPendingDelete = false;

    /// 事件交付：RawEvent 时间戳空缺时补毫秒；回调空则静默丢弃
    void send(RawEvent event) {
        // timestamp 由 EventRouter::feedRawEvent 统一补当前毫秒；平台层不重复取钟
        owner->emit(event);
    }

    /// 系统 IME 最终文本回送（焦点编辑器经 EventTarget::applyImeText 消费）
    void notifyImeText(const std::string &text, std::size_t start, std::size_t end, bool changed) {
        if (owner && owner->imeCallback_) owner->imeCallback_(text, start, end, changed);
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

    /// 当前有效缩放：分数路径取 preferred_scale，否则回退 wl_output 整数 scale
    float effectiveScale() const {
        if (fractionalActive && fractionalScaleFactor > 0.0f) return fractionalScaleFactor;
        return static_cast<float>(outputScale > 0 ? outputScale : 1);
    }

    /// 分数路径下同步 wp_viewport 目标尺寸（逻辑尺寸；buffer 为物理像素）
    void applyViewportDestination() {
        if (fractionalActive && viewport && logicalW > 0 && logicalH > 0) {
            wp_viewport_set_destination(viewport, logicalW, logicalH);
        }
    }

    /// 逻辑尺寸 → 物理客户区（configure 回调与 Create 初始化共用；半值远离零取整）
    void applyLogicalSize(int w, int h) {
        if (w <= 0 || h <= 0) return;
        logicalW = w;
        logicalH = h;
        const float s = effectiveScale();
        owner->width_ = std::max(1, static_cast<int>(std::lround(w * s)));
        owner->height_ = std::max(1, static_cast<int>(std::lround(h * s)));
        applyViewportDestination();
    }

    /// 缩放变化（preferred_scale / output scale）：同步 buffer_scale、物理尺寸、
    /// viewport 目标与 S₀；物理像素变化时挂合并 resize 事件供运行时重建 swapchain
    void applyScaleChange() {
        const int oldW = owner->width_;
        const int oldH = owner->height_;
        if (surface) {
            // 分数路径协议要求 buffer_scale 保持 1；整数回退用 wl_output scale
            const int bs = fractionalActive ? 1 : (outputScale > 0 ? outputScale : 1);
            wl_surface_set_buffer_scale(surface, bs);
        }
        if (logicalW > 0 && logicalH > 0) {
            const float s = effectiveScale();
            owner->width_ = std::max(1, static_cast<int>(std::lround(logicalW * s)));
            owner->height_ = std::max(1, static_cast<int>(std::lround(logicalH * s)));
        }
        applyViewportDestination();
        owner->recomputeScale();
        if (configured && (owner->width_ != oldW || owner->height_ != oldH)) {
            resizeEventPending = true;
            resizeEventW = owner->width_;
            resizeEventH = owner->height_;
        }
    }

    // 监听回调是自由函数（非 WaylandImpl 成员），经下列门面访问 private 状态
    int physicalWidth() const { return owner->width_; }
    int physicalHeight() const { return owner->height_; }
    bool resizable() const { return owner->resizable_; }
    const std::vector<DragRegion> &dragRegions() const { return owner->dragRegions_; }
    void recalcScale() { owner->recomputeScale(); }
};

// ============================================================================
// 键码映射：evdev keycode → 语义键码 + US 布局文本
// （RawEvent 全库口径见 win32 WndProc；不做 IME/布局切换，首版够用）
// 表体与 xkb 翻译槽在 input_evdev.h——DRM 后端共用同一份
// ============================================================================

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

/// 窗口边缘缩放 → wp_cursor_shape_v1 形状（0 = 无边缘）
std::uint32_t edgeToCursorShape(libdecor_resize_edge edge) {
    switch (edge) {
    case LIBDECOR_RESIZE_EDGE_TOP: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_N_RESIZE;
    case LIBDECOR_RESIZE_EDGE_BOTTOM: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_S_RESIZE;
    case LIBDECOR_RESIZE_EDGE_LEFT: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_W_RESIZE;
    case LIBDECOR_RESIZE_EDGE_RIGHT: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_E_RESIZE;
    case LIBDECOR_RESIZE_EDGE_TOP_LEFT: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NW_RESIZE;
    case LIBDECOR_RESIZE_EDGE_TOP_RIGHT: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NE_RESIZE;
    case LIBDECOR_RESIZE_EDGE_BOTTOM_LEFT: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_SW_RESIZE;
    case LIBDECOR_RESIZE_EDGE_BOTTOM_RIGHT: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_SE_RESIZE;
    default: return 0;
    }
}

/// 框架悬停形状 → wp_cursor_shape_v1 形状（Default 映射 default）
std::uint32_t cursorShapeValue(CursorShape shape) {
    switch (shape) {
    case CursorShape::Pointer: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER;
    case CursorShape::Text: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT;
    case CursorShape::Move: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_MOVE;
    case CursorShape::ResizeH: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_EW_RESIZE;
    case CursorShape::ResizeV: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NS_RESIZE;
    case CursorShape::NotAllowed: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NOT_ALLOWED;
    default: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT;
    }
}

/// 下发当前有效光标形状（边缘缩放 > 框架悬停；需最新 pointer enter serial）
void applyCursorShape(WaylandImpl *d) {
    if (!d || !d->cursorShapeDevice || d->pointerEnterSerial == 0) return;
    const std::uint32_t shape =
        d->edgeCursorShape != 0 ? d->edgeCursorShape : cursorShapeValue(d->hoverCursorShape);
    if (shape == d->appliedCursorShape) return;
    d->appliedCursorShape = shape;
    wp_cursor_shape_device_v1_set_shape(d->cursorShapeDevice, d->pointerEnterSerial, shape);
}

/// 按当前指针位置刷新边缘缩放光标（未在边缘时回落框架悬停形状）
void updateEdgeCursorShape(WaylandImpl *d) {
    if (!d) return;
    libdecor_resize_edge edge = LIBDECOR_RESIZE_EDGE_NONE;
    if (d->frame && d->seat && !d->maximized && d->resizable()) {
        edge = resizeEdgeAt(d, d->pointerX, d->pointerY);
    }
    d->edgeCursorShape = edgeToCursorShape(edge);
    applyCursorShape(d);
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
    updateEdgeCursorShape(d);    // 最大化/尺寸变化后边缘命中区与光标同步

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
    if (!d) return;
    const int next = factor > 0 ? factor : 1;
    if (next == d->outputScale) return;
    d->outputScale = next;
    if (!d->fractionalActive) d->applyScaleChange();    // 分数路径以 preferred_scale 为准
}

static const wl_output_listener kOutputListener = {outputGeometry, outputMode, outputDone, outputScale};

// ============================================================================
// wp_fractional_scale_v1 — 合成器建议的分数缩放（单位 1/120）
// ============================================================================
static void fractionalPreferredScale(void *data, wp_fractional_scale_v1 *, std::uint32_t scale) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (!d || scale == 0) return;
    d->fractionalActive = true;
    d->fractionalScaleFactor = static_cast<float>(scale) / 120.0f;
    d->applyScaleChange();
}
static const wp_fractional_scale_v1_listener kFractionalScaleListener = {fractionalPreferredScale};

// ============================================================================
// wl_pointer — 鼠标移动/按键/滚轮（surface-local 逻辑坐标 × 有效缩放 = 物理）
// ============================================================================
static void pointerEnter(void *data, wl_pointer *, std::uint32_t serial, wl_surface *, wl_fixed_t sx,
                         wl_fixed_t sy) {
    auto *d = static_cast<WaylandImpl *>(data);
    d->lastInputSerial = serial;
    d->pointerX = wl_fixed_to_double(sx);
    d->pointerY = wl_fixed_to_double(sy);
    // 光标：set_shape 的 serial 必须匹配最新 enter；进入时强制重发一次形状
    d->pointerEnterSerial = serial;
    d->appliedCursorShape = 0;
    updateEdgeCursorShape(d);
    RawEvent e;
    e.device = RawEvent::Device::Mouse;
    e.action = RawEvent::Action::Move;
    e.x = static_cast<float>(d->pointerX * d->effectiveScale());
    e.y = static_cast<float>(d->pointerY * d->effectiveScale());
    d->send(e);
}
static void pointerLeave(void *data, wl_pointer *, std::uint32_t, wl_surface *) {
    auto *d = static_cast<WaylandImpl *>(data);
    // 离开后失去 set_shape 凭证；下次 enter 重新下发形状
    d->pointerEnterSerial = 0;
    d->edgeCursorShape = 0;
    d->appliedCursorShape = 0;
    // 持键离开 surface（合成器夺走隐式抓取等）：合成 PointerCancel 收尾拖拽态
    if (d->pointerButtonDown) {
        d->pointerButtonDown = false;
        RawEvent e;
        e.device = RawEvent::Device::Mouse;
        e.action = RawEvent::Action::Cancel;
        e.pointerId = 0;
        e.button = 1;
        e.x = static_cast<float>(d->pointerX * d->effectiveScale());
        e.y = static_cast<float>(d->pointerY * d->effectiveScale());
        d->send(e);
    }
    // 离开即清轴聚合尾部，避免陈旧帧在归来后补发
    d->axisContinuousX = d->axisContinuousY = 0.0f;
    d->axisDiscreteX = d->axisDiscreteY = 0.0f;
    d->axisHasContinuousX = d->axisHasContinuousY = false;
    d->axisHasDiscreteX = d->axisHasDiscreteY = false;
}
static void pointerMotion(void *data, wl_pointer *, std::uint32_t, wl_fixed_t sx, wl_fixed_t sy) {
    auto *d = static_cast<WaylandImpl *>(data);
    d->pointerX = wl_fixed_to_double(sx);
    d->pointerY = wl_fixed_to_double(sy);
    updateEdgeCursorShape(d);    // 移入/移出 6px 边缘带时切换缩放光标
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
    e.x = static_cast<float>(d->pointerX * d->effectiveScale());
    e.y = static_cast<float>(d->pointerY * d->effectiveScale());
    d->send(e);
}
static void pointerButton(void *data, wl_pointer *, std::uint32_t serial, std::uint32_t, std::uint32_t button,
                          std::uint32_t state) {
    auto *d = static_cast<WaylandImpl *>(data);
    d->lastInputSerial = serial;    // 点击触发复制/粘贴时 set_selection 需携带该 serial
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
    e.x = static_cast<float>(d->pointerX * d->effectiveScale());
    e.y = static_cast<float>(d->pointerY * d->effectiveScale());
    e.button = btn;
    d->pointerButtonDown = state == WL_POINTER_BUTTON_STATE_PRESSED;
    d->send(e);
}
static void pointerAxis(void *data, wl_pointer *pointer, std::uint32_t, std::uint32_t axis, wl_fixed_t value) {
    auto *d = static_cast<WaylandImpl *>(data);
    // 原生轴线约 10/格；归一到 ±1/格（Line 单位）。符号与 win32/applyScroll 同号：
    // wl axis 正=下/右滚 → scrollY/scrollX 负=偏移增大；v5+ 聚合到 pointerFrame 发一条
    const float steps = static_cast<float>(-wl_fixed_to_double(value) / 10.0);
    if (wl_proxy_get_version(reinterpret_cast<wl_proxy *>(pointer)) < 5) {
        // 旧协议无 frame 事件：逐轴立即交付（保持单轴行为）
        RawEvent e;
        e.device = RawEvent::Device::Mouse;
        e.action = RawEvent::Action::Scroll;
        e.deltaMode = ScrollDeltaMode::Line;
        if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL) e.scrollY = steps;
        else if (axis == WL_POINTER_AXIS_HORIZONTAL_SCROLL) e.scrollX = steps;
        else return;
        e.x = static_cast<float>(d->pointerX * d->effectiveScale());
        e.y = static_cast<float>(d->pointerY * d->effectiveScale());
        if (e.scrollX != 0.0f || e.scrollY != 0.0f) d->send(e);
        return;
    }
    if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL) {
        d->axisContinuousY += steps;
        d->axisHasContinuousY = true;
    } else if (axis == WL_POINTER_AXIS_HORIZONTAL_SCROLL) {
        d->axisContinuousX += steps;
        d->axisHasContinuousX = true;
    }
}
static void pointerFrame(void *data, wl_pointer *) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (!d->axisHasContinuousX && !d->axisHasContinuousY && !d->axisHasDiscreteX && !d->axisHasDiscreteY) return;
    // 每轴离散值优先（v5+ 同帧给 axis + axis_discrete，离散更稳），否则用连续值
    RawEvent e;
    e.device = RawEvent::Device::Mouse;
    e.action = RawEvent::Action::Scroll;
    e.deltaMode = ScrollDeltaMode::Line;
    e.scrollX = d->axisHasDiscreteX ? d->axisDiscreteX : d->axisContinuousX;
    e.scrollY = d->axisHasDiscreteY ? d->axisDiscreteY : d->axisContinuousY;
    e.x = static_cast<float>(d->pointerX * d->effectiveScale());
    e.y = static_cast<float>(d->pointerY * d->effectiveScale());
    d->axisContinuousX = d->axisContinuousY = 0.0f;
    d->axisDiscreteX = d->axisDiscreteY = 0.0f;
    d->axisHasContinuousX = d->axisHasContinuousY = false;
    d->axisHasDiscreteX = d->axisHasDiscreteY = false;
    if (e.scrollX != 0.0f || e.scrollY != 0.0f) d->send(e);
}
static void pointerAxisSource(void *, wl_pointer *, std::uint32_t) {
    // 轴来源（wheel/finger/continuous）：当前统一归一到 Line 单位，不区分
}
static void pointerAxisStop(void *data, wl_pointer *, std::uint32_t, std::uint32_t axis) {
    // stop 仅表示该轴一次手势结束（pointerFrame 已交付增量），清对应轴缓存防残留
    auto *d = static_cast<WaylandImpl *>(data);
    if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL) {
        d->axisContinuousY = 0.0f;
        d->axisHasContinuousY = false;
        d->axisHasDiscreteY = false;
    } else if (axis == WL_POINTER_AXIS_HORIZONTAL_SCROLL) {
        d->axisContinuousX = 0.0f;
        d->axisHasContinuousX = false;
        d->axisHasDiscreteX = false;
    }
}
static void pointerAxisDiscrete(void *data, wl_pointer *, std::uint32_t axis, std::int32_t discrete) {
    // v5+ 离散格数：同帧聚合，frame 时覆盖该轴连续值（Wheel 正=下/右 → 负载体）
    auto *d = static_cast<WaylandImpl *>(data);
    if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL) {
        d->axisDiscreteY += static_cast<float>(-discrete);
        d->axisHasDiscreteY = true;
    } else if (axis == WL_POINTER_AXIS_HORIZONTAL_SCROLL) {
        d->axisDiscreteX += static_cast<float>(-discrete);
        d->axisHasDiscreteX = true;
    }
}

static const wl_pointer_listener kPointerListener = {pointerEnter,      pointerLeave,      pointerMotion,
                                                     pointerButton,     pointerAxis,       pointerFrame,
                                                     pointerAxisSource, pointerAxisStop,   pointerAxisDiscrete};

// ============================================================================
// wl_keyboard — evdev 键码 → 语义键码/文本（经 input_evdev 翻译槽；修饰位由 modifiers 事件维护）
// ============================================================================
static void keyboardKeymap(void *, wl_keyboard *, std::uint32_t, std::int32_t fd, std::uint32_t) {
    // 首版用内置 US 键表（kwik_evdev::translate），不解析 keymap；fd 必须关闭否则泄漏。
    // xkb 布局接入点：解析 keymap 后经 kwik_evdev::setTranslator 安装翻译器即可覆盖默认表。
    if (fd >= 0) close(fd);
}
static void keyboardEnter(void *data, wl_keyboard *, std::uint32_t serial, wl_surface *, wl_array *) {
    auto *d = static_cast<WaylandImpl *>(data);
    d->lastInputSerial = serial;
    RawEvent e;
    e.device = RawEvent::Device::Window;
    e.action = RawEvent::Action::WindowFocusIn;
    d->send(e);
}
static void keyboardLeave(void *data, wl_keyboard *, std::uint32_t, wl_surface *) {
    auto *d = static_cast<WaylandImpl *>(data);
    // 失焦后 selection offer 失效（协议：有效至失焦）；回焦时合成器会重发 selection 事件
    if (d->selectionOffer) {
        d->offerMimes.erase(d->selectionOffer);
        wl_data_offer_destroy(d->selectionOffer);
        d->selectionOffer = nullptr;
    }
    RawEvent e;
    e.device = RawEvent::Device::Window;
    e.action = RawEvent::Action::WindowFocusOut;
    d->send(e);
}
static void keyboardKey(void *data, wl_keyboard *, std::uint32_t serial, std::uint32_t, std::uint32_t key,
                        std::uint32_t state) {
    auto *d = static_cast<WaylandImpl *>(data);
    d->lastInputSerial = serial;    // Ctrl+C/V 等按键触发 set_selection 的 serial 凭证
    const bool pressed = state == WL_KEYBOARD_KEY_STATE_PRESSED;
    const std::uint32_t mods = d->modBits();
    const auto tr = kwik_evdev::translate(key, mods, d->capsLock);

    RawEvent e;
    e.device = RawEvent::Device::Keyboard;
    e.action = pressed ? RawEvent::Action::KeyDown : RawEvent::Action::KeyUp;
    e.keyCode = tr.keyCode;
    e.modifiers = mods;
    if (e.keyCode != 0) d->send(e);

    // 文本输入由翻译槽产出（默认 US 表；Ctrl/Alt 组合与 Caps/Shift 折算在槽内处理）
    if (pressed && tr.charCode != 0) {
        RawEvent t;
        t.device = RawEvent::Device::Keyboard;
        t.action = RawEvent::Action::TextInput;
        t.charCode = tr.charCode;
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
// wl_touch — 多点触控：每触点按 id 独立追踪（physical px = surface-local × 有效缩放），
// 同帧逐点 Down/Move/Up；cancel 对全部活跃触点逐个发 Cancel（PointerCancel 收口）。
// ============================================================================
static void touchDown(void *data, wl_touch *, std::uint32_t serial, std::uint32_t, wl_surface *, std::int32_t id,
                      wl_fixed_t sx, wl_fixed_t sy) {
    auto *d = static_cast<WaylandImpl *>(data);
    d->lastInputSerial = serial;
    const Point pt{static_cast<float>(wl_fixed_to_double(sx) * d->effectiveScale()),
                   static_cast<float>(wl_fixed_to_double(sy) * d->effectiveScale())};
    d->touches[id] = pt;
    RawEvent e;
    e.device = RawEvent::Device::Touch;
    e.action = RawEvent::Action::Down;
    e.x = pt.x;
    e.y = pt.y;
    e.pointerId = static_cast<std::uint32_t>(id);
    e.button = 1;    // 触摸视为左键（与 Android 同口径）
    e.pressure = 1.0f;
    d->send(e);
}
static void touchUp(void *data, wl_touch *, std::uint32_t, std::uint32_t, std::int32_t id) {
    auto *d = static_cast<WaylandImpl *>(data);
    auto it = d->touches.find(id);
    if (it == d->touches.end()) return;
    const Point pt = it->second;
    d->touches.erase(it);
    RawEvent e;
    e.device = RawEvent::Device::Touch;
    e.action = RawEvent::Action::Up;
    e.x = pt.x;
    e.y = pt.y;
    e.pointerId = static_cast<std::uint32_t>(id);
    e.button = 1;
    e.pressure = 0.0f;
    d->send(e);
}
static void touchMotion(void *data, wl_touch *, std::uint32_t, std::int32_t id, wl_fixed_t sx, wl_fixed_t sy) {
    auto *d = static_cast<WaylandImpl *>(data);
    auto it = d->touches.find(id);
    if (it == d->touches.end()) return;
    const Point pt{static_cast<float>(wl_fixed_to_double(sx) * d->effectiveScale()),
                   static_cast<float>(wl_fixed_to_double(sy) * d->effectiveScale())};
    it->second = pt;
    RawEvent e;
    e.device = RawEvent::Device::Touch;
    e.action = RawEvent::Action::Move;
    e.x = pt.x;
    e.y = pt.y;
    e.pointerId = static_cast<std::uint32_t>(id);
    e.button = 1;
    e.pressure = 1.0f;
    d->send(e);
}
static void touchFrame(void *, wl_touch *) {}
static void touchCancel(void *data, wl_touch *) {
    auto *d = static_cast<WaylandImpl *>(data);
    for (const auto &[id, pt] : d->touches) {
        RawEvent e;
        e.device = RawEvent::Device::Touch;
        e.action = RawEvent::Action::Cancel;
        e.x = pt.x;
        e.y = pt.y;
        e.pointerId = static_cast<std::uint32_t>(id);
        e.button = 1;
        d->send(e);
    }
    d->touches.clear();
}
static const wl_touch_listener kTouchListener = {touchDown, touchUp, touchMotion, touchFrame, touchCancel};

// ============================================================================
// wl_data_device_manager — 剪贴板（selection 读写；drag-and-drop 不接）
// ============================================================================
static const char *kClipboardTextMime = "text/plain;charset=utf-8";
static const char *kClipboardPlainMime = "text/plain";

/// wl_data_offer 声明的 mime 列表（data_offer 先到，selection/enter 随后引用同一 offer）
static void dataOfferMime(void *data, wl_data_offer *offer, const char *mime) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (!d || !offer || !mime) return;
    auto &list = d->offerMimes[offer];
    if (std::find(list.begin(), list.end(), mime) == list.end()) list.emplace_back(mime);
}
static void dataOfferSourceActions(void *, wl_data_offer *, std::uint32_t) {}
static void dataOfferAction(void *, wl_data_offer *, std::uint32_t) {}
static const wl_data_offer_listener kDataOfferListener = {dataOfferMime, dataOfferSourceActions, dataOfferAction};

static void dataDeviceDataOffer(void *data, wl_data_device *, wl_data_offer *id) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (!d || !id) return;
    d->offerMimes[id].clear();
    wl_data_offer_add_listener(id, &kDataOfferListener, d);
}
/// 拖放（DnD）不接：enter 到的 offer 立即释放，其余事件 no-op
static void dataDeviceEnter(void *data, wl_data_device *, std::uint32_t, wl_surface *, wl_fixed_t, wl_fixed_t,
                            wl_data_offer *id) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (d && id) d->offerMimes.erase(id);
    if (id) wl_data_offer_destroy(id);
}
static void dataDeviceLeave(void *, wl_data_device *) {}
static void dataDeviceMotion(void *, wl_data_device *, std::uint32_t, wl_fixed_t, wl_fixed_t) {}
static void dataDeviceDrop(void *, wl_data_device *) {}
static void dataDeviceSelection(void *data, wl_data_device *, wl_data_offer *id) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (!d) return;
    // 新 selection 到达：旧 offer 必须销毁（协议要求）；id==NULL 表示 selection 被清空
    if (d->selectionOffer) {
        d->offerMimes.erase(d->selectionOffer);
        wl_data_offer_destroy(d->selectionOffer);
        d->selectionOffer = nullptr;
    }
    if (id) {
        d->selectionOffer = id;
        if (d->offerMimes.find(id) == d->offerMimes.end()) d->offerMimes[id] = {};
    }
}
static const wl_data_device_listener kDataDeviceListener = {
    dataDeviceDataOffer, dataDeviceEnter, dataDeviceLeave, dataDeviceMotion, dataDeviceDrop, dataDeviceSelection};

/// 把本进程 clipboard 内容写入目标给的 pipe（send 回调在事件派发线程内同步执行）
static void writeAllFd(int fd, const std::string &bytes) {
    const char *p = bytes.data();
    std::size_t left = bytes.size();
    while (left > 0) {
        const ssize_t n = ::write(fd, p, left);
        if (n > 0) {
            p += n;
            left -= static_cast<std::size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            break;    // 对端关闭/出错：放弃剩余字节
        }
    }
}
static void dataSourceTarget(void *, wl_data_source *, const char *) {}
static void dataSourceSend(void *data, wl_data_source *, const char *mime, std::int32_t fd) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (fd < 0) return;
    if (d && mime) {
        const std::string type = mime;
        if (type == kClipboardTextMime || type == kClipboardPlainMime || type == "UTF8_STRING") {
            writeAllFd(fd, d->clipboardText);
        } else {
            const auto it = d->clipboardCustom.find(type);
            if (it != d->clipboardCustom.end()) writeAllFd(fd, it->second);
        }
    }
    ::close(fd);
}
static void dataSourceCancelled(void *data, wl_data_source *source) {
    auto *d = static_cast<WaylandImpl *>(data);
    // selection 被其他客户端接管：释放本进程数据源（本地缓存留待下次 SetClipboardText 覆盖）
    if (d && d->selectionSource == source) {
        d->selectionSource = nullptr;
        wl_data_source_destroy(source);
    }
}
static void dataSourceDndVoid(void *, wl_data_source *) {}
static void dataSourceDndAction(void *, wl_data_source *, std::uint32_t) {}
static const wl_data_source_listener kDataSourceListener = {
    dataSourceTarget,
    dataSourceSend,
    dataSourceCancelled,
    dataSourceDndVoid,    // dnd_drop_performed（未接 DnD）
    dataSourceDndVoid,    // dnd_finished（未接 DnD）
    dataSourceDndAction,    // action（未接 DnD）
};

/// 首次同时具备 manager + seat 时创建 data_device（selection 事件接收者）
static void ensureDataDevice(WaylandImpl *d) {
    if (!d || !d->dataDeviceManager || !d->seat || d->dataDevice) return;
    d->dataDevice = wl_data_device_manager_get_data_device(d->dataDeviceManager, d->seat);
    if (d->dataDevice) wl_data_device_add_listener(d->dataDevice, &kDataDeviceListener, d);
}

/// 重建 selection 源：offer 文本 + 已累积的自定义格式，再 set_selection（需要最近输入 serial）
static bool publishSelection(WaylandImpl *d) {
    if (!d || !d->display || !d->dataDevice || !d->dataDeviceManager) return false;
    if (d->lastInputSerial == 0) return false;    // Wayland 要求触发输入事件的 serial 凭证
    wl_data_source *source = wl_data_device_manager_create_data_source(d->dataDeviceManager);
    if (!source) return false;
    wl_data_source_add_listener(source, &kDataSourceListener, d);
    wl_data_source_offer(source, kClipboardTextMime);
    wl_data_source_offer(source, kClipboardPlainMime);
    for (const auto &[mime, payload] : d->clipboardCustom) {
        (void)payload;
        wl_data_source_offer(source, mime.c_str());
    }
    wl_data_source *old = d->selectionSource;
    d->selectionSource = source;
    wl_data_device_set_selection(d->dataDevice, source, d->lastInputSerial);
    // set_selection 请求已排在旧源 destroy 之前：服务端先切换 selection 再销毁旧源
    if (old) wl_data_source_destroy(old);
    wl_display_flush(d->display);
    return true;
}

/// 读 pipe 直到 EOF（超时返回 false，避免 UI 线程被异常源无限阻塞）
static bool readPipeAll(int fd, std::string &out, int timeoutMs) {
    out.clear();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    char buf[4096];
    for (;;) {
        const auto leftMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                deadline - std::chrono::steady_clock::now()).count();
        if (leftMs <= 0) return false;
        pollfd p{fd, POLLIN, 0};
        const int pr = ::poll(&p, 1, static_cast<int>(leftMs));
        if (pr < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (pr == 0) return false;
        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n > 0) {
            out.append(buf, static_cast<std::size_t>(n));
            continue;
        }
        if (n == 0) return true;    // 写端关闭：数据完整
        if (errno == EINTR) continue;
        return false;
    }
}

/// 从当前 selection offer 读取指定 mime（必须已在 offer mime 列表中）
static bool readSelectionMime(WaylandImpl *d, const std::string &mime, std::string &out) {
    if (!d || !d->display || !d->selectionOffer || mime.empty()) return false;
    const auto &mimes = d->offerMimes[d->selectionOffer];
    if (std::find(mimes.begin(), mimes.end(), mime) == mimes.end()) return false;
    int fds[2] = {-1, -1};
    if (::pipe(fds) != 0) return false;
    wl_data_offer_receive(d->selectionOffer, mime.c_str(), fds[1]);
    // 先把 receive 请求（含 fd）发出再关写端；EAGAIN 时短轮询 flush 重试
    for (int i = 0; i < 20; ++i) {
        if (wl_display_flush(d->display) >= 0) break;
        if (errno != EAGAIN) break;
        pollfd pfd{wl_display_get_fd(d->display), POLLOUT, 0};
        if (::poll(&pfd, 1, 50) <= 0) break;
    }
    ::close(fds[1]);
    const bool ok = readPipeAll(fds[0], out, 1500);
    ::close(fds[0]);
    return ok;
}

// ============================================================================
// zwp_text_input_v3 — 系统 IME（提交 + 候选窗光标矩形；preedit 不内联绘制）
// ============================================================================
static void clearPendingImeEvents(WaylandImpl *d) {
    if (!d) return;
    d->imePendingCommit.clear();
    d->imeHasPendingCommit = false;
    d->imePendingDeleteBefore = d->imePendingDeleteAfter = 0;
    d->imeHasPendingDelete = false;
}

/// 字节偏移回退到 UTF-8 码点起点（pos 落在续字节上时向前找首字节）
static std::size_t utf8FloorBoundary(const std::string &s, std::size_t pos) {
    pos = std::min(pos, s.size());
    while (pos > 0 && pos < s.size() && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80) --pos;
    return pos;
}

/// 字节偏移前进到下一 UTF-8 码点起点（pos 落在续字节上时向后越到下一字符）
static std::size_t utf8CeilBoundary(const std::string &s, std::size_t pos) {
    pos = std::min(pos, s.size());
    while (pos < s.size() && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80) ++pos;
    return pos;
}

/// 协议限制 surrounding text ≤ 4000 字节：超长时以光标为中心裁剪并保持 UTF-8 边界
static std::string clampSurroundingText(const std::string &text, std::size_t &cursor, std::size_t &anchor) {
    constexpr std::size_t kMaxBytes = 4000;
    cursor = std::min(cursor, text.size());
    anchor = std::min(anchor, text.size());
    if (text.size() <= kMaxBytes) return text;
    std::size_t start = cursor > kMaxBytes / 2 ? cursor - kMaxBytes / 2 : 0;
    start = utf8FloorBoundary(text, start);
    std::size_t end = std::min(text.size(), start + kMaxBytes);
    end = utf8FloorBoundary(text, end);
    if (end <= start) return {};
    std::string out = text.substr(start, end - start);
    cursor = std::clamp(cursor, start, end) - start;
    anchor = std::clamp(anchor, start, end) - start;
    return out;
}

/// 发送当前 IME 状态（enable/disable + 文本/选区/内容类型/光标矩形 + commit）。
/// done.serial 与已发 commit 数不一致时按协议等待匹配 done 后再发。
static void flushImeState(WaylandImpl *d) {
    if (!d || !d->textInput || !d->imeSurfaceEntered) return;
    if (!d->imeStateDirty) return;    // 无待发状态：done 确认到达后不重复下发
    if (d->imeDoneSerial != d->imeCommitsSent) return;
    auto *ti = d->textInput;
    if (!d->imeDesiredActive) {
        if (d->imeEnabled) {
            zwp_text_input_v3_disable(ti);
            zwp_text_input_v3_commit(ti);
            ++d->imeCommitsSent;
            d->imeEnabled = false;
            if (d->display) wl_display_flush(d->display);
        }
        d->imeStateDirty = false;
        return;
    }
    if (!d->imeEnabled) {
        zwp_text_input_v3_enable(ti);
        d->imeEnabled = true;
    }
    std::size_t cursor = d->imeSelectionEnd;
    std::size_t anchor = d->imeSelectionStart;
    const std::string text = clampSurroundingText(d->imeText, cursor, anchor);
    zwp_text_input_v3_set_surrounding_text(ti, text.c_str(), static_cast<std::int32_t>(cursor),
                                           static_cast<std::int32_t>(anchor));
    zwp_text_input_v3_set_text_change_cause(
        ti, d->imeCauseOther ? ZWP_TEXT_INPUT_V3_CHANGE_CAUSE_OTHER
                             : ZWP_TEXT_INPUT_V3_CHANGE_CAUSE_INPUT_METHOD);
    std::uint32_t hint = ZWP_TEXT_INPUT_V3_CONTENT_HINT_NONE;
    std::uint32_t purpose = ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_NORMAL;
    if (d->imeInputType == TextInputType::Password) {
        hint = ZWP_TEXT_INPUT_V3_CONTENT_HINT_HIDDEN_TEXT | ZWP_TEXT_INPUT_V3_CONTENT_HINT_SENSITIVE_DATA;
        purpose = ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_PASSWORD;
    } else if (d->imeInputType == TextInputType::Number) {
        purpose = ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_NUMBER;
    }
    if (d->imeMultiline) hint |= ZWP_TEXT_INPUT_V3_CONTENT_HINT_MULTILINE;
    zwp_text_input_v3_set_content_type(ti, hint, purpose);
    // 候选窗定位：窗口逻辑坐标 = surface-local 坐标（分数缩放经 viewport 映射）
    const int x = static_cast<int>(std::lround(d->imeCaretRect.x));
    const int y = static_cast<int>(std::lround(d->imeCaretRect.y));
    const int cw = std::max(0, static_cast<int>(std::lround(d->imeCaretRect.width)));
    const int ch = std::max(0, static_cast<int>(std::lround(d->imeCaretRect.height)));
    zwp_text_input_v3_set_cursor_rectangle(ti, x, y, cw, ch);
    zwp_text_input_v3_commit(ti);
    ++d->imeCommitsSent;
    d->imeStateDirty = false;
    d->imeCauseOther = false;    // cause 已消费；下次默认 input_method
    if (d->display) wl_display_flush(d->display);
}

static void textInputEnter(void *data, zwp_text_input_v3 *, wl_surface *surface) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (!d) return;
    if (surface && d->surface && surface != d->surface) return;
    d->imeSurfaceEntered = true;
    d->imeEnabled = false;    // enter 后服务端状态失效，需重新 enable 并重发状态
    clearPendingImeEvents(d);
    if (d->imeDesiredActive) {
        d->imeStateDirty = true;
        flushImeState(d);
    }
}
static void textInputLeave(void *data, zwp_text_input_v3 *, wl_surface *surface) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (!d) return;
    if (surface && d->surface && surface != d->surface) return;
    d->imeSurfaceEntered = false;
    d->imeEnabled = false;    // 服务端进入无焦点态，不再需要 disable
    clearPendingImeEvents(d);
    d->imeStateDirty = d->imeDesiredActive;    // 回焦后按最新快照重发 enable/状态
}
static void textInputPreeditString(void *, zwp_text_input_v3 *, const char *, std::int32_t, std::int32_t) {
    // 预编辑串不内联绘制（由合成器/IME 候选窗显示）；提交结果走 commit_string
}
static void textInputCommitString(void *data, zwp_text_input_v3 *, const char *text) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (!d) return;
    d->imePendingCommit = text ? text : "";
    d->imeHasPendingCommit = true;
}
static void textInputDeleteSurroundingText(void *data, zwp_text_input_v3 *, std::uint32_t before,
                                           std::uint32_t after) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (!d) return;
    d->imePendingDeleteBefore = before;
    d->imePendingDeleteAfter = after;
    d->imeHasPendingDelete = true;
}
static void textInputDone(void *data, zwp_text_input_v3 *, std::uint32_t serial) {
    auto *d = static_cast<WaylandImpl *>(data);
    if (!d) return;
    d->imeDoneSerial = serial;

    bool changed = false;
    std::string &text = d->imeText;
    std::size_t anchor = std::min(d->imeSelectionStart, text.size());
    std::size_t cursor = std::min(d->imeSelectionEnd, text.size());
    const bool hasEdit = d->imeHasPendingCommit || d->imeHasPendingDelete;
    // ① 预编辑替换光标：忽略绘制；有提交/删除时先移除已有选区（IME 输入替换选区）
    if (hasEdit && anchor != cursor) {
        const std::size_t lo = std::min(anchor, cursor);
        const std::size_t hi = std::max(anchor, cursor);
        text.erase(lo, hi - lo);
        anchor = cursor = lo;
        changed = true;
    }
    // ② 删除光标周围字节（对齐码点边界；before/after 不含选区）
    if (d->imeHasPendingDelete) {
        const std::size_t before = std::min<std::size_t>(d->imePendingDeleteBefore, cursor);
        std::size_t start = utf8FloorBoundary(text, cursor - before);
        const std::size_t after = std::min<std::size_t>(d->imePendingDeleteAfter, text.size() - cursor);
        std::size_t end = utf8CeilBoundary(text, cursor + after);
        if (start < cursor || end > cursor) {
            text.erase(start, end - start);
            cursor = anchor = start;
            changed = true;
        }
    }
    // ③ 插入提交串（光标落在串尾）
    if (d->imeHasPendingCommit && !d->imePendingCommit.empty()) {
        cursor = std::min(cursor, text.size());
        anchor = std::min(anchor, text.size());
        text.insert(cursor, d->imePendingCommit);
        cursor += d->imePendingCommit.size();
        anchor = cursor;
        changed = true;
    }
    d->imeSelectionStart = anchor;
    d->imeSelectionEnd = cursor;
    clearPendingImeEvents(d);
    if (changed) {
        d->imeCauseOther = false;    // IME 引起变更
        d->imeStateDirty = true;
        d->notifyImeText(text, anchor, cursor, true);
    }
    // 仅 done.serial 匹配已发 commit 时才继续发状态（协议双缓冲约束）
    if (serial == d->imeCommitsSent) flushImeState(d);
}
static const zwp_text_input_v3_listener kTextInputListener = {
    textInputEnter, textInputLeave, textInputPreeditString, textInputCommitString,
    textInputDeleteSurroundingText, textInputDone};

/// 首次同时具备 manager + seat 时创建 text_input（系统 IME 焦点对象）
static void ensureTextInput(WaylandImpl *d) {
    if (!d || !d->textInputManager || !d->seat || d->textInput) return;
    d->textInput = zwp_text_input_manager_v3_get_text_input(d->textInputManager, d->seat);
    if (d->textInput) zwp_text_input_v3_add_listener(d->textInput, &kTextInputListener, d);
}

// ============================================================================
// wl_seat — 设备能力 → pointer/keyboard 对象
// ============================================================================
/// 首次同时具备 pointer + cursor_shape_manager 时创建光标形状设备
static void ensureCursorShapeDevice(WaylandImpl *d) {
    if (!d || !d->cursorShapeManager || !d->pointer || d->cursorShapeDevice) return;
    d->cursorShapeDevice = wp_cursor_shape_manager_v1_get_pointer(d->cursorShapeManager, d->pointer);
}

static void seatCapabilities(void *data, wl_seat *seat, std::uint32_t caps) {
    auto *d = static_cast<WaylandImpl *>(data);
    ensureDataDevice(d);    // seat 能力事件晚于 registry bind；此时 manager 可能已就绪
    ensureTextInput(d);
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !d->pointer) {
        d->pointer = wl_seat_get_pointer(seat);
        wl_pointer_add_listener(d->pointer, &kPointerListener, d);
        ensureCursorShapeDevice(d);
    } else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && d->pointer) {
        if (d->cursorShapeDevice) {
            wp_cursor_shape_device_v1_destroy(d->cursorShapeDevice);
            d->cursorShapeDevice = nullptr;
        }
        d->pointerEnterSerial = 0;
        d->edgeCursorShape = 0;
        d->appliedCursorShape = 0;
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
        ensureDataDevice(d);
        ensureTextInput(d);
    } else if (strcmp(iface, wl_data_device_manager_interface.name) == 0 && !d->dataDeviceManager) {
        // 剪贴板：核心协议，无需 wayland-protocols 生成头；版本 ≤3 覆盖 selection + 自定义 mime
        d->dataDeviceManager = static_cast<wl_data_device_manager *>(wl_registry_bind(
            registry, name, &wl_data_device_manager_interface, std::min(version, 3u)));
        ensureDataDevice(d);
    } else if (strcmp(iface, wl_output_interface.name) == 0 && !d->output) {
        d->output = static_cast<wl_output *>(wl_registry_bind(registry, name, &wl_output_interface,
                                                              std::min(version, 3u)));
        wl_output_add_listener(d->output, &kOutputListener, d);
    } else if (strcmp(iface, wp_fractional_scale_manager_v1_interface.name) == 0 && !d->fractionalScaleManager) {
        d->fractionalScaleManager = static_cast<wp_fractional_scale_manager_v1 *>(wl_registry_bind(
            registry, name, &wp_fractional_scale_manager_v1_interface, std::min(version, 1u)));
    } else if (strcmp(iface, wp_viewporter_interface.name) == 0 && !d->viewporter) {
        d->viewporter = static_cast<wp_viewporter *>(
            wl_registry_bind(registry, name, &wp_viewporter_interface, std::min(version, 1u)));
    } else if (strcmp(iface, wp_cursor_shape_manager_v1_interface.name) == 0 && !d->cursorShapeManager) {
        d->cursorShapeManager = static_cast<wp_cursor_shape_manager_v1 *>(wl_registry_bind(
            registry, name, &wp_cursor_shape_manager_v1_interface, std::min(version, 1u)));
        ensureCursorShapeDevice(d);
    } else if (strcmp(iface, zwp_text_input_manager_v3_interface.name) == 0 && !d->textInputManager) {
        d->textInputManager = static_cast<zwp_text_input_manager_v3 *>(wl_registry_bind(
            registry, name, &zwp_text_input_manager_v3_interface, std::min(version, 1u)));
        ensureTextInput(d);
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
    if (d->outputScale > 1) wl_surface_set_buffer_scale(d->surface, d->outputScale);
    // 分数缩放/视口：合成器同时提供 wp_viewporter + wp_fractional_scale_manager_v1
    // 时启用；preferred_scale 到达前先走整数 scale 回退
    if (d->viewporter && d->fractionalScaleManager) {
        d->viewport = wp_viewporter_get_viewport(d->viewporter, d->surface);
    }
    if (d->fractionalScaleManager && d->viewport) {
        d->fractionalScale =
            wp_fractional_scale_manager_v1_get_fractional_scale(d->fractionalScaleManager, d->surface);
        if (d->fractionalScale) {
            wp_fractional_scale_v1_add_listener(d->fractionalScale, &kFractionalScaleListener, d);
        }
    }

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

    // 设计稿 = 逻辑尺寸（libdecor configure 口径）；物理像素 = round(逻辑 × 有效缩放)
    recomputeScale();
    d->applyLogicalSize(std::max(1, designWidth_), std::max(1, designHeight_));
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
    // configure 未给尺寸时沿用请求值；给了则 applyLogicalSize 已覆盖。
    // 再应用一次：若 preferred_scale 在 configure 之后才到，确保物理尺寸与
    // viewport 目标按最终缩放收敛。
    if (d->logicalW <= 0 || d->logicalH <= 0) {
        d->logicalW = std::max(1, designWidth_);
        d->logicalH = std::max(1, designHeight_);
    }
    d->applyLogicalSize(d->logicalW, d->logicalH);
    Log::info("PlatformWindowWayland: 创建成功 {}x{}（逻辑 {}x{}，scale {:.2f}{}，无边框）", width_, height_,
              d->logicalW, d->logicalH, d->effectiveScale(), d->fractionalActive ? " fractional" : "");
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
    // 剪贴板对象先于 seat/display 释放（offer/source 依赖 display 连接）
    for (auto &[offer, mimes] : d->offerMimes) {
        (void)mimes;
        if (offer && offer != d->selectionOffer) wl_data_offer_destroy(offer);
    }
    d->offerMimes.clear();
    if (d->selectionOffer) {
        wl_data_offer_destroy(d->selectionOffer);
        d->selectionOffer = nullptr;
    }
    if (d->selectionSource) {
        wl_data_source_destroy(d->selectionSource);
        d->selectionSource = nullptr;
    }
    if (d->dataDevice) {
        if (wl_data_device_get_version(d->dataDevice) >= 2) wl_data_device_release(d->dataDevice);
        else wl_data_device_destroy(d->dataDevice);
        d->dataDevice = nullptr;
    }
    d->dataDeviceManager = nullptr;    // manager 无析构请求，随 display 断开释放
    if (d->textInput) {
        zwp_text_input_v3_destroy(d->textInput);
        d->textInput = nullptr;
    }
    if (d->cursorShapeDevice) {
        wp_cursor_shape_device_v1_destroy(d->cursorShapeDevice);
        d->cursorShapeDevice = nullptr;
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
    // 分数缩放/视口对象依附 surface，先于 surface 销毁；manager 随后释放
    if (d->fractionalScale) {
        wp_fractional_scale_v1_destroy(d->fractionalScale);
        d->fractionalScale = nullptr;
    }
    if (d->viewport) {
        wp_viewport_destroy(d->viewport);
        d->viewport = nullptr;
    }
    if (d->surface) wl_surface_destroy(d->surface);
    if (d->fractionalScaleManager) {
        wp_fractional_scale_manager_v1_destroy(d->fractionalScaleManager);
        d->fractionalScaleManager = nullptr;
    }
    if (d->viewporter) {
        wp_viewporter_destroy(d->viewporter);
        d->viewporter = nullptr;
    }
    if (d->cursorShapeManager) {
        wp_cursor_shape_manager_v1_destroy(d->cursorShapeManager);
        d->cursorShapeManager = nullptr;
    }
    if (d->textInputManager) {
        zwp_text_input_manager_v3_destroy(d->textInputManager);
        d->textInputManager = nullptr;
    }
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
    // 契约：逻辑尺寸 = 物理 ÷ S₀（与 win32 GetSize 同口径）；分数缩放下
    // 物理 = round(逻辑 × S₀)，用四舍五入还原逻辑尺寸避免奇数取整丢 1px
    const float s = s0_ > 0.0f ? s0_ : 1.0f;
    const int w = static_cast<int>(std::lround(width_ / s));
    const int h = static_cast<int>(std::lround(height_ / s));
    if (width) *width = w < 1 ? 1 : w;
    if (height) *height = h < 1 ? 1 : h;
}

void PlatformWindowWayland::GetPhysicalSize(int *width, int *height) const {
    // swapchain 口径：currentExtent 未定义时 Vulkan 用此初始 extent
    if (width) *width = width_;
    if (height) *height = height_;
}

float PlatformWindowWayland::GetDpiScale() const {
    auto *d = static_cast<const WaylandImpl *>(impl_);
    return d ? d->effectiveScale() : 1.0f;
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

// ============================================================================
// 剪贴板（wl_data_device_manager：文本 + 自定义格式 mime）
// ============================================================================
bool PlatformWindowWayland::GetClipboardText(std::string &out) {
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (!d) return false;
    if (d->selectionSource) {    // 本进程持有 selection：直接读本地缓存，避免自回环 pipe
        out = d->clipboardText;
        return true;
    }
    if (!d->selectionOffer) return false;    // 未聚焦/无外部 selection
    if (readSelectionMime(d, kClipboardTextMime, out)) return true;
    if (readSelectionMime(d, kClipboardPlainMime, out)) return true;
    return readSelectionMime(d, "UTF8_STRING", out);
}

bool PlatformWindowWayland::SetClipboardText(const std::string &text) {
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (!d) return false;
    d->clipboardText = text;
    d->clipboardCustom.clear();
    // 失败（无 data_device / 尚无输入事件 serial）时不持有 selection，Get 不会误报本地数据
    return publishSelection(d);
}

bool PlatformWindowWayland::GetClipboardCustom(const char *fmtName, std::string &out) {
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (!d || !fmtName || !*fmtName) return false;
    if (d->selectionSource) {
        const auto it = d->clipboardCustom.find(fmtName);
        if (it == d->clipboardCustom.end()) return false;
        out = it->second;
        return true;
    }
    return readSelectionMime(d, fmtName, out);
}

bool PlatformWindowWayland::SetClipboardCustom(const char *fmtName, const std::string &bytes) {
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (!d || !fmtName || !*fmtName || !d->selectionSource) return false;
    const bool isNew = d->clipboardCustom.find(fmtName) == d->clipboardCustom.end();
    d->clipboardCustom[fmtName] = bytes;
    // 同一数据源追加 mime：协议允许 offer 多次；当前 selection 不失效，无需重新 set_selection
    if (isNew) wl_data_source_offer(d->selectionSource, fmtName);
    wl_display_flush(d->display);
    return true;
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
    if (!d) return;
    updateEdgeCursorShape(d);    // 不可缩放后边缘缩放光标应失效
    if (!d->frame) return;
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

void PlatformWindowWayland::SetCursorShape(CursorShape shape) {
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (!d) return;
    d->hoverCursorShape = shape;
    applyCursorShape(d);    // 无 pointer enter serial 时保留形状，待 enter 下发
}

// ============================================================================
// 系统 IME（zwp_text_input_v3：候选窗由 set_cursor_rectangle 跟随光标）
// ============================================================================
bool PlatformWindowWayland::ShowKeyboard(const TextInputTraits &traits) {
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (!d || !d->textInput) return false;
    // 框架快照是镜像文本权威（键盘直输/选区/外部 setProp 同步覆盖）。
    // 与上次已发状态一致时去重：IME 提交后运行时回显同一快照不再追加 commit，
    // 纯光标矩形变化不把 cause 标成 other（避免打断组合）。
    const std::size_t selStart = std::min(traits.selectionStart, traits.text.size());
    const std::size_t selEnd = std::min(traits.selectionEnd, traits.text.size());
    const bool sameMeta = d->imeDesiredActive && d->imeText == traits.text &&
                          d->imeSelectionStart == selStart && d->imeSelectionEnd == selEnd &&
                          d->imeInputType == traits.inputType && d->imeMultiline == traits.multiline;
    const bool sameCaret = d->imeCaretRect == traits.caretRect;
    if (sameMeta && sameCaret && !d->imeStateDirty) return true;
    d->imeDesiredActive = true;
    if (!sameMeta) d->imeCauseOther = true;
    d->imeText = traits.text;
    d->imeSelectionStart = selStart;
    d->imeSelectionEnd = selEnd;
    d->imeCaretRect = traits.caretRect;
    d->imeInputType = traits.inputType;
    d->imeMultiline = traits.multiline;
    d->imeStateDirty = true;
    flushImeState(d);
    return true;
}

void PlatformWindowWayland::HideKeyboard() {
    auto *d = static_cast<WaylandImpl *>(impl_);
    if (!d) return;
    if (!d->imeDesiredActive && !d->imeStateDirty) return;
    d->imeDesiredActive = false;
    d->imeStateDirty = true;
    clearPendingImeEvents(d);
    flushImeState(d);
}

void PlatformWindowWayland::SetImeTextCallback(ImeTextCallback callback) {
    imeCallback_ = std::move(callback);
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
    // 统一 density 模型：S₀ = 有效缩放（分数 preferred_scale ÷ 120，缺扩展回退
    // wl_output 整数 scale；物理 ÷ 逻辑）。逻辑尺寸 = 设计稿，物理 = round(设计稿 × S₀)
    // ——480×800 屏（scale=1）即 1:1 满屏，与 Android dp / 鸿蒙 vp 同口径。
    s0_ = d->effectiveScale();
}
