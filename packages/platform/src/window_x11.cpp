// PlatformWindowX11 — Xlib 原生窗口 + XIM 输入法 + 剪贴板/EWMH/无边框拖拽。
//
// 呈现：GetNativeHandle 交出 X11NativeHandle{Display*, Window}；Vulkan 走
//   VK_KHR_xlib_surface，OpenGL 走 X11 EGL 路径；无软件位图路径。
// 输入：XIM（XIMPreeditNothing|XIMStatusNothing）提交文本经 Xutf8LookupString
//   解码 UTF-8 逐码点发 RawEvent::TextInput；键盘语义键码由 input_x11.h 映射。
// 尺寸：X11 像素 1:1（S₀=1.0）；ConfigureNotify 合并后由 PollEvents 统一发
//   WindowResize。剪贴板走 CLIPBOARD selection（v1 不支持 INCR）。
module;

#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/XKBlib.h>

#include <errno.h>
#include <locale.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// Xlib 的宏会污染模块余下代码（None/Status/Bool 等与 std 名冲突），包含后清理
#undef None
#undef Bool
#undef Status
#undef True
#undef False
#undef Success
#undef CursorShape    // X11/X.h: 光标尺寸宏，与 kwik::CursorShape 枚举同名

#include "input_x11.h"    // KeySym→语义键码（纯头，无 X11 依赖，单测共用）

module kwik.platform.x11_window;

import kwik.platform.window;
import kwik.event;
import kwik.core.types;    // DragRegion / WindowHitZone / ComputeFramelessHitTest
import kwik.core.input_session;    // TextInputTraits
import kwik.core.log;
import std;

// ============================================================================
// X11Impl — Display/Window/XIM/剪贴板/拖拽状态（接口不暴露 Xlib 类型）
// ============================================================================
struct X11Impl {
    PlatformWindowX11 *owner = nullptr;
    Display *display = nullptr;
    int screen = 0;
    ::Window root = 0;
    ::Window window = 0;
    X11NativeHandle nativeHandle{};    // GetNativeHandle 返回地址（稳定）

    // 常用 atom
    Atom wmProtocols = 0;
    Atom wmDeleteWindow = 0;
    Atom netWmName = 0;
    Atom utf8String = 0;
    Atom netWmState = 0;
    Atom netWmStateMaxVert = 0;
    Atom netWmStateMaxHorz = 0;
    Atom netWmStateFullscreen = 0;
    Atom netWmStateSkipTaskbar = 0;
    Atom netWmMoveResize = 0;
    Atom motifWmHints = 0;
    Atom netWorkarea = 0;
    Atom netCurrentDesktop = 0;
    Atom clipboardAtom = 0;
    Atom targetsAtom = 0;
    Atom textMime = 0;       // text/plain;charset=utf-8
    Atom textPlain = 0;      // text/plain
    Atom selectionProp = 0;  // 内部 XConvertSelection 临时属性
    Atom pasteProp = 0;      // 旧式剪贴板请求属性（保留）

    // 输入法
    XIM xim = nullptr;
    XIC xic = nullptr;
    bool imePolicyDisabled = false;

    // 窗口状态
    int width = 0;
    int height = 0;
    bool maximized = false;
    bool fullscreenActive = false;
    bool running = true;
    CursorShape hoverCursorShape = CursorShape::Default;
    unsigned int appliedCursorGlyph = 0;
    std::unordered_map<unsigned int, Cursor> cursorCache;

    // 事件合并
    bool resizeEventPending = false;
    int resizeEventW = 0;
    int resizeEventH = 0;
    bool titlebarPress = false;    // 本次按下被标题栏/边缘吞掉，release 同吞
    bool dragPressValid = false;
    std::chrono::steady_clock::time_point lastDragPressTime{};
    double lastDragPressX = 0.0;
    double lastDragPressY = 0.0;

    // 剪贴板
    bool ownsSelection = false;
    std::string clipboardText;
    std::unordered_map<Atom, std::string> clipboardCustom;
    std::vector<Atom> clipboardCustomOrder;

    // 指针位置（客户区坐标，事件坐标）
    double pointerX = 0.0;
    double pointerY = 0.0;

    void send(RawEvent event) {
        if (owner) owner->emit(event);
    }

    // 以下访问器供自由辅助函数使用（X11Impl 是 PlatformWindowX11 的 friend）
    bool borderless() const { return owner && owner->decoration_ != WindowDecoration::Normal; }
    bool canResize() const { return owner && owner->resizable_; }
    const std::vector<DragRegion> &dragRegions() const { return owner->dragRegions_; }
};

// ============================================================================
// 辅助函数
// ============================================================================
/// 首个 Xlib 调用前初始化多线程/本地化/错误处理（Create 与 GetScreenWorkArea 共用）
static void ensureX11Initialized() {
    static const bool ready = [] {
        XInitThreads();
        setlocale(LC_ALL, "");
        // 默认 Xlib 错误处理会直接退出进程；改为记录日志继续（例如瞬时焦点/窗口
        // 请求失败不应导致整个应用退出）
        XSetErrorHandler([](Display *dpy, XErrorEvent *ev) -> int {
            char text[256] = {0};
            XGetErrorText(dpy, ev->error_code, text, sizeof(text));
            Log::warn("[x11] X error {} (request {}): {}", static_cast<int>(ev->error_code),
                      static_cast<int>(ev->request_code), text);
            return 0;
        });
        return true;
    }();
    (void)ready;
}

static std::uint32_t x11Modifiers(unsigned int state) {
    std::uint32_t m = 0;
    if (state & ControlMask) m |= 0x01u;
    if (state & ShiftMask) m |= 0x02u;
    if (state & Mod1Mask) m |= 0x04u;     // Alt（X11 默认 Mod1）
    if (state & Mod4Mask) m |= 0x08u;     // Super/Meta
    return m;
}

static void flushResizeEvent(X11Impl *d) {
    if (!d || !d->resizeEventPending) return;
    d->resizeEventPending = false;
    RawEvent e;
    e.device = RawEvent::Device::Window;
    e.action = RawEvent::Action::WindowResize;
    e.width = d->resizeEventW;
    e.height = d->resizeEventH;
    d->send(e);
}

static unsigned int glyphForCursorShape(CursorShape shape) {
    switch (shape) {
    case CursorShape::Pointer: return XC_hand2;
    case CursorShape::Text: return XC_xterm;
    case CursorShape::Move: return XC_fleur;
    case CursorShape::ResizeH: return XC_sb_h_double_arrow;
    case CursorShape::ResizeV: return XC_sb_v_double_arrow;
    case CursorShape::NotAllowed: return XC_X_cursor;
    default: return XC_left_ptr;
    }
}

static unsigned int glyphForEdge(WindowHitZone zone) {
    switch (zone) {
    case WindowHitZone::Left:
    case WindowHitZone::Right: return XC_sb_h_double_arrow;
    case WindowHitZone::Top:
    case WindowHitZone::Bottom: return XC_sb_v_double_arrow;
    case WindowHitZone::TopLeft:
    case WindowHitZone::BottomRight: return XC_top_left_corner;
    case WindowHitZone::TopRight:
    case WindowHitZone::BottomLeft: return XC_top_right_corner;
    default: return 0;
    }
}

static bool isEdgeZone(WindowHitZone z) {
    return z == WindowHitZone::Left || z == WindowHitZone::Right || z == WindowHitZone::Top ||
           z == WindowHitZone::Bottom || z == WindowHitZone::TopLeft || z == WindowHitZone::TopRight ||
           z == WindowHitZone::BottomLeft || z == WindowHitZone::BottomRight;
}

static Cursor cursorForGlyph(X11Impl *d, unsigned int glyph) {
    auto it = d->cursorCache.find(glyph);
    if (it != d->cursorCache.end()) return it->second;
    Cursor c = XCreateFontCursor(d->display, glyph);
    d->cursorCache.emplace(glyph, c);
    return c;
}

static void applyCursor(X11Impl *d, unsigned int glyph) {
    if (!d || !d->display || !d->window || glyph == 0) return;
    if (glyph == d->appliedCursorGlyph) return;
    Cursor c = cursorForGlyph(d, glyph);
    if (c) {
        XDefineCursor(d->display, d->window, c);
        d->appliedCursorGlyph = glyph;
    }
}

static WindowHitZone hitZoneAt(const X11Impl *d, int x, int y, bool includeRegions) {
    if (!d || !d->borderless()) return WindowHitZone::Client;
    return ComputeFramelessHitTest(x, y, d->width, d->height, 6,
                                   includeRegions ? d->dragRegions() : std::vector<DragRegion>{});
}

/// 指针移动时更新边缘缩放光标（仅无边框 + 可缩放）；否则回落悬停形状
static void updateHoverCursor(X11Impl *d) {
    if (!d || !d->owner) return;
    unsigned int glyph = 0;
    if (d->borderless() && d->canResize() && !d->maximized) {
        const WindowHitZone z = hitZoneAt(d, static_cast<int>(d->pointerX), static_cast<int>(d->pointerY), false);
        glyph = glyphForEdge(z);
    }
    if (glyph == 0) glyph = glyphForCursorShape(d->hoverCursorShape);
    applyCursor(d, glyph);
}

static void sendNetWmStateMsg(X11Impl *d, long action, Atom a1, Atom a2) {
    if (!d || !d->display || !d->window || !d->root) return;
    XEvent ev{};
    ev.xclient.type = ClientMessage;
    ev.xclient.window = d->window;
    ev.xclient.message_type = d->netWmState;
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = action;
    ev.xclient.data.l[1] = static_cast<long>(a1);
    ev.xclient.data.l[2] = static_cast<long>(a2);
    ev.xclient.data.l[3] = 1;    // source indication: normal application
    XSendEvent(d->display, d->root, 0,
               SubstructureRedirectMask | SubstructureNotifyMask, &ev);
    XFlush(d->display);
}

static void sendMoveResize(X11Impl *d, int direction, int xRoot, int yRoot) {
    if (!d || !d->display || !d->window || !d->root) return;
    // ButtonPress 时 X 服务器自动给本客户端建立隐式指针抓取；不先释放，
    // 窗口管理器（GNOME/Mutter 等）收到 _NET_WM_MOVERESIZE 后无法 XGrabPointer
    // 接管拖拽，表现为按标题栏/边缘拖不动。释放隐式抓取后再发消息。
    XUngrabPointer(d->display, CurrentTime);
    XEvent ev{};
    ev.xclient.type = ClientMessage;
    ev.xclient.window = d->window;
    ev.xclient.message_type = d->netWmMoveResize;
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = xRoot;
    ev.xclient.data.l[1] = yRoot;
    ev.xclient.data.l[2] = direction;
    ev.xclient.data.l[3] = Button1;
    ev.xclient.data.l[4] = 1;
    XSendEvent(d->display, d->root, 0,
               SubstructureRedirectMask | SubstructureNotifyMask, &ev);
    XFlush(d->display);
}

static void applyMotifHints(X11Impl *d, WindowDecoration decoration) {
    if (!d || !d->display || !d->window) return;
    // _MOTIF_WM_HINTS: flags=2（MWM_HINTS_DECORATIONS），decorations 0=无边框 1=有装饰
    unsigned long hints[5] = {2, 0, decoration == WindowDecoration::Normal ? 1ul : 0ul, 0, 0};
    XChangeProperty(d->display, d->window, d->motifWmHints, d->motifWmHints, 32, PropModeReplace,
                    reinterpret_cast<unsigned char *>(hints), 5);
}

static void readWmState(X11Impl *d) {
    if (!d || !d->display || !d->window) return;
    Atom actualType = 0;
    int actualFormat = 0;
    unsigned long nitems = 0, bytesAfter = 0;
    unsigned char *data = nullptr;
    if (XGetWindowProperty(d->display, d->window, d->netWmState, 0, 32, 0, XA_ATOM, &actualType,
                           &actualFormat, &nitems, &bytesAfter, &data) != 0 ||
        !data) {
        if (data) XFree(data);
        return;
    }
    bool maxV = false, maxH = false, fs = false;
    const long *atoms = reinterpret_cast<const long *>(data);
    for (unsigned long i = 0; i < nitems; ++i) {
        const Atom a = static_cast<Atom>(atoms[i]);
        if (a == d->netWmStateMaxVert) maxV = true;
        else if (a == d->netWmStateMaxHorz) maxH = true;
        else if (a == d->netWmStateFullscreen) fs = true;
    }
    XFree(data);
    const bool nowMax = maxV && maxH;
    if (nowMax != d->maximized || fs != d->fullscreenActive) {
        d->maximized = nowMax;
        d->fullscreenActive = fs;
        RawEvent e;
        e.device = RawEvent::Device::Window;
        e.action = RawEvent::Action::WindowStateChanged;
        e.windowState = static_cast<std::uint8_t>(nowMax ? 1 : 0);
        d->send(e);
    }
}

static bool queryWorkArea(Display *dpy, int screen, int *outW, int *outH) {
    if (!dpy) return false;
    const ::Window root = RootWindow(dpy, screen);
    const Atom netWorkarea = XInternAtom(dpy, "_NET_WORKAREA", 0);
    const Atom netCurrentDesktop = XInternAtom(dpy, "_NET_CURRENT_DESKTOP", 0);
    long desktop = 0;
    {
        Atom t = 0;
        int fmt = 0;
        unsigned long n = 0, after = 0;
        unsigned char *p = nullptr;
        if (XGetWindowProperty(dpy, root, netCurrentDesktop, 0, 1, 0, XA_CARDINAL, &t, &fmt, &n, &after,
                               &p) == 0 &&
            p) {
            if (fmt == 32 && n >= 1) desktop = *reinterpret_cast<long *>(p);
            XFree(p);
        }
    }
    Atom t = 0;
    int fmt = 0;
    unsigned long n = 0, after = 0;
    unsigned char *p = nullptr;
    int w = 0, h = 0;
    if (XGetWindowProperty(dpy, root, netWorkarea, 0, 64, 0, XA_CARDINAL, &t, &fmt, &n, &after, &p) == 0 &&
        p) {
        if (fmt == 32 && n >= 4) {
            const unsigned long base = static_cast<unsigned long>(desktop) * 4;
            if (n >= base + 4) {
                const long *v = reinterpret_cast<const long *>(p);
                w = static_cast<int>(v[base + 2]);
                h = static_cast<int>(v[base + 3]);
            }
        }
        XFree(p);
    }
    if (w <= 0 || h <= 0) {
        w = DisplayWidth(dpy, screen);
        h = DisplayHeight(dpy, screen);
    }
    if (outW) *outW = w;
    if (outH) *outH = h;
    return w > 0 && h > 0;
}

static void emitCodepoint(X11Impl *d, std::uint32_t cp) {
    if (!d || cp == 0) return;
    RawEvent e;
    e.device = RawEvent::Device::Keyboard;
    e.action = RawEvent::Action::TextInput;
    e.charCode = cp;
    d->send(e);
}

/// 解码 UTF-8 提交串并逐码点交付 TextInput（控制字符不回灌文本编辑）
static void emitUtf8Text(X11Impl *d, const char *s, int len) {
    if (!d || !s || len <= 0) return;
    int i = 0;
    while (i < len) {
        const unsigned char b0 = static_cast<unsigned char>(s[i]);
        std::uint32_t cp = 0;
        int need = 0;
        if (b0 < 0x80) {
            cp = b0;
            need = 0;
        } else if ((b0 & 0xE0) == 0xC0) {
            cp = b0 & 0x1F;
            need = 1;
        } else if ((b0 & 0xF0) == 0xE0) {
            cp = b0 & 0x0F;
            need = 2;
        } else if ((b0 & 0xF8) == 0xF0) {
            cp = b0 & 0x07;
            need = 3;
        } else {
            ++i;
            continue;
        }
        if (i + need >= len) break;
        bool bad = false;
        for (int k = 1; k <= need; ++k) {
            const unsigned char b = static_cast<unsigned char>(s[i + k]);
            if ((b & 0xC0) != 0x80) {
                bad = true;
                break;
            }
            cp = (cp << 6) | (b & 0x3F);
        }
        if (bad) {
            ++i;
            continue;
        }
        i += need + 1;
        if (cp >= 0x20u && cp != 0x7Fu) emitCodepoint(d, cp);
    }
}

// ============================================================================
// XIM（XOpenIM / XCreateIC；提交文本经 Xutf8LookupString）
// ============================================================================
static void openXim(X11Impl *d) {
    if (!d || !d->display || !d->window || d->imePolicyDisabled) return;
    XSetLocaleModifiers("");
    d->xim = XOpenIM(d->display, nullptr, nullptr, nullptr);
    if (!d->xim) {
        // 无 XIM 服务：仍可输入 ASCII（XLookupString 回退）
        Log::warn("[x11] XOpenIM 失败（无输入法服务/XMODIFIERS 未配置），中文输入需 ibus XIM");
        return;
    }
    XIMStyles *styles = nullptr;
    XIMStyle chosen = XIMPreeditNothing | XIMStatusNothing;
    if (XGetIMValues(d->xim, XNQueryInputStyle, &styles, nullptr) == nullptr && styles) {
        XIMStyle prefer = XIMPreeditNothing | XIMStatusNothing;
        bool found = false;
        for (unsigned int i = 0; i < styles->count_styles; ++i) {
            if (styles->supported_styles[i] == prefer) {
                chosen = prefer;
                found = true;
                break;
            }
        }
        if (!found && styles->count_styles > 0) chosen = styles->supported_styles[0];
        XFree(styles);
    }
    d->xic = XCreateIC(d->xim, XNInputStyle, chosen, XNClientWindow, d->window, XNFocusWindow, d->window,
                       nullptr);
    if (!d->xic) {
        Log::warn("[x11] XCreateIC 失败，回退 ASCII 键盘输入");
        XCloseIM(d->xim);
        d->xim = nullptr;
    }
}

// ============================================================================
// 键盘事件
// ============================================================================
static void handleKeyPress(X11Impl *d, const XKeyEvent &kev) {
    if (!d) return;
    KeySym ks = 0;
    int status = 0;
    char stackBuf[1024];
    int len = 0;
    if (d->xic) {
        len = Xutf8LookupString(d->xic, const_cast<XKeyEvent *>(&kev), stackBuf, sizeof(stackBuf) - 1, &ks,
                                &status);
        if (status == XBufferOverflow && len > 0) {
            std::vector<char> big(static_cast<std::size_t>(len) + 1);
            len = Xutf8LookupString(d->xic, const_cast<XKeyEvent *>(&kev), big.data(), len, &ks, &status);
            if (len > 0 && status != XLookupNone) emitUtf8Text(d, big.data(), len);
        } else if (len > 0 && status != XLookupNone) {
            emitUtf8Text(d, stackBuf, len);
        }
    } else {
        char latin[16];
        len = XLookupString(const_cast<XKeyEvent *>(&kev), latin, sizeof(latin), &ks, nullptr);
        if (len > 0) {
            for (int i = 0; i < len; ++i) {
                const unsigned char c = static_cast<unsigned char>(latin[i]);
                if (c >= 0x20u && c != 0x7Fu) emitCodepoint(d, c);
            }
        }
    }
    const std::uint32_t key = kwik_x11::keySymToKey(static_cast<std::uint64_t>(ks));
    if (key != 0) {
        RawEvent e;
        e.device = RawEvent::Device::Keyboard;
        e.action = RawEvent::Action::KeyDown;
        e.keyCode = key;
        e.modifiers = x11Modifiers(kev.state);
        d->send(e);
    }
}

static void handleKeyRelease(X11Impl *d, const XKeyEvent &kev) {
    if (!d) return;
    KeySym ks = 0;
    char buf[16];
    XLookupString(const_cast<XKeyEvent *>(&kev), buf, sizeof(buf), &ks, nullptr);
    const std::uint32_t key = kwik_x11::keySymToKey(static_cast<std::uint64_t>(ks));
    if (key == 0) return;
    RawEvent e;
    e.device = RawEvent::Device::Keyboard;
    e.action = RawEvent::Action::KeyUp;
    e.keyCode = key;
    e.modifiers = x11Modifiers(kev.state);
    d->send(e);
}

// ============================================================================
// 剪贴板（CLIPBOARD selection）
// ============================================================================
static bool waitSelectionNotify(X11Impl *d, XEvent &out, int timeoutMs) {
    if (!d || !d->display) return false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    for (;;) {
        if (XCheckTypedWindowEvent(d->display, d->window, SelectionNotify, &out)) return true;
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                              deadline - std::chrono::steady_clock::now())
                              .count();
        if (left <= 0) return false;
        pollfd p{ConnectionNumber(d->display), POLLIN, 0};
        const int pr = ::poll(&p, 1, static_cast<int>(std::min<long long>(left, 20)));
        if (pr > 0) {
            XEventsQueued(d->display, QueuedAfterReading);
        } else if (pr < 0 && errno != EINTR) {
            return false;
        }
    }
}

static bool readSelectionTarget(X11Impl *d, Atom target, std::string &out) {
    if (!d || !d->display || !d->window || target == 0) return false;
    if (XGetSelectionOwner(d->display, d->clipboardAtom) == 0) return false;
    XDeleteProperty(d->display, d->window, d->selectionProp);
    XConvertSelection(d->display, d->clipboardAtom, target, d->selectionProp, d->window, CurrentTime);
    XFlush(d->display);
    XEvent notify{};
    if (!waitSelectionNotify(d, notify, 400)) return false;
    if (notify.xselection.property == 0) return false;
    Atom actualType = 0;
    int actualFormat = 0;
    unsigned long nitems = 0, bytesAfter = 0;
    unsigned char *data = nullptr;
    const int rc = XGetWindowProperty(d->display, d->window, notify.xselection.property, 0, 1 << 20, 1,
                                      AnyPropertyType, &actualType, &actualFormat, &nitems, &bytesAfter,
                                      &data);
    if (rc != 0) {
        if (data) XFree(data);
        return false;
    }
    out.clear();
    if (data && actualFormat == 8 && nitems > 0) out.assign(reinterpret_cast<char *>(data), nitems);
    if (actualFormat != 8 && actualFormat != 0) {
        if (data) XFree(data);
        return false;
    }
    if (data) XFree(data);
    return true;
}

static void processSelectionRequest(X11Impl *d, const XSelectionRequestEvent &req) {
    if (!d || !d->display || req.selection != d->clipboardAtom) return;
    XEvent notify{};
    notify.xselection.type = SelectionNotify;
    notify.xselection.display = d->display;
    notify.xselection.requestor = req.requestor;
    notify.xselection.selection = req.selection;
    notify.xselection.target = req.target;
    notify.xselection.time = req.time;
    notify.xselection.property = 0;
    const Atom prop = req.property != 0 ? req.property : req.target;
    if (req.target == d->targetsAtom) {
        std::vector<unsigned long> atoms;
        atoms.push_back(static_cast<unsigned long>(d->targetsAtom));
        atoms.push_back(static_cast<unsigned long>(d->utf8String));
        atoms.push_back(static_cast<unsigned long>(d->textMime));
        atoms.push_back(static_cast<unsigned long>(d->textPlain));
        atoms.push_back(static_cast<unsigned long>(XA_STRING));
        for (Atom a : d->clipboardCustomOrder) atoms.push_back(static_cast<unsigned long>(a));
        XChangeProperty(d->display, req.requestor, prop, XA_ATOM, 32, PropModeReplace,
                        reinterpret_cast<unsigned char *>(atoms.data()), static_cast<int>(atoms.size()));
        notify.xselection.property = prop;
    } else if (req.target == d->utf8String || req.target == d->textMime || req.target == d->textPlain ||
               req.target == XA_STRING) {
        const Atom type = req.target == XA_STRING ? XA_STRING : req.target;
        XChangeProperty(d->display, req.requestor, prop, type, 8, PropModeReplace,
                        reinterpret_cast<const unsigned char *>(d->clipboardText.data()),
                        static_cast<int>(d->clipboardText.size()));
        notify.xselection.property = prop;
    } else {
        const auto it = d->clipboardCustom.find(req.target);
        if (it != d->clipboardCustom.end()) {
            XChangeProperty(d->display, req.requestor, prop, req.target, 8, PropModeReplace,
                            reinterpret_cast<const unsigned char *>(it->second.data()),
                            static_cast<int>(it->second.size()));
            notify.xselection.property = prop;
        }
    }
    XSendEvent(d->display, req.requestor, 0, 0, &notify);
    XFlush(d->display);
}

// ============================================================================
// 构造/析构/Create/Destroy
// ============================================================================
PlatformWindowX11::PlatformWindowX11() = default;

PlatformWindowX11::~PlatformWindowX11() {
    Destroy();
}

bool PlatformWindowX11::Create(const std::string &title, int width, int height) {
    return Create(title, width, height, WindowOptions{});
}

bool PlatformWindowX11::Create(const std::string &title, int width, int height, const WindowOptions &options) {
    ensureX11Initialized();
    if (impl_) Destroy();
    designWidth_ = width > 0 ? width : 1280;
    designHeight_ = height > 0 ? height : 800;
    width_ = designWidth_;
    height_ = designHeight_;
    decoration_ = options.decoration;
    resizable_ = options.resizable;
    fullscreen_ = options.fullscreen;
    s0_ = 1.0f;

    auto *d = new X11Impl;
    d->owner = this;
    d->imePolicyDisabled = options.imePolicy == ImePolicy::Disabled;
    impl_ = d;

    d->display = XOpenDisplay(nullptr);
    if (!d->display) {
        Log::error("PlatformWindowX11::Create: XOpenDisplay 失败，确认 DISPLAY 指向可用 X 服务器");
        Destroy();
        return false;
    }
    d->screen = DefaultScreen(d->display);
    d->root = RootWindow(d->display, d->screen);
    d->width = width_;
    d->height = height_;

    // atom 初始化
    d->wmProtocols = XInternAtom(d->display, "WM_PROTOCOLS", 0);
    d->wmDeleteWindow = XInternAtom(d->display, "WM_DELETE_WINDOW", 0);
    d->netWmName = XInternAtom(d->display, "_NET_WM_NAME", 0);
    d->utf8String = XInternAtom(d->display, "UTF8_STRING", 0);
    d->netWmState = XInternAtom(d->display, "_NET_WM_STATE", 0);
    d->netWmStateMaxVert = XInternAtom(d->display, "_NET_WM_STATE_MAXIMIZED_VERT", 0);
    d->netWmStateMaxHorz = XInternAtom(d->display, "_NET_WM_STATE_MAXIMIZED_HORZ", 0);
    d->netWmStateFullscreen = XInternAtom(d->display, "_NET_WM_STATE_FULLSCREEN", 0);
    d->netWmStateSkipTaskbar = XInternAtom(d->display, "_NET_WM_STATE_SKIP_TASKBAR", 0);
    d->netWmMoveResize = XInternAtom(d->display, "_NET_WM_MOVERESIZE", 0);
    d->motifWmHints = XInternAtom(d->display, "_MOTIF_WM_HINTS", 0);
    d->netWorkarea = XInternAtom(d->display, "_NET_WORKAREA", 0);
    d->netCurrentDesktop = XInternAtom(d->display, "_NET_CURRENT_DESKTOP", 0);
    d->clipboardAtom = XInternAtom(d->display, "CLIPBOARD", 0);
    d->targetsAtom = XInternAtom(d->display, "TARGETS", 0);
    d->textMime = XInternAtom(d->display, "text/plain;charset=utf-8", 0);
    d->textPlain = XInternAtom(d->display, "text/plain", 0);
    d->selectionProp = XInternAtom(d->display, "KWIK_SELECTION", 0);
    d->pasteProp = XInternAtom(d->display, "KWIK_PASTE", 0);

    d->window = XCreateSimpleWindow(d->display, d->root, 0, 0, static_cast<unsigned int>(width_),
                                    static_cast<unsigned int>(height_), 0, 0, 0);
    if (!d->window) {
        Log::error("PlatformWindowX11::Create: XCreateSimpleWindow 失败");
        Destroy();
        return false;
    }
    XSelectInput(d->display, d->window,
                 ExposureMask | StructureNotifyMask | KeyPressMask | KeyReleaseMask | ButtonPressMask |
                     ButtonReleaseMask | PointerMotionMask | FocusChangeMask | PropertyChangeMask |
                     EnterWindowMask | LeaveWindowMask);

    // 标题（UTF-8 _NET_WM_NAME + 旧 WM_NAME）
    XStoreName(d->display, d->window, title.c_str());
    XChangeProperty(d->display, d->window, d->netWmName, d->utf8String, 8, PropModeReplace,
                    reinterpret_cast<const unsigned char *>(title.c_str()), static_cast<int>(title.size()));
    XClassHint classHint{};
    classHint.res_name = const_cast<char *>("kwik-ui");
    classHint.res_class = const_cast<char *>("KwiK");
    XSetClassHint(d->display, d->window, &classHint);
    XSetWMProtocols(d->display, d->window, &d->wmDeleteWindow, 1);

    // 初始尺寸约束
    XSizeHints hints{};
    hints.flags = PSize;
    hints.width = width_;
    hints.height = height_;
    if (!resizable_) {
        hints.flags |= PMinSize | PMaxSize;
        hints.min_width = hints.max_width = width_;
        hints.min_height = hints.max_height = height_;
    }
    XSetWMNormalHints(d->display, d->window, &hints);

    // 装饰：Normal 默认有边框；Borderless/Transparent 走 Motif hints 去边框
    if (decoration_ == WindowDecoration::Borderless || decoration_ == WindowDecoration::Transparent) {
        applyMotifHints(d, decoration_);
    }

    // 初始 _NET_WM_STATE（全屏 / 不进任务栏）
    std::vector<Atom> states;
    if (fullscreen_) states.push_back(d->netWmStateFullscreen);
    if (!options.showInTaskbar) states.push_back(d->netWmStateSkipTaskbar);
    if (!states.empty()) {
        std::vector<unsigned long> raw;
        for (Atom a : states) raw.push_back(static_cast<unsigned long>(a));
        XChangeProperty(d->display, d->window, d->netWmState, XA_ATOM, 32, PropModeReplace,
                        reinterpret_cast<unsigned char *>(raw.data()), static_cast<int>(raw.size()));
    }

    // 输入法（XIM）：失败时保留 ASCII 键盘路径，不阻断窗口创建
    openXim(d);

    // 键盘自动重复可检测（避免真假 Release/KeyPress 对）— 不支持时忽略
    {
        int supported = 0;
        XkbSetDetectableAutoRepeat(d->display, 1, &supported);
    }

    d->nativeHandle.display = d->display;
    d->nativeHandle.window = static_cast<unsigned long>(d->window);
    d->appliedCursorGlyph = 0;
    applyCursor(d, glyphForCursorShape(CursorShape::Default));

    XFlush(d->display);
    Log::info("PlatformWindowX11: 创建成功 {}x{}（X11 {}，XIM {}，无边框 {}）", width_, height_,
              DisplayString(d->display), d->xic ? "可用" : "不可用",
              decoration_ == WindowDecoration::Normal ? "关" : "开");
    return true;
}

void PlatformWindowX11::Destroy() {
    auto *d = static_cast<X11Impl *>(impl_);
    if (!d) return;
    d->running = false;
    if (d->display) {
        for (auto &entry : d->cursorCache) {
            if (entry.second) XFreeCursor(d->display, entry.second);
        }
        d->cursorCache.clear();
        if (d->xic) {
            XDestroyIC(d->xic);
            d->xic = nullptr;
        }
        if (d->xim) {
            XCloseIM(d->xim);
            d->xim = nullptr;
        }
        if (d->window) {
            XDestroyWindow(d->display, d->window);
            d->window = 0;
        }
        XCloseDisplay(d->display);
        d->display = nullptr;
    }
    delete d;
    impl_ = nullptr;
    width_ = 0;
    height_ = 0;
}

void PlatformWindowX11::Show() {
    auto *d = static_cast<X11Impl *>(impl_);
    if (!d || !d->display || !d->window) return;
    XMapRaised(d->display, d->window);
    // 聚焦在 MapNotify 后执行（窗口未 viewable 时 XSetInputFocus 会 BadMatch）；
    // 有 WM 时也会按 WM 策略接管焦点
    XFlush(d->display);
}

void PlatformWindowX11::Hide() {
    auto *d = static_cast<X11Impl *>(impl_);
    if (!d || !d->display || !d->window) return;
    XUnmapWindow(d->display, d->window);
    XFlush(d->display);
}

void PlatformWindowX11::GetSize(int *width, int *height) const {
    if (width) *width = width_ > 0 ? width_ : 1;
    if (height) *height = height_ > 0 ? height_ : 1;
}

void PlatformWindowX11::GetPhysicalSize(int *width, int *height) const {
    if (width) *width = width_ > 0 ? width_ : 1;
    if (height) *height = height_ > 0 ? height_ : 1;
}

float PlatformWindowX11::GetDpiScale() const {
    return s0_ > 0.0f ? s0_ : 1.0f;
}

void PlatformWindowX11::GetDesignSize(int *width, int *height) const {
    if (width) *width = designWidth_;
    if (height) *height = designHeight_;
}

void PlatformWindowX11::GetScreenWorkArea(int *width, int *height) {
    ensureX11Initialized();
    auto *d = static_cast<X11Impl *>(impl_);
    int w = 0, h = 0;
    if (d && d->display) {
        if (queryWorkArea(d->display, d->screen, &w, &h)) {
            if (width) *width = w;
            if (height) *height = h;
            return;
        }
    } else {
        // 契约允许 Create() 前查询：临时开连接查 _NET_WORKAREA
        Display *tmp = XOpenDisplay(nullptr);
        if (tmp) {
            if (queryWorkArea(tmp, DefaultScreen(tmp), &w, &h)) {
                XCloseDisplay(tmp);
                if (width) *width = w;
                if (height) *height = h;
                return;
            }
            XCloseDisplay(tmp);
        }
    }
    if (width) *width = w > 0 ? w : 1920;
    if (height) *height = h > 0 ? h : 1080;
}

bool PlatformWindowX11::LockBackBuffer(void **pixels, int *stride) {
    (void)pixels;
    (void)stride;
    return false;
}

void PlatformWindowX11::UnlockBackBuffer() {}

void PlatformWindowX11::Present() {}

void *PlatformWindowX11::GetNativeHandle() const {
    auto *d = static_cast<const X11Impl *>(impl_);
    return d ? const_cast<X11NativeHandle *>(&d->nativeHandle) : nullptr;
}

void PlatformWindowX11::SetRawEventCallback(RawEventCallback callback) {
    rawCallback_ = std::move(callback);
}

void PlatformWindowX11::emit(const RawEvent &event) {
    if (rawCallback_) rawCallback_(event);
}

// ============================================================================
// 事件泵
// ============================================================================
void PlatformWindowX11::PollEvents() {
    auto *d = static_cast<X11Impl *>(impl_);
    if (!d || !d->display) return;
    while (d->display && XPending(d->display) > 0) {
        XEvent ev{};
        XNextEvent(d->display, &ev);
        if (!impl_) return;
        if (XFilterEvent(&ev, d->window)) continue;
        switch (ev.type) {
        case ClientMessage: {
            if (ev.xclient.message_type == d->wmProtocols &&
                static_cast<Atom>(ev.xclient.data.l[0]) == d->wmDeleteWindow) {
                RawEvent e;
                e.device = RawEvent::Device::Window;
                e.action = RawEvent::Action::WindowClose;
                d->send(e);
            }
            break;
        }
        case MapNotify: {
            if (ev.xmap.window != d->window) break;
            // 映射完成（viewable）后请求焦点，保证键盘/XIM 初始可用；失败由
            // x11ErrorHandler 记录，不退出进程
            XSetInputFocus(d->display, d->window, RevertToParent, CurrentTime);
            XFlush(d->display);
            break;
        }
        case ConfigureNotify: {
            if (ev.xconfigure.window != d->window) break;
            const int nw = ev.xconfigure.width > 0 ? ev.xconfigure.width : 1;
            const int nh = ev.xconfigure.height > 0 ? ev.xconfigure.height : 1;
            if (nw != d->width || nh != d->height) {
                d->width = nw;
                d->height = nh;
                width_ = nw;
                height_ = nh;
                d->resizeEventPending = true;
                d->resizeEventW = nw;
                d->resizeEventH = nh;
            }
            break;
        }
        case PropertyNotify: {
            if (ev.xproperty.window == d->window && ev.xproperty.atom == d->netWmState) readWmState(d);
            break;
        }
        case Expose: {
            if (ev.xexpose.window == d->window && ev.xexpose.count == 0) {
                RawEvent e;
                e.device = RawEvent::Device::Window;
                e.action = RawEvent::Action::WindowPaint;
                d->send(e);
            }
            break;
        }
        case FocusIn: {
            if (ev.xfocus.window != d->window) break;
            if (d->xic) XSetICFocus(d->xic);
            RawEvent e;
            e.device = RawEvent::Device::Window;
            e.action = RawEvent::Action::WindowFocusIn;
            d->send(e);
            break;
        }
        case FocusOut: {
            if (ev.xfocus.window != d->window) break;
            if (d->xic) XUnsetICFocus(d->xic);
            RawEvent e;
            e.device = RawEvent::Device::Window;
            e.action = RawEvent::Action::WindowFocusOut;
            d->send(e);
            break;
        }
        case EnterNotify: {
            if (ev.xcrossing.window != d->window) break;
            d->pointerX = ev.xcrossing.x;
            d->pointerY = ev.xcrossing.y;
            updateHoverCursor(d);
            break;
        }
        case MotionNotify: {
            if (ev.xmotion.window != d->window) break;
            d->pointerX = ev.xmotion.x;
            d->pointerY = ev.xmotion.y;
            updateHoverCursor(d);
            RawEvent e;
            e.device = RawEvent::Device::Mouse;
            e.action = RawEvent::Action::Move;
            e.x = static_cast<float>(d->pointerX);
            e.y = static_cast<float>(d->pointerY);
            d->send(e);
            break;
        }
        case ButtonPress:
        case ButtonRelease: {
            if (ev.xbutton.window != d->window) break;
            const bool pressed = ev.type == ButtonPress;
            d->pointerX = ev.xbutton.x;
            d->pointerY = ev.xbutton.y;
            const unsigned int b = ev.xbutton.button;
            if (pressed && (b == 4 || b == 5 || b == 6 || b == 7)) {
                RawEvent e;
                e.device = RawEvent::Device::Mouse;
                e.action = RawEvent::Action::Scroll;
                e.deltaMode = ScrollDeltaMode::Line;
                if (b == 4) e.scrollY = 1.0f;
                else if (b == 5) e.scrollY = -1.0f;
                else if (b == 6) e.scrollX = 1.0f;
                else if (b == 7) e.scrollX = -1.0f;
                e.x = static_cast<float>(d->pointerX);
                e.y = static_cast<float>(d->pointerY);
                d->send(e);
                break;
            }
            if (b == 1 && d->borderless()) {
                if (pressed) {
                    d->titlebarPress = false;
                    const WindowHitZone zone = hitZoneAt(d, ev.xbutton.x, ev.xbutton.y, true);
                    if (isEdgeZone(zone) && d->canResize() && !d->maximized) {
                        int dir = 8;
                        switch (zone) {
                        case WindowHitZone::TopLeft: dir = 0; break;
                        case WindowHitZone::Top: dir = 1; break;
                        case WindowHitZone::TopRight: dir = 2; break;
                        case WindowHitZone::Right: dir = 3; break;
                        case WindowHitZone::BottomRight: dir = 4; break;
                        case WindowHitZone::Bottom: dir = 5; break;
                        case WindowHitZone::BottomLeft: dir = 6; break;
                        case WindowHitZone::Left: dir = 7; break;
                        default: break;
                        }
                        sendMoveResize(d, dir, ev.xbutton.x_root, ev.xbutton.y_root);
                        d->titlebarPress = true;
                        d->dragPressValid = false;
                        break;
                    }
                    if (zone == WindowHitZone::Caption) {
                        const auto now = std::chrono::steady_clock::now();
                        const bool dbl = d->dragPressValid &&
                                         now - d->lastDragPressTime < std::chrono::milliseconds(400) &&
                                         std::abs(ev.xbutton.x - d->lastDragPressX) <= 4.0 &&
                                         std::abs(ev.xbutton.y - d->lastDragPressY) <= 4.0;
                        if (dbl) {
                            d->dragPressValid = false;
                            if (d->maximized) RestoreWindow();
                            else MaximizeWindow();
                        } else {
                            d->dragPressValid = true;
                            d->lastDragPressTime = now;
                            d->lastDragPressX = ev.xbutton.x;
                            d->lastDragPressY = ev.xbutton.y;
                            sendMoveResize(d, 8, ev.xbutton.x_root, ev.xbutton.y_root);
                        }
                        d->titlebarPress = true;
                        break;
                    }
                    d->dragPressValid = false;
                } else if (d->titlebarPress) {
                    d->titlebarPress = false;
                    d->dragPressValid = false;
                    break;
                }
            }
            std::uint8_t btn = 0;
            if (b == 1) btn = 1;
            else if (b == 3) btn = 2;    // X11 右键=3 → RawEvent 右键=2
            else if (b == 2) btn = 3;    // X11 中键=2 → RawEvent 中键=3
            else break;
            RawEvent e;
            e.device = RawEvent::Device::Mouse;
            e.action = pressed ? RawEvent::Action::Down : RawEvent::Action::Up;
            e.x = static_cast<float>(d->pointerX);
            e.y = static_cast<float>(d->pointerY);
            e.button = btn;
            d->send(e);
            break;
        }
        case KeyPress: {
            if (ev.xkey.window != d->window) break;
            handleKeyPress(d, ev.xkey);
            break;
        }
        case KeyRelease: {
            if (ev.xkey.window != d->window) break;
            handleKeyRelease(d, ev.xkey);
            break;
        }
        case SelectionRequest: {
            processSelectionRequest(d, ev.xselectionrequest);
            break;
        }
        case SelectionClear: {
            if (ev.xselectionclear.selection == d->clipboardAtom && ev.xselectionclear.window == d->window) {
                d->ownsSelection = false;
                d->clipboardCustom.clear();
                d->clipboardCustomOrder.clear();
            }
            break;
        }
        default: break;
        }
    }
    if (d->display) XFlush(d->display);
    flushResizeEvent(d);
}

void PlatformWindowX11::WaitEvents() {
    auto *d = static_cast<X11Impl *>(impl_);
    if (!d || !d->display) return;
    if (XPending(d->display) == 0) {
        pollfd p{ConnectionNumber(d->display), POLLIN, 0};
        ::poll(&p, 1, -1);
    }
    PollEvents();
}

int PlatformWindowX11::BeginBlockingPoll(bool *readHeld) {
    auto *d = static_cast<X11Impl *>(impl_);
    if (readHeld) *readHeld = false;
    if (!d || !d->display) return -1;
    if (readHeld) *readHeld = true;
    return ConnectionNumber(d->display);
}

void PlatformWindowX11::FinishBlockingPoll(bool fdReadable) {
    (void)fdReadable;    // Xlib ConnectionNumber 直接由 PollEvents 的 XNextEvent 读取
}

// ============================================================================
// 窗口定制与控制
// ============================================================================
void PlatformWindowX11::SetDecoration(WindowDecoration decoration) {
    decoration_ = decoration;
    auto *d = static_cast<X11Impl *>(impl_);
    if (!d || !d->display || !d->window) return;
    applyMotifHints(d, decoration_);
    XFlush(d->display);
}

void PlatformWindowX11::SetDragRegions(const std::vector<DragRegion> &regions) {
    dragRegions_ = regions;
}

void PlatformWindowX11::SetShape(const std::vector<std::pair<int, int>> &polygon) {
    (void)polygon;    // 首版不接 XShape（与 Wayland 同边界）
}

void PlatformWindowX11::SetShapeMask(const std::uint8_t *maskData, int width, int height) {
    (void)maskData;
    (void)width;
    (void)height;
}

void PlatformWindowX11::SetResizable(bool resizable) {
    resizable_ = resizable;
    auto *d = static_cast<X11Impl *>(impl_);
    if (!d || !d->display || !d->window) return;
    XSizeHints hints{};
    hints.flags = PSize;
    hints.width = width_ > 0 ? width_ : 1;
    hints.height = height_ > 0 ? height_ : 1;
    if (!resizable_) {
        hints.flags |= PMinSize | PMaxSize;
        hints.min_width = hints.max_width = hints.width;
        hints.min_height = hints.max_height = hints.height;
    }
    XSetWMNormalHints(d->display, d->window, &hints);
    updateHoverCursor(d);
    XFlush(d->display);
}

void PlatformWindowX11::SetCursorShape(CursorShape shape) {
    auto *d = static_cast<X11Impl *>(impl_);
    if (!d) return;
    d->hoverCursorShape = shape;
    updateHoverCursor(d);
}

void PlatformWindowX11::MinimizeWindow() {
    auto *d = static_cast<X11Impl *>(impl_);
    if (!d || !d->display || !d->window) return;
    XIconifyWindow(d->display, d->window, d->screen);
    XFlush(d->display);
}

void PlatformWindowX11::MaximizeWindow() {
    auto *d = static_cast<X11Impl *>(impl_);
    if (!d) return;
    sendNetWmStateMsg(d, 1, d->netWmStateMaxVert, d->netWmStateMaxHorz);
}

void PlatformWindowX11::RestoreWindow() {
    auto *d = static_cast<X11Impl *>(impl_);
    if (!d) return;
    sendNetWmStateMsg(d, 0, d->netWmStateMaxVert, d->netWmStateMaxHorz);
    if (d->fullscreenActive) sendNetWmStateMsg(d, 0, d->netWmStateFullscreen, 0);
}

bool PlatformWindowX11::IsWindowMaximized() const {
    auto *d = static_cast<const X11Impl *>(impl_);
    return d && d->maximized;
}

void PlatformWindowX11::CloseWindow() {
    RawEvent e;
    e.device = RawEvent::Device::Window;
    e.action = RawEvent::Action::WindowClose;
    emit(e);
}

// ============================================================================
// 剪贴板
// ============================================================================
bool PlatformWindowX11::SetClipboardText(const std::string &text) {
    auto *d = static_cast<X11Impl *>(impl_);
    if (!d || !d->display || !d->window) return false;
    d->clipboardText = text;
    d->clipboardCustom.clear();
    d->clipboardCustomOrder.clear();
    XSetSelectionOwner(d->display, d->clipboardAtom, d->window, CurrentTime);
    d->ownsSelection = XGetSelectionOwner(d->display, d->clipboardAtom) == d->window;
    XFlush(d->display);
    return d->ownsSelection;
}

bool PlatformWindowX11::GetClipboardText(std::string &out) {
    auto *d = static_cast<X11Impl *>(impl_);
    if (!d || !d->display || !d->window) return false;
    if (d->ownsSelection) {
        out = d->clipboardText;
        return true;
    }
    if (readSelectionTarget(d, d->utf8String, out)) return true;
    if (readSelectionTarget(d, d->textMime, out)) return true;
    if (readSelectionTarget(d, d->textPlain, out)) return true;
    return readSelectionTarget(d, XA_STRING, out);
}

bool PlatformWindowX11::SetClipboardCustom(const char *fmtName, const std::string &bytes) {
    auto *d = static_cast<X11Impl *>(impl_);
    if (!d || !d->display || !d->window || !fmtName || !*fmtName) return false;
    if (!d->ownsSelection) return false;    // 与 Wayland 同口径：需先持有 selection
    const Atom a = XInternAtom(d->display, fmtName, 0);
    if (!a) return false;
    if (d->clipboardCustom.find(a) == d->clipboardCustom.end()) d->clipboardCustomOrder.push_back(a);
    d->clipboardCustom[a] = bytes;
    return true;
}

bool PlatformWindowX11::GetClipboardCustom(const char *fmtName, std::string &out) {
    auto *d = static_cast<X11Impl *>(impl_);
    if (!d || !d->display || !d->window || !fmtName || !*fmtName) return false;
    const Atom a = XInternAtom(d->display, fmtName, 0);
    if (!a) return false;
    if (d->ownsSelection) {
        const auto it = d->clipboardCustom.find(a);
        if (it == d->clipboardCustom.end()) return false;
        out = it->second;
        return true;
    }
    return readSelectionTarget(d, a, out);
}

// ============================================================================
// 系统输入法（XIM）
// ============================================================================
bool PlatformWindowX11::ShowKeyboard(const TextInputTraits &traits) {
    (void)traits;
    auto *d = static_cast<X11Impl *>(impl_);
    return d && d->xic != nullptr;
}

void PlatformWindowX11::HideKeyboard() {}

void PlatformWindowX11::SetImeTextCallback(ImeTextCallback callback) {
    imeCallback_ = std::move(callback);    // XIM 提交经 RawEvent::TextInput，不回送全文镜像
}
