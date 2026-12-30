module;    // 全局模块片段开始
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

// DPI 感知: 高 DPI 屏上使用物理像素，避免坐标空间错位导致模糊
#ifndef DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 ((HANDLE) - 4)
#endif

#include <windows.h>
#include <imm.h>    // ImmAssociateContext / ImmNotifyIME / ImmDisableIME（IME 懒挂载/禁用策略）
// C 库函数全局名（std 模块不导出 C 函数 using 声明）；string.h 无 C++ 包装，直通纯 C
#include <string.h>
#include <stdlib.h>

module kwik.platform.win32_window;

import kwik.platform.window;    // WindowOptions / WindowDecoration / kBaselineScreen*
import kwik.core.types;         // DragRegion / WindowHitZone / ComputeFramelessHitTest
import kwik.core.keys;          // 语义键码（Win32 VK 直通 + 命名层；未知 VK 归 Unknown）
import kwik.utils.string_utils;
import kwik.core.log;
import kwik.event;

// 全局窗口映射：HWND -> 对象指针
static std::map<HWND, PlatformWindowWin32 *> g_windowMap;

// 模态循环精简泵定时器 ID（WM_TIMER 过滤用；文件局部常量避免污染公共面）
static constexpr UINT_PTR kModalPumpTimerId_ = 2;

// 本线程是否已创建过顶层窗口：ImmDisableIME 必须在首个顶层窗口收到 WM_CREATE 前
// 调用（线程级、不可逆），后续窗口无法补做真正的进程/线程级 IME 禁用。
static thread_local bool tImeThreadWindowCreated = false;

// [测试专用] golden image 固定渲染比例 begin
// S₀ 默认随显示器工作区变化（基线图跨机不可比）；KWIK_FORCE_SCALE=1 时
// Create/GetSize/CurrentS0 统一按该系数换算，保证离屏基线可复现。
static float ForcedS0() {
    static const float forced = [] {
        const char *s = ::getenv("KWIK_FORCE_SCALE");
        if (!s || !*s) return 0.0f;
        float v = static_cast<float>(::atof(s));
        return v > 0.0f ? v : 0.0f;
    }();
    return forced;
}
// [测试专用] golden image 固定渲染比例 end

// 按指定 DPI 计算含装饰的窗口外框尺寸。新 DPI 生效前 AdjustWindowRect 仍
// 按当前 DPI 折算，200%→100% 会把非客户区多算一圈（客户区偏大 10~30px）。
// AdjustWindowRectExForDpi 为 Win10 1607+ 接口，旧系统回退（尺寸由出循环
// Refit 的二次校正兜底）。
using PfnAdjustWindowRectExForDpi = BOOL(WINAPI *)(LPRECT, DWORD, BOOL, DWORD, UINT);
static void AdjustWindowRectForDpi(HWND hwnd, RECT &rc, UINT dpi) {
    static PfnAdjustWindowRectExForDpi fn = [] {
        HMODULE u = GetModuleHandleW(L"user32.dll");
        return u ? reinterpret_cast<PfnAdjustWindowRectExForDpi>(GetProcAddress(u, "AdjustWindowRectExForDpi"))
                 : nullptr;
    }();
    DWORD style = DWORD(GetWindowLongPtrW(hwnd, GWL_STYLE));
    DWORD exStyle = DWORD(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
    if (fn && dpi > 0) {
        fn(&rc, style, FALSE, exStyle, dpi);
    } else {
        AdjustWindowRect(&rc, style, FALSE);
    }
}

// 显示器有效 DPI（shcore GetDpiForMonitor；不可用时返回 false）。
// WM_GETDPISCALEDSIZE 里用新 DPI 反查目标屏：拖动抓取点可能仍在旧屏，
// 不能只按光标或窗口矩形判定。
using PfnGetDpiForMonitor = HRESULT(WINAPI *)(HMONITOR, int, UINT *, UINT *);
static bool MonitorDpi(HMONITOR hMon, UINT &dpi) {
    static PfnGetDpiForMonitor fn = [] {
        HMODULE s = LoadLibraryW(L"shcore.dll");
        return s ? reinterpret_cast<PfnGetDpiForMonitor>(GetProcAddress(s, "GetDpiForMonitor")) : nullptr;
    }();
    UINT x = 0, y = 0;
    if (!fn || !hMon || FAILED(fn(hMon, 0 /* MDT_EFFECTIVE_DPI */, &x, &y)) || x == 0) return false;
    dpi = x;
    return true;
}

// ============================================================================
// 构造与析构
// ============================================================================
PlatformWindowWin32::PlatformWindowWin32() = default;
PlatformWindowWin32::~PlatformWindowWin32() {
    Destroy();
}

// ============================================================================
// 窗口生命周期
// ============================================================================
bool PlatformWindowWin32::Create(const std::string &title, int width, int height) {
    return Create(title, width, height, WindowOptions{});
}

bool PlatformWindowWin32::Create(const std::string &title, int width, int height, const WindowOptions &options) {
    // DPI 感知
    {
        typedef BOOL(WINAPI * PfnSetProcessDpiAwarenessContext)(HANDLE);
        HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
        if (hUser32) {
            auto pfn = (PfnSetProcessDpiAwarenessContext)GetProcAddress(hUser32, "SetProcessDpiAwarenessContext");
            if (pfn) pfn((HANDLE)(-4));
        }
    }

    // 保存原始设计尺寸，供后续 DPI/屏幕切换时重新计算窗口大小
    designWidth_ = width;
    designHeight_ = height;
    decoration_ = options.decoration;
    imePolicy_ = options.imePolicy;
    savedImeContext_ = nullptr;
    imeAttached_ = false;

    // ── IME 禁用策略：必须在当前线程首个顶层窗口收到 WM_CREATE 前调用，
    //    线程级不可逆（之后无法再恢复 IME）。首窗后调用仅退化为解除本窗口关联。
    if (imePolicy_ == ImePolicy::Disabled) {
        if (!tImeThreadWindowCreated) {
            ImmDisableIME(0);    // 0 = 当前线程（-1 = 进程全部线程）
        } else {
            Log::warn("WindowOptions::imePolicy=Disabled 在首个顶层窗口创建后调用，仅解除本窗口 IME 关联");
        }
    }

    // ── 设计分辨率模式：初始窗口 = 设计稿 × S₀
    //    S₀ = 主屏整屏分辨率 ÷ 基准屏(1920×1080)，与系统 DPI 无关；
    //    占屏比恒 ≈67%（1280/1920），任务栏高度不参与比例（换屏不缩水），
    //    纵横比由双向取小保证安全 ──
    int availW = GetSystemMetrics(SM_CXSCREEN);
    int availH = GetSystemMetrics(SM_CYSCREEN);
    if (availW <= 0) availW = kBaselineScreenW;
    if (availH <= 0) availH = kBaselineScreenH;
    float s0w = (float)availW / kBaselineScreenW;
    float s0h = (float)availH / kBaselineScreenH;
    float S0 = s0w < s0h ? s0w : s0h;
    if (float forced = ForcedS0(); forced > 0.0f) S0 = forced;    // [测试专用] golden image 定尺

    int scaledW = (int)(width * S0);
    int scaledH = (int)(height * S0);
    Log::info("[Fit] S0={} client={}x{} screen={}x{}", S0, scaledW, scaledH, GetSystemMetrics(SM_CXSCREEN),
              GetSystemMetrics(SM_CYSCREEN));

    // 物理钳制：设计×DPI 若超出主屏工作区则等比缩小，窗口永不超屏
    {
        RECT wa;
        if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0)) {
            int availW = (wa.right - wa.left) - 32;    // 余量含标题栏/边框
            int availH = (wa.bottom - wa.top) - 32;
            float sc = std::min(1.0f, std::min((float)availW / scaledW, (float)availH / scaledH));
            if (sc < 1.0f) {
                Log::info("[DPI] clamp x{} -> {}x{}", sc, (int)(scaledW * sc), (int)(scaledH * sc));
                scaledW = (int)(scaledW * sc);
                scaledH = (int)(scaledH * sc);
            }
        }
    }

    // 注册窗口类（图标在窗口创建后按 options.iconPath 用每窗 WM_SETICON
    // 应用——不写共享类图标，避免多窗口互相覆盖/释放后类指向悬空句柄）
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandle(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    // 背景刷置空：窗口内容由 GPU present 经 DWM 合成，GDI 背景刷只会在
    // resize 空窗期擦出黑边（配合 WM_ERASEBKGND 返回 1 双保险）
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"KwikUIWindowClass";
    RegisterClassExW(&wc);

    // ── 装饰/样式 ──
    // Normal ：WS_OVERLAPPEDWINDOW（系统标题栏，窗口尺寸含装饰）
    // Borderless：WS_POPUP|WS_THICKFRAME（去标题栏但保留原生缩放边缘 +
    //   Aero Snap；非客户区由 WM_NCCALCSIZE 归零 → 客户区铺满整窗），
    //   窗口尺寸即客户区尺寸（不再 AdjustWindowRect）
    // Transparent：分层窗口（异形），维持旧口径
    DWORD style = WS_OVERLAPPEDWINDOW;
    DWORD exStyle = 0;
    bool frameInset = true;    // 窗口矩形是否含系统装饰（决定 AdjustWindowRect）
    switch (options.decoration) {
    case WindowDecoration::Borderless:
        style = WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU;
        frameInset = false;
        if (options.showInTaskbar) exStyle |= WS_EX_APPWINDOW;
        break;
    case WindowDecoration::Transparent:
        style = WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU;
        exStyle |= WS_EX_LAYERED;
        frameInset = false;
        if (options.showInTaskbar) exStyle |= WS_EX_APPWINDOW;
        break;
    case WindowDecoration::Normal:
    default:
        break;
    }
    if (!options.resizable && options.decoration == WindowDecoration::Normal) {
        style &= ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
    }

    int windowWidth = scaledW, windowHeight = scaledH;
    if (frameInset) {
        RECT rect = {0, 0, scaledW, scaledH};
        AdjustWindowRect(&rect, style, FALSE);
        windowWidth = rect.right - rect.left;
        windowHeight = rect.bottom - rect.top;
    }
    // 居中
    int screenWidth = GetSystemMetrics(SM_CXSCREEN);
    int screenHeight = GetSystemMetrics(SM_CYSCREEN);
    int posX = (screenWidth - windowWidth) / 2;
    int posY = (screenHeight - windowHeight) / 2;
    std::wstring wtitle = Utf8ToWide(title);
    hwnd_ = CreateWindowExW(exStyle, L"KwikUIWindowClass", wtitle.c_str(), style, posX, posY, windowWidth,
                            windowHeight, nullptr, nullptr, GetModuleHandle(nullptr), this);
    if (!hwnd_) return false;
    tImeThreadWindowCreated = true;
    g_windowMap[hwnd_] = this;
    hdc_ = GetDC(hwnd_);
    width_ = scaledW;
    height_ = scaledH;
    windowState_ = 0;

    // ── IME 懒挂载：Lazy/Disabled 默认解除本窗口输入法关联（保存旧 HIMC），
    //    避免纯展示窗口在获得前台焦点时被 TSF/第三方输入法加载 DLL/资源；
    //    Lazy 的文本控件获焦时由 ShowKeyboard 恢复关联。Attached 保持旧行为。
    if (imePolicy_ != ImePolicy::Attached) {
        savedImeContext_ = static_cast<void *>(ImmAssociateContext(hwnd_, nullptr));
        imeAttached_ = false;
    } else {
        imeAttached_ = true;
    }

    // ── 图标（窗口/任务栏/Alt-Tab）+ 无边框 Win11 圆角 ──
    // 资源图标签优先（exe 嵌入，发布单 exe 不依赖外部文件）；失败回退
    // iconPath（Debug 构建不嵌 RC 时仍用外部 assets 图标）
    if (options.iconResourceId <= 0 || !ApplyIconResource(options.iconResourceId)) {
        if (!options.iconPath.empty()) ApplyIconPath(options.iconPath);
    }
    if (options.decoration == WindowDecoration::Borderless) {
        // Win11 圆角（动态加载 dwmapi，Win10 无此属性自动降级为直角）；
        // 阴影由 WS_THICKFRAME 的 DWM 系统阴影提供
        using PfnDwmSetWindowAttribute = HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
        if (HMODULE dwm = LoadLibraryW(L"dwmapi.dll")) {
            auto setAttr = (PfnDwmSetWindowAttribute)GetProcAddress(dwm, "DwmSetWindowAttribute");
            if (setAttr) {
                constexpr DWORD kCornerPreference = 33;    // DWMWA_WINDOW_CORNER_PREFERENCE
                constexpr int kRound = 2;                  // DWMWCP_ROUND
                setAttr(hwnd_, kCornerPreference, &kRound, sizeof(kRound));
            }
            FreeLibrary(dwm);
        }
    }
    return true;
}

void PlatformWindowWin32::Destroy() {
    // 释放位图缓冲区
    if (bitmap_) {
        DeleteObject(bitmap_);
        bitmap_ = nullptr;
        bitmapBits_ = nullptr;
    }

    // 释放设备上下文
    if (hdc_ && hwnd_) {
        ReleaseDC(hwnd_, hdc_);
        hdc_ = nullptr;
    }

    // 销毁窗口：解除/隐藏的 HIMC 在 DestroyWindow 前恢复关联，让系统随窗口
    // 正常回收；不恢复会让 detach 出来的上下文成为孤儿句柄。
    if (hwnd_ && savedImeContext_) {
        ImmAssociateContext(hwnd_, static_cast<HIMC>(savedImeContext_));
        savedImeContext_ = nullptr;
    }
    imeAttached_ = false;

    // 销毁窗口
    if (hwnd_) {
        DestroyWindow(hwnd_);
        g_windowMap.erase(hwnd_);
        hwnd_ = nullptr;
    }
    // 图标仅经 WM_SETICON 挂在各窗口上：窗口销毁后即可安全释放本窗句柄，
    // 不触碰全局窗口类图标（多窗口互不影响）。
    auto freeIcon = [](HICON &h) {
        if (h) {
            DestroyIcon(h);
            h = nullptr;
        }
    };
    freeIcon(hIconLarge_);
    freeIcon(hIconSmall_);
}

void PlatformWindowWin32::Show() {
    if (hwnd_) { ShowWindow(hwnd_, SW_SHOW); }
}

void PlatformWindowWin32::Hide() {
    if (hwnd_) { ShowWindow(hwnd_, SW_HIDE); }
}

// ============================================================================
// 系统 IME 契约（桌面 Win32）
//
// ImePolicy::Lazy 下窗口默认不关联 IME；只有焦点会话进入可编辑文本控件
// （KwikRuntime inputSession 监听器）才调用 ShowKeyboard 恢复 HIMC，失焦/
// 只读/运行时关闭调 HideKeyboard 取消组合并再次解除关联。
// ============================================================================
bool PlatformWindowWin32::ShowKeyboard(const TextInputTraits &traits) {
    (void)traits;
    if (!hwnd_) return false;
    if (imePolicy_ == ImePolicy::Disabled) return false;
    if (imePolicy_ == ImePolicy::Attached) return true;
    if (imeAttached_) return true;
    HIMC ctx = static_cast<HIMC>(savedImeContext_);
    if (!ctx) {
        // 创建时没有可保存的默认上下文（极少数无 IME 环境/后装输入法）：补建
        ctx = ImmCreateContext();
        if (!ctx) {
            Log::warn("ShowKeyboard: ImmCreateContext 失败，IME 保持未关联");
            return false;
        }
        savedImeContext_ = static_cast<void *>(ctx);
    }
    ImmAssociateContext(hwnd_, ctx);
    imeAttached_ = true;
    return true;
}

void PlatformWindowWin32::HideKeyboard() {
    if (!hwnd_ || imePolicy_ != ImePolicy::Lazy || !imeAttached_) return;
    // 失焦前取消尚未结束的组合，避免候选窗/半截拼音残留到下一次焦点
    HIMC ctx = ImmGetContext(hwnd_);
    if (ctx) {
        ImmNotifyIME(ctx, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
        ImmReleaseContext(hwnd_, ctx);
    }
    HIMC prev = ImmAssociateContext(hwnd_, nullptr);
    if (prev) savedImeContext_ = static_cast<void *>(prev);
    imeAttached_ = false;
}

void PlatformWindowWin32::GetSize(int *width, int *height) const {
    // 客户区逻辑尺寸（设计稿 px）：物理客户区 width_/height_ ÷ 屏固有
    // 系数 S₀（整屏÷基准屏，与 Create/RefitToNearestMonitor 同源，是
    // client=design×S₀ 的逆运算）。对外唯一消费方 js_getWindowSize 的
    // 注释契约即逻辑 px；窗口缩放 → 逻辑尺寸动态伸缩（响应式重排依据）。
    // 物理客户区内部另有 width_/height_ 原值，swapchain 同步不经过此处
    if (!hwnd_) {
        if (width) *width = width_;
        if (height) *height = height_;
        return;
    }
    HMONITOR hMon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    float s = 1.0f;
    if (hMon && GetMonitorInfoW(hMon, &mi)) {
        float sw = float(mi.rcMonitor.right - mi.rcMonitor.left) / kBaselineScreenW;
        float sh = float(mi.rcMonitor.bottom - mi.rcMonitor.top) / kBaselineScreenH;
        s = sw < sh ? sw : sh;
    }
    if (float forced = ForcedS0(); forced > 0.0f) s = forced;    // [测试专用] golden image 定尺
    int w = width_ / s, h = height_ / s;    // 静态截断即可：物理客户区本为整数 px，S₀ 误差 <1px 无感
    if (width) *width = w < 1 ? 1 : w;
    if (height) *height = h < 1 ? 1 : h;
}

void PlatformWindowWin32::GetPhysicalSize(int *width, int *height) const {
    // swapchain 口径：物理客户区原值（Win32 currentExtent 通常已定义，
    // 此出口用于 SurfaceCapabilities 未定义时的统一兜底）
    if (width) *width = width_;
    if (height) *height = height_;
}

// ============================================================================
// 软件渲染接口
// ============================================================================
bool PlatformWindowWin32::LockBackBuffer(void **pixels, int *stride) {
    if (!hwnd_) return false;

    // 创建DIB位图（如果尚未创建）
    if (!bitmap_) {
        BITMAPINFO bmi = {};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = width_;
        bmi.bmiHeader.biHeight = -height_;    // 从上到下
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        HDC screenDC = GetDC(nullptr);
        bitmap_ = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &bitmapBits_, nullptr, 0);
        ReleaseDC(nullptr, screenDC);
    }

    if (pixels) *pixels = bitmapBits_;
    if (stride) *stride = width_ * 4;    // 32bpp

    return bitmap_ != nullptr;
}

void PlatformWindowWin32::UnlockBackBuffer() {
    // DIB不需要解锁操作
}

void PlatformWindowWin32::Present() {
    if (!hwnd_ || !bitmap_) return;

    // 将位图绘制到窗口
    HDC memDC = CreateCompatibleDC(hdc_);
    HBITMAP oldBitmap = static_cast<HBITMAP>(SelectObject(memDC, bitmap_));
    BitBlt(hdc_, 0, 0, width_, height_, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBitmap);
    DeleteDC(memDC);
}

// ============================================================================
// 事件处理
// ============================================================================
void PlatformWindowWin32::PollEvents() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

void PlatformWindowWin32::WaitEvents() {
    MSG msg;
    if (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

// ============================================================================
// 窗口定制
// ============================================================================
void PlatformWindowWin32::SetDecoration(WindowDecoration decoration) {
    if (!hwnd_) return;

    decoration_ = decoration;
    LONG_PTR style = GetWindowLongPtrW(hwnd_, GWL_STYLE);
    LONG_PTR exStyle = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);

    switch (decoration) {
    case WindowDecoration::Borderless:
        // 无边框：去标题栏但保留 WS_THICKFRAME（原生缩放边缘/Aero Snap），
        // 非客户区经 WM_NCCALCSIZE 归零；WS_EX_APPWINDOW 保证任务栏可见
        style &= ~(WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX);
        style |= WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU;
        exStyle |= WS_EX_APPWINDOW;
        break;
    case WindowDecoration::Transparent:
        // 透明窗口
        style &= ~(WS_CAPTION | WS_SYSMENU | WS_THICKFRAME);
        style |= WS_POPUP;
        exStyle |= WS_EX_LAYERED;
        break;
    case WindowDecoration::Normal:
    default:
        // 恢复默认样式
        style |= WS_OVERLAPPEDWINDOW;
        exStyle &= ~WS_EX_APPWINDOW;
        break;
    }

    SetWindowLongPtrW(hwnd_, GWL_STYLE, style);
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, exStyle);
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
}

// ── 无边框拖拽区（逻辑像素 → 命中测试时按当前屏 S₀ 换算物理）──
void PlatformWindowWin32::SetDragRegions(const std::vector<DragRegion> &regions) { dragRegions_ = regions; }

void PlatformWindowWin32::MinimizeWindow() {
    if (hwnd_) ShowWindow(hwnd_, SW_MINIMIZE);
}

void PlatformWindowWin32::MaximizeWindow() {
    if (hwnd_) {
        if (IsZoomed(hwnd_)) return;
        ShowWindow(hwnd_, SW_MAXIMIZE);
    }
}

void PlatformWindowWin32::RestoreWindow() {
    if (hwnd_) ShowWindow(hwnd_, SW_RESTORE);
}

bool PlatformWindowWin32::IsWindowMaximized() const { return hwnd_ && IsZoomed(hwnd_) != 0; }

void PlatformWindowWin32::CloseWindow() {
    // 走 WM_CLOSE 生命周期（同点关闭按钮）：Application 收 WindowClose →
    // requestClose → 运行时按契约顺序 teardown，不在命令内同步销毁
    if (hwnd_) PostMessageW(hwnd_, WM_CLOSE, 0, 0);
}

bool PlatformWindowWin32::SetWindowIcon(const std::string &path) { return ApplyIconPath(path); }

// 加载 .ico 并应用到本窗口（每窗 WM_SETICON；任务栏/Alt-Tab 读取本窗大/小图标）
bool PlatformWindowWin32::ApplyIconPath(const std::string &path) {
    if (!hwnd_ || path.empty()) return false;
    std::wstring wpath = Utf8ToWide(path);
    HICON big = (HICON)LoadImageW(nullptr, wpath.c_str(), IMAGE_ICON, GetSystemMetrics(SM_CXICON),
                                  GetSystemMetrics(SM_CYICON), LR_LOADFROMFILE);
    HICON small = (HICON)LoadImageW(nullptr, wpath.c_str(), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                    GetSystemMetrics(SM_CYSMICON), LR_LOADFROMFILE);
    if (!big && !small) {
        Log::warn("[win32] 图标加载失败: {}", path);
        return false;
    }
    return ApplyIconHandles(big, small);
}

// 从 exe 资源段按 ID 加载图标（app.rc 的 ICON 资源）——发布单 exe 时
// 窗口/任务栏图标不依赖外部 .ico 文件。不带 LR_SHARED 返回独立副本，
// 生命周期与文件路径同口径（替换/析构时 DestroyIcon 安全）
bool PlatformWindowWin32::ApplyIconResource(int id) {
    if (!hwnd_ || id <= 0) return false;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    HICON big = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(id), IMAGE_ICON,
                                  GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    HICON small = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(id), IMAGE_ICON,
                                    GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    if (!big && !small) {
        Log::warn("[win32] 资源图标加载失败: id={}", id);
        return false;
    }
    return ApplyIconHandles(big, small);
}

// 应用图标句柄对：替换成员 → 仅本窗 WM_SETICON → 释放旧句柄
// （不写共享窗口类图标：多窗口各自持有一对 HICON，互不覆盖，析构时
//   本窗销毁后释放也不会令类图标悬空；先应用后释放旧句柄）
bool PlatformWindowWin32::ApplyIconHandles(HICON big, HICON small) {
    if (!big && !small) return false;
    HICON oldBig = hIconLarge_, oldSmall = hIconSmall_;
    hIconLarge_ = big;
    hIconSmall_ = small;
    if (big) SendMessageW(hwnd_, WM_SETICON, ICON_BIG, (LPARAM)big);
    if (small) SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, (LPARAM)small);
    if (oldBig && oldBig != big) DestroyIcon(oldBig);
    if (oldSmall && oldSmall != small) DestroyIcon(oldSmall);
    return true;
}

// 当前显示器 S₀（整屏 ÷ 基准屏；与 GetSize 的逻辑/物理换算同源）
float PlatformWindowWin32::CurrentS0() const {
    if (float forced = ForcedS0(); forced > 0.0f) return forced;    // [测试专用] golden image 定尺
    HMONITOR hMon = hwnd_ ? MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST) : nullptr;
    MONITORINFO mi{sizeof(mi)};
    if (hMon && GetMonitorInfoW(hMon, &mi)) {
        float sw = float(mi.rcMonitor.right - mi.rcMonitor.left) / kBaselineScreenW;
        float sh = float(mi.rcMonitor.bottom - mi.rcMonitor.top) / kBaselineScreenH;
        return sw < sh ? sw : sh;
    }
    return 1.0f;
}

// WM_NCHITTEST：边缘缩放带优先（原生语义），其次拖拽区 → HTCAPTION。
// 纯判定在 ComputeFramelessHitTest（core_tests 行为锁）；此处只做坐标换算。
LRESULT PlatformWindowWin32::HandleFramelessHitTest(LPARAM lParam) {
    POINT pt{(int)(short)LOWORD(lParam), (int)(short)HIWORD(lParam)};
    ScreenToClient(hwnd_, &pt);
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return HTCLIENT;
    // 拖拽区是逻辑坐标：按当前屏 S₀ 换算到物理客户区；最大化时拖拽区
    // 仍按 Caption 处理（系统负责"拖动还原"语义），边缘缩放带禁用
    const float s = CurrentS0();
    std::vector<DragRegion> phys;
    phys.reserve(dragRegions_.size());
    for (const auto &r : dragRegions_) {
        phys.push_back(DragRegion{r.x * s, r.y * s, r.width * s, r.height * s});
    }
    const int border = IsZoomed(hwnd_) ? 0 : 6;
    switch (ComputeFramelessHitTest(pt.x, pt.y, w, h, border, phys)) {
    case WindowHitZone::Caption: return HTCAPTION;
    case WindowHitZone::Left: return HTLEFT;
    case WindowHitZone::Right: return HTRIGHT;
    case WindowHitZone::Top: return HTTOP;
    case WindowHitZone::Bottom: return HTBOTTOM;
    case WindowHitZone::TopLeft: return HTTOPLEFT;
    case WindowHitZone::TopRight: return HTTOPRIGHT;
    case WindowHitZone::BottomLeft: return HTBOTTOMLEFT;
    case WindowHitZone::BottomRight: return HTBOTTOMRIGHT;
    case WindowHitZone::Client: default: return HTCLIENT;
    }
}

void PlatformWindowWin32::SetShape(const std::vector<std::pair<int, int>> &polygon) {
    if (!hwnd_) return;

    if (polygon.empty()) {
        // 恢复矩形窗口
        SetWindowRgn(hwnd_, nullptr, TRUE);
        return;
    }

    // 将多边形转换为POINT数组
    std::vector<POINT> pts;
    pts.reserve(polygon.size());
    for (const auto &p : polygon) { pts.push_back({p.first, p.second}); }

    // 创建多边形区域
    HRGN rgn = CreatePolygonRgn(pts.data(), static_cast<int>(pts.size()), ALTERNATE);
    SetWindowRgn(hwnd_, rgn, TRUE);    // 窗口获得区域所有权
}

void PlatformWindowWin32::SetShapeMask(const std::uint8_t *maskData, int width, int height) {
    if (!hwnd_ || !maskData) return;

    // 从遮罩创建区域
    HRGN rgn = nullptr;

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width;) {
            // 跳过透明区域
            if (maskData[y * width + x] == 0) {
                ++x;
                continue;
            }

            // 找到连续的不透明区域
            int startX = x;
            while (x < width && maskData[y * width + x] > 0) { ++x; }

            // 添加矩形到区域
            HRGN rectRgn = CreateRectRgn(startX, y, x, y + 1);
            if (!rgn) {
                rgn = rectRgn;
            } else {
                CombineRgn(rgn, rgn, rectRgn, RGN_OR);
                DeleteObject(rectRgn);
            }
        }
    }

    SetWindowRgn(hwnd_, rgn, TRUE);
}

void PlatformWindowWin32::SetResizable(bool resizable) {
    if (!hwnd_) return;

    LONG_PTR style = GetWindowLongPtrW(hwnd_, GWL_STYLE);

    if (resizable) {
        style |= WS_THICKFRAME;
    } else {
        style &= ~WS_THICKFRAME;
    }

    SetWindowLongPtrW(hwnd_, GWL_STYLE, style);
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
}

// ============================================================================
// SetCursorShape — 框架悬停链下发的指针形状（客户端区生效）
//
// Default 交回系统默认箭头（WM_SETCURSOR 走 DefWindowProc）；其余立即
// SetCursor 并把形状记入 cursorShape_，后续 WM_SETCURSOR 持续应用
// （系统每次移动都会重置光标，必须每帧消息内重设）。
// ============================================================================
namespace {
HCURSOR sysCursor(LPCSTR id) { return LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(id)); }    // 资源 ID 宏为窄字符指针
HCURSOR cursorHandleFor(CursorShape shape) {
    switch (shape) {
    case CursorShape::Pointer: return sysCursor(IDC_HAND);
    case CursorShape::Text: return sysCursor(IDC_IBEAM);
    case CursorShape::Move: return sysCursor(IDC_SIZEALL);
    case CursorShape::ResizeH: return sysCursor(IDC_SIZEWE);
    case CursorShape::ResizeV: return sysCursor(IDC_SIZENS);
    case CursorShape::NotAllowed: return sysCursor(IDC_NO);
    default: return nullptr;
    }
}
}    // namespace

void PlatformWindowWin32::SetCursorShape(CursorShape shape) {
    cursorShape_ = shape;
    if (!hwnd_) return;
    HCURSOR h = cursorHandleFor(shape);
    ::SetCursor(h ? h : sysCursor(IDC_ARROW));
}

// ============================================================================
// 窗口消息处理
// ============================================================================
LRESULT CALLBACK PlatformWindowWin32::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto it = g_windowMap.find(hwnd);
    if (it != g_windowMap.end()) { return it->second->HandleMessage(msg, wParam, lParam); }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT PlatformWindowWin32::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    // ── 无边框几何消息：必须在事件回调守卫之前处理 ──
    // （Create/Show 早于 SetRawEventCallback 接线，回调为空时同样要生效）
    if (msg == WM_GETMINMAXINFO) {
        // 无边框窗口 SW_MAXIMIZE 默认窗口矩形铺满整个显示器——客户区虽经
        // WM_NCCALCSIZE 夹到工作区，但客户区外的窗口区域（任务栏带）成为
        // 无人绘制的非客户区，视觉上一条空白带盖住任务栏。夹最大化矩形 =
        // 工作区 + 不可见厚边框补偿（WS_THICKFRAME 的 resize border 在
        // 最大化时仍外扩，负偏移抵消后客户区经 NCCALCSIZE 归零恰 = rcWork）
        if (decoration_ != WindowDecoration::Normal) {
            auto *mmi = reinterpret_cast<MINMAXINFO *>(lParam);
            HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi{sizeof(mi)};
            if (GetMonitorInfoW(mon, &mi)) {
                const int dx = GetSystemMetrics(SM_CXSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
                const int dy = GetSystemMetrics(SM_CYSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
                mmi->ptMaxPosition.x = mi.rcWork.left - dx;
                mmi->ptMaxPosition.y = mi.rcWork.top - dy;
                mmi->ptMaxSize.x = (mi.rcWork.right - mi.rcWork.left) + dx * 2;
                mmi->ptMaxSize.y = (mi.rcWork.bottom - mi.rcWork.top) + dy * 2;
                return 0;
            }
        }
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
    if (msg == WM_NCCALCSIZE) {
        if (decoration_ != WindowDecoration::Normal && wParam) {
            auto *p = reinterpret_cast<NCCALCSIZE_PARAMS *>(lParam);
            if (p && IsZoomed(hwnd_)) {
                // 最大化：客户区 = 工作区。NCCALCSIZE 归零后窗口矩形含不可见
                // 厚边框（越屏 6-8px），不夹到工作区会出现内容出屏
                HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
                MONITORINFO mi{sizeof(mi)};
                if (GetMonitorInfoW(mon, &mi)) p->rgrc[0] = mi.rcWork;
            }
            // 非最大化：客户区 = 整窗（返回 0 不改 rgrc；WS_THICKFRAME 的
            // 原生缩放边缘 / Aero Snap 由系统按不可见边框继续处理）
            return 0;
        }
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
    if (msg == WM_NCHITTEST) {
        if (decoration_ != WindowDecoration::Normal) return HandleFramelessHitTest(lParam);
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
    if (msg == WM_SETCURSOR) {
        // 客户端区：框架悬停链下发的形状优先；Default 交系统默认箭头。
        // 非客户区（标题栏/边框）让 DefWindowProc 处理缩放/移动光标。
        if (LOWORD(lParam) == HTCLIENT) {
            if (HCURSOR h = cursorHandleFor(cursorShape_)) {
                ::SetCursor(h);
                return TRUE;
            }
            return DefWindowProcW(hwnd_, msg, wParam, lParam);
        }
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }

    if (!rawCallback_) { return DefWindowProcW(hwnd_, msg, wParam, lParam); }
    Event e;

    switch (msg) {
    // 鼠标移动
    case WM_MOUSEMOVE:
        e.type = Event::Type::MouseMove;
        e.x = (int)(short)LOWORD(lParam);
        e.y = (int)(short)HIWORD(lParam);
        if (wParam & MK_LBUTTON)
            e.button = Event::MouseButton::Left;
        else if (wParam & MK_RBUTTON)
            e.button = Event::MouseButton::Right;
        else if (wParam & MK_MBUTTON)
            e.button = Event::MouseButton::Middle;
        else
            e.button = Event::MouseButton::None;
        break;

    // 鼠标按键（左键按下/抬起：捕获期负客户坐标符号化提取，否则 ~65500 回绕）
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
        e.type = (msg == WM_LBUTTONDOWN) ? Event::Type::MouseDown : Event::Type::MouseUp;
        e.button = Event::MouseButton::Left;
        e.x = (int)(short)LOWORD(lParam);
        e.y = (int)(short)HIWORD(lParam);
        // 左键捕获：拖拽语义全在左键——按下期间持续收流外鼠标消息（拖出窗口
        // 不丢事件），组件 Pan/Slider 拖到窗口外仍能跟踪
        if (msg == WM_LBUTTONDOWN) {
            SetCapture(hwnd_);
            captured_ = true;
        } else {
            captured_ = false;    // 先清标志：自愿释放不按"被夺"合成 Cancel
            ReleaseCapture();
        }
        break;

    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
        e.type = (msg == WM_RBUTTONDOWN) ? Event::Type::MouseDown : Event::Type::MouseUp;
        e.button = Event::MouseButton::Right;
        e.x = (int)(short)LOWORD(lParam);
        e.y = (int)(short)HIWORD(lParam);
        break;

    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
        e.type = (msg == WM_MBUTTONDOWN) ? Event::Type::MouseDown : Event::Type::MouseUp;
        e.button = Event::MouseButton::Middle;
        e.x = (int)(short)LOWORD(lParam);
        e.y = (int)(short)HIWORD(lParam);
        break;

    // 右键上下文菜单（系统在 WM_RBUTTONUP 交默认处理后随发）：
    // 键盘唤起（Shift+F10/Apps，lParam=-1）无落点，v0.1 只吞不发；
    // 鼠标唤起：屏幕坐标转客户区后合成 ContextMenu 原始事件，
    // 并吞掉默认系统弹出菜单（上下文菜单由框架元素自行绘制）
    case WM_CONTEXTMENU: {
        if (lParam == -1) return 0;
        POINT pt{(int)(short)LOWORD(lParam), (int)(short)HIWORD(lParam)};
        ScreenToClient(hwnd_, &pt);
        RawEvent raw;
        raw.device = RawEvent::Device::Mouse;
        raw.action = RawEvent::Action::ContextMenu;
        raw.button = 2;
        raw.x = (float)pt.x;
        raw.y = (float)pt.y;
        raw.timestamp = GetTickCount64();
        if (rawCallback_) rawCallback_(raw);
        return 0;
    }

    // 鼠标滚轮 (lParam 为屏幕坐标, 需转客户区)
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        e.type = Event::Type::MouseWheel;
        e.wheelDelta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / WHEEL_DELTA;
        POINT pt = {(int)(short)LOWORD(lParam), (int)(short)HIWORD(lParam)};
        ScreenToClient(hwnd_, &pt);
        e.x = pt.x;
        e.y = pt.y;
        break;
    }

    // 字符输入 (含 IME 组合) — 分离 TextInput 和 KeyDown, 支持中文输入
    case WM_CHAR:
    case WM_IME_CHAR:
        e.type = Event::Type::TextInput;
        e.charCode = static_cast<std::uint32_t>(wParam);
        // 回车归一化: TranslateMessage 把 VK_RETURN 翻成 '\r'(0x0D), 组件层
        // 过滤 cp<0x20 && cp!='\n'(input/textarea), 不归一化则 Input 回车提交
        // 与 TextArea 换行全路径失效
        if (e.charCode == '\r') e.charCode = '\n';
        break;

    // 键盘事件
    case WM_KEYDOWN:
    case WM_KEYUP:
        e.type = (msg == WM_KEYDOWN) ? Event::Type::KeyDown : Event::Type::KeyUp;
        // 键码契约：Win32 VK 直通语义键码（数值对齐，未知/IME 占位归 Unknown）
        e.keyCode = keyValue(keyFromWinVK(static_cast<std::uint32_t>(wParam)));
        e.modifiers = 0;
        if (GetKeyState(VK_CONTROL) & 0x8000) e.modifiers |= kKeyModCtrl;
        if (GetKeyState(VK_SHIFT) & 0x8000) e.modifiers |= kKeyModShift;
        if (GetKeyState(VK_MENU) & 0x8000) e.modifiers |= kKeyModAlt;
        if ((GetKeyState(VK_LWIN) & 0x8000) || (GetKeyState(VK_RWIN) & 0x8000)) e.modifiers |= kKeyModMeta;
        break;

    // 窗口大小改变
    case WM_SIZE:
        width_ = static_cast<int>(LOWORD(lParam));
        height_ = static_cast<int>(HIWORD(lParam));

        // 状态翻转（最大化/还原/最小化）→ 独立 JS 事件（onWindowStateChange）；
        // 与尺寸事件解耦：布局重排归 WindowResize，UI 控件图标归状态事件
        {
            std::uint8_t st = IsIconic(hwnd_) ? 2 : (IsZoomed(hwnd_) ? 1 : 0);
            if (st != windowState_) {
                windowState_ = st;
                if (rawCallback_) {
                    RawEvent stateEvt;
                    stateEvt.device = RawEvent::Device::Window;
                    stateEvt.action = RawEvent::Action::WindowStateChanged;
                    stateEvt.windowState = st;
                    stateEvt.timestamp = GetTickCount64();
                    rawCallback_(stateEvt);
                }
            }
        }

        // 重新创建位图缓冲区
        if (bitmap_) {
            DeleteObject(bitmap_);
            bitmap_ = nullptr;
            bitmapBits_ = nullptr;
        }

        e.type = Event::Type::WindowResize;
        e.width = width_;
        e.height = height_;
        break;

    // 窗口关闭
    case WM_CLOSE: {
        RawEvent raw;
        raw.device = RawEvent::Device::Window;
        raw.action = RawEvent::Action::WindowClose;
        raw.timestamp = GetTickCount64();
        if (rawCallback_) rawCallback_(raw);
    }
        Destroy();
        return 0;

    // 窗口激活/失活（聚焦变化）：失活 = 失去前台（点其他应用 / 系统面板
    // 夺焦），事件层合成窗口失活通知——悬留弹层（下拉/日历等）随失活关闭；
    // 激活按"恢复前台"通知预留通道，事件层当前无动作。
    // 判空与全表同口径：拆卸序下窗口可能后亡（Application 已摘回调），
    // DestroyWindow 焦点 shift 仍会同步打进 WM_ACTIVATE——空函数直呼即崩
    case WM_ACTIVATE: {
        // 失活时若仍持左键捕获：先合成 PointerCancel 收尾拖拽/选区态并释放捕获，
        // 再发 WindowFocusOut（否则拖拽态悬挂到下次按下）
        if (LOWORD(wParam) == WA_INACTIVE && captured_) {
            captured_ = false;
            RawEvent cancel;
            cancel.device = RawEvent::Device::Mouse;
            cancel.action = RawEvent::Action::Cancel;
            cancel.pointerId = 0;
            cancel.button = 1;
            cancel.timestamp = GetTickCount64();
            if (rawCallback_) rawCallback_(cancel);
            ReleaseCapture();
        }
        RawEvent raw;
        raw.device = RawEvent::Device::Window;
        raw.action = (LOWORD(wParam) == WA_INACTIVE) ? RawEvent::Action::WindowFocusOut
                                                     : RawEvent::Action::WindowFocusIn;
        raw.timestamp = GetTickCount64();
        if (rawCallback_) rawCallback_(raw);
    }
        return 0;

    // 模态循环（菜单/对话框/移动缩放）开始前系统发 WM_CANCELMODE：捕获被取消
    // 同样合成 PointerCancel（先清 captured_ 防后继 WM_CAPTURECHANGED 重复发）
    case WM_CANCELMODE:
        if (captured_) {
            captured_ = false;
            RawEvent cancel;
            cancel.device = RawEvent::Device::Mouse;
            cancel.action = RawEvent::Action::Cancel;
            cancel.pointerId = 0;
            cancel.button = 1;
            cancel.timestamp = GetTickCount64();
            if (rawCallback_) rawCallback_(cancel);
        }
        return 0;

    // 捕获被夺（系统弹菜单/开对话框/他窗夺走）→ 合成指针取消，事件层
    // PointerCancel 终止组件拖拽（否则拖拽状态悬空到下次按下）。
    // 自愿释放（WM_LBUTTONUP 先清 captured_）不进此分支
    case WM_CAPTURECHANGED:
        if (captured_) {
            captured_ = false;
            RawEvent raw;
            raw.device = RawEvent::Device::Mouse;
            raw.action = RawEvent::Action::Cancel;
            raw.pointerId = 0;
            raw.timestamp = GetTickCount64();
            if (rawCallback_) rawCallback_(raw);
        }
        return 0;

    // 窗口绘制
    case WM_PAINT: ValidateRect(hwnd_, nullptr); return 0;
    // 不擦背景：GPU present 的内容由 DWM 合成管理，resize 露出的新区域若经
    // 类背景刷擦底会出现黑边/黑闪（黑刷擦掉旧帧且无新帧可补）
    case WM_ERASEBKGND: return 1;
    // 系统计算 DPI 建议矩形之前先问目标外框尺寸：把目标屏 S 对应的
    // design×S（装饰按新 DPI 折算）交回去，建议矩形本身就是我们要的尺寸。
    // 模态拖动循环全程按建议矩形跟手——在 WM_DPICHANGED 里改尺寸会被循环
    // 覆盖（Win11 PMv2 实测），这是"拖动中就变化"的唯一入口。
    case WM_GETDPISCALEDSIZE: {
        SIZE *out = reinterpret_cast<SIZE *>(lParam);
        if (!out) return DefWindowProcW(hwnd_, msg, wParam, lParam);
        UINT newDpi = UINT(wParam) & 0xFFFF;
        // 目标屏判定：抓取点光标屏 / 窗口最近屏中，有效 DPI 与新 DPI 一致者
        // 优先（拖动中两者可能分处边界两侧）；都无法确认时退回窗口最近屏
        HMONITOR hMonWin = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
        HMONITOR hMonCur = nullptr;
        if (inMoveLoop_) {
            POINT cp{};
            GetCursorPos(&cp);
            hMonCur = MonitorFromPoint(cp, MONITOR_DEFAULTTONEAREST);
        }
        UINT dpiWin = 0, dpiCur = 0;
        bool hasWin = MonitorDpi(hMonWin, dpiWin);
        bool hasCur = MonitorDpi(hMonCur, dpiCur);
        HMONITOR hMon = hasCur && dpiCur == newDpi   ? hMonCur
                        : hasWin && dpiWin == newDpi ? hMonWin
                        : hasCur                     ? hMonCur
                                                     : hMonWin;
        MONITORINFO mi{sizeof(mi)};
        if (!hMon || !GetMonitorInfoW(hMon, &mi)) return DefWindowProcW(hwnd_, msg, wParam, lParam);
        float sw = float(mi.rcMonitor.right - mi.rcMonitor.left) / kBaselineScreenW;
        float sh = float(mi.rcMonitor.bottom - mi.rcMonitor.top) / kBaselineScreenH;
        float s0 = sw < sh ? sw : sh;
        if (float forced = ForcedS0(); forced > 0.0f) s0 = forced;    // [测试专用] golden image 定尺
        RECT rc{0, 0, int(designWidth_ * s0), int(designHeight_ * s0)};
        AdjustWindowRectForDpi(hwnd_, rc, newDpi);
        if (rc.right <= rc.left || rc.bottom <= rc.top) return DefWindowProcW(hwnd_, msg, wParam, lParam);
        out->cx = rc.right - rc.left;
        out->cy = rc.bottom - rc.top;
        return TRUE;
    }
    // 跨缩放率屏幕拖动：建议矩形已被 WM_GETDPISCALEDSIZE 设为目标尺寸，
    // 直接采纳建议位置与尺寸（位置保持跟手）；旧系统未走该接口时按目标屏
    // S 重算一次。循环内任何覆盖由 WM_EXITSIZEMOVE 的 Refit 兜底纠正。
    case WM_DPICHANGED: {
        RECT *suggested = (RECT *)lParam;
        if (suggested) {
            POINT center{suggested->left + (suggested->right - suggested->left) / 2,
                         suggested->top + (suggested->bottom - suggested->top) / 2};
            HMONITOR hMon = MonitorFromPoint(center, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi{sizeof(mi)};
            float s0 = 1.0f;
            if (hMon && GetMonitorInfoW(hMon, &mi)) {
                float sw = float(mi.rcMonitor.right - mi.rcMonitor.left) / kBaselineScreenW;
                float sh = float(mi.rcMonitor.bottom - mi.rcMonitor.top) / kBaselineScreenH;
                s0 = sw < sh ? sw : sh;
            }
            if (float forced = ForcedS0(); forced > 0.0f) s0 = forced;    // [测试专用] golden image 定尺
            RECT rc{0, 0, int(designWidth_ * s0), int(designHeight_ * s0)};
            AdjustWindowRectForDpi(hwnd_, rc, UINT(wParam) & 0xFFFF);
            SetWindowPos(hwnd_, NULL, suggested->left, suggested->top, rc.right - rc.left, rc.bottom - rc.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        } else {
            RefitToNearestMonitor();    // 无建议矩形（非拖拽 DPI 切换）走通用路径
        }
        // 本轮系统已介入改窗：同步基线，防 EXITSIZEMOVE 误判为手动缩放。
        // 拖动中发生 DPI 切换本身就是跨屏：保留 moveCrossed_，供出循环 Refit
        // 兜底纠正系统在模态循环里覆盖掉的尺寸
        GetWindowRect(hwnd_, &enterRect_);
        refitMon_ = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
        moveTrackMon_ = refitMon_;
        if (inMoveLoop_) moveCrossed_ = true;
        return 0;
    }
    // 拖动中持续跟踪所在屏：相邻两次位置异屏即标记迁移。
    // 纯观察者：只记两个标量，消息照常交还 DefWindowProc
    case WM_MOVE: {
        HMONITOR m = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
        if (moveTrackMon_ && m != moveTrackMon_) moveCrossed_ = true;
        moveTrackMon_ = m;
        // 首条 WM_MOVE 认领当前屏：启动期不做 Refit（Create 已按主屏定尺寸）
        if (!refitMon_) { refitMon_ = m; return DefWindowProcW(hwnd_, msg, wParam, lParam); }
        // 拖动跨屏即时 Refit（相邻屏分辨率不同但 DPI 相同时无 WM_DPICHANGED）：
        // 显示器翻转立刻按新屏系数重设，尺寸变化在拖动中跟手衔接，而不是堆到
        // 松手（EXITSIZEMOVE）那一刻整体突变（1K↔2K 宽差数百 px 的可见滑移）
        if (m != refitMon_) {
            RECT now{}, ent = enterRect_;
            GetWindowRect(hwnd_, &now);
            // 仅纯拖动（尺寸与进入模态循环时一致）才即时重设；手动缩放中尊重
            // 用户尺寸（策略同 EXITSIZEMOVE 的 sizeKept 判定），仅刷新归属屏
            bool sizing = std::abs(int(now.right - now.left) - int(ent.right - ent.left)) > 1
                          || std::abs(int(now.bottom - now.top) - int(ent.bottom - ent.top)) > 1;
            if (!sizing) {
                RefitToNearestMonitor();
                // 本轮系统已介入改窗（尺寸随新屏系数变化）：同步基线，防后续
                // 往返拖动被误判为手动缩放、以及 EXITSIZEMOVE 的 sizeKept 失真
                GetWindowRect(hwnd_, &enterRect_);
            } else {
                refitMon_ = m;
            }
        }
        // 持续纠偏（闭环）：目标位 = 光标 − f×当前尺寸。系统模态循环只保证
        // "窗口左上角 + 按下时的物理 grabOffset"，跨屏尺寸变化后该偏移对应的
        // 比例已漂移；每条 WM_MOVE 用按下时记录的 f 把窗口钉回光标下——无论
        // 中间谁动过窗口（系统 drag rect / DPICHANGED suggested / 我们的
        // Refit），稳态必收敛。纠偏触发的嵌套 WM_MOVE 位置已到位（差≤1px），
        // 自然不再触发，无递归。忠实跟手不做夹紧（模态循环本就允许骑跨）
        if (inMoveLoop_) {
            POINT cp{};
            GetCursorPos(&cp);
            RECT wr{};
            GetWindowRect(hwnd_, &wr);
            int tgtX = int(cp.x - grabRelX_ * float(wr.right - wr.left));
            int tgtY = int(cp.y - grabRelY_ * float(wr.bottom - wr.top));
            if (std::abs(wr.left - tgtX) > 1 || std::abs(wr.top - tgtY) > 1) {
                SetWindowPos(hwnd_, NULL, tgtX, tgtY, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
    case WM_ENTERSIZEMOVE: {
        GetWindowRect(hwnd_, &enterRect_);    // 记录进入模态循环时的窗口尺寸
        moveTrackMon_ = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
        moveCrossed_ = false;
        // 记录抓取比例：此刻窗口与光标跟手，是 f 唯一可信的采样时机。
        // 跨屏尺寸变化后系统仍按按下时的物理 grabOffset 摆位（比例随尺寸漂移），
        // WM_MOVE 持续纠偏以此 f 为基准把窗口钉回光标下
        POINT gp{};
        GetCursorPos(&gp);
        grabRelX_ = (enterRect_.right > enterRect_.left)
                        ? float(gp.x - enterRect_.left) / float(enterRect_.right - enterRect_.left) : 0.5f;
        grabRelY_ = (enterRect_.bottom > enterRect_.top)
                        ? float(gp.y - enterRect_.top) / float(enterRect_.bottom - enterRect_.top) : 0.5f;
        grabRelX_ = std::max(0.0f, std::min(1.0f, grabRelX_));
        grabRelY_ = std::max(0.0f, std::min(1.0f, grabRelY_));
        inMoveLoop_ = true;
        manualSized_ = false;
        lastSizingTick_ = 0;    // 放大限速基准重置：新拖动会话从当前尺寸起算
        // 模态循环精简泵：系统模态循环吞掉应用主循环（tick 面冻结），
        // 以 ~16ms 定时器驱动注入泵维持 flush/rAF/定时器/动画/渲染活着
        SetTimer(hwnd_, kModalPumpTimerId_, 16, nullptr);
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
    // 拖边缘缩放：撤销纠偏（系统语义是"对边固定"）+ 放大方向限速——
    // 黑边 = 窗口领先最后呈现画面的部分（呈现面锚定映射，长出区域无像素
    // 来源），把窗口放大速率钳到渲染吞吐量级（~1200px/s），快拖时领先量
    // 封顶在一帧增量内（黑边近不可见）；慢拖低于此速率完全无感。
    // 缩小方向不限（画面被裁剪不产生黑边）
    case WM_SIZING: {
        inMoveLoop_ = false;
        manualSized_ = true;    // 用户手动拉边：出循环保留其尺寸
        RECT *r = reinterpret_cast<RECT *>(lParam);
        if (!r) return DefWindowProcW(hwnd_, msg, wParam, lParam);
        ULONGLONG nowTick = GetTickCount64();
        if (lastSizingTick_ == 0) {
            lastSizingTick_ = nowTick;
            lastSizingW_ = r->right - r->left;
            lastSizingH_ = r->bottom - r->top;
            return DefWindowProcW(hwnd_, msg, wParam, lParam);
        }
        constexpr float kMaxGrowPxPerMs = 1.2f;    // ≈1200px/s
        const int step = std::max(1, int(kMaxGrowPxPerMs * float(nowTick - lastSizingTick_)));
        const int maxW = lastSizingW_ + step;
        const int maxH = lastSizingH_ + step;
        const int w = r->right - r->left;
        const int h = r->bottom - r->top;
        bool modified = false;
        if (w > maxW) {
            // 按拖动边修正：动右缘改 right（左缘固定），动左缘改 left（右缘固定）
            switch (wParam) {
            case WMSZ_LEFT: case WMSZ_TOPLEFT: case WMSZ_BOTTOMLEFT: r->left = r->right - maxW; break;
            default: r->right = r->left + maxW; break;
            }
            modified = true;
        }
        if (h > maxH) {
            switch (wParam) {
            case WMSZ_TOP: case WMSZ_TOPLEFT: case WMSZ_TOPRIGHT: r->top = r->bottom - maxH; break;
            default: r->bottom = r->top + maxH; break;
            }
            modified = true;
        }
        lastSizingTick_ = nowTick;
        lastSizingW_ = r->right - r->left;
        lastSizingH_ = r->bottom - r->top;
        return modified ? TRUE : DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
    // 模态循环精简泵定时器：拖动/缩放期间驱动注入 tick（帧率下限 ~60Hz；
    // 只吞本定时器消息，其余定时器透传默认）
    case WM_TIMER: {
        if (wParam == kModalPumpTimerId_) {
            if (inMoveLoop_ && modalPump_) modalPump_();
            return 0;    // 不落默认：避免落入事件构造尾段
        }
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
    case WM_EXITSIZEMOVE: {
        // 模态循环泵停表 + 兜尾帧（退出瞬间可能有未泵的建议帧）
        KillTimer(hwnd_, kModalPumpTimerId_);
        if (modalPump_) modalPump_();
        // 跨屏拖动松手后按目标屏重设：模态循环内系统会用自己的 DPI 建议值
        // （200%→100% 按比例砍半）覆盖 WM_DPICHANGED 的结果，只能等循环退出
        // 再纠正；手动拉边缩放的结果完全尊重，不回弹。Refit 幂等：尺寸已
        // 匹配时只刷新归属屏
        if (moveCrossed_ && !manualSized_) RefitToNearestMonitor();
        moveCrossed_ = false;
        manualSized_ = false;
        moveTrackMon_ = nullptr;
        inMoveLoop_ = false;
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
    default: return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }

    // 构造 RawEvent 并回调:
    RawEvent raw;
    raw.device = RawEvent::Device::Mouse;    // 或 Keyboard/Window
    raw.timestamp = GetTickCount64();

    switch (e.type) {
    case Event::Type::MouseMove:
        raw.action = RawEvent::Action::Move;
        raw.x = static_cast<float>(e.x);
        raw.y = static_cast<float>(e.y);
        raw.pointerId = 0;
        raw.button = static_cast<std::uint8_t>(e.button);
        break;
    case Event::Type::MouseDown:
        raw.action = RawEvent::Action::Down;
        raw.x = static_cast<float>(e.x);
        raw.y = static_cast<float>(e.y);
        raw.pointerId = 0;
        raw.button = static_cast<std::uint8_t>(e.button);
        break;
    case Event::Type::MouseUp:
        raw.action = RawEvent::Action::Up;
        raw.x = static_cast<float>(e.x);
        raw.y = static_cast<float>(e.y);
        raw.pointerId = 0;
        raw.button = static_cast<std::uint8_t>(e.button);
        break;
    case Event::Type::MouseWheel:
        raw.action = RawEvent::Action::Scroll;
        raw.deltaMode = ScrollDeltaMode::Line;    // WHEEL_DELTA/120 = 行格（DOM line 同义）
        // 纵轮→scrollY / 横轮→scrollX（同 Event::Type::MouseWheel，按来源消息分轴）。
        // 符号归一：Windows HWHEEL 正=右倾（滚右边）；框架 dx 负=向右滚/偏移增大，
        // 故横轮取负（与 Wayland/Android 归一化后的 scrollX 同号）。
        if (msg == WM_MOUSEHWHEEL) {
            raw.scrollX = -GET_WHEEL_DELTA_WPARAM(wParam) / 120.0f;
        } else {
            raw.scrollY = GET_WHEEL_DELTA_WPARAM(wParam) / 120.0f;
        }
        raw.x = static_cast<float>(e.x);
        raw.y = static_cast<float>(e.y);
        raw.pointerId = 0;
        raw.button = static_cast<std::uint8_t>(e.button);
        break;
    case Event::Type::KeyDown:
        raw.device = RawEvent::Device::Keyboard;
        raw.action = RawEvent::Action::KeyDown;
        raw.keyCode = keyValue(keyFromWinVK(e.keyCode));
        raw.modifiers = e.modifiers;
        break;
    case Event::Type::KeyUp:
        raw.device = RawEvent::Device::Keyboard;
        raw.action = RawEvent::Action::KeyUp;
        raw.keyCode = keyValue(keyFromWinVK(e.keyCode));
        raw.modifiers = e.modifiers;
        break;
    case Event::Type::TextInput:
        raw.device = RawEvent::Device::Keyboard;
        raw.action = RawEvent::Action::TextInput;
        raw.charCode = e.charCode;
        break;
    case Event::Type::WindowResize:
        raw.device = RawEvent::Device::Window;
        raw.action = RawEvent::Action::WindowResize;
        raw.width = e.width;
        raw.height = e.height;
        break;
    case Event::Type::WindowClose:
        raw.device = RawEvent::Device::Window;
        raw.action = RawEvent::Action::WindowClose;
        break;
        // TouchBegin/TouchMove/TouchEnd/TouchCancel (Android):
        // raw.device = RawEvent::Device::Touch;
        // raw.pointerId = e.touchId;
        // raw.pressure = e.pressure;
    default: break;
    }

    if (rawCallback_) rawCallback_(raw);

    // 右键抬起交默认处理：否则系统永不产生 WM_CONTEXTMENU（右键完成语义）；
    // 其余消息仍 return 0（维持自有输入消费策略）
    if (msg == WM_RBUTTONUP) return DefWindowProcW(hwnd_, msg, wParam, lParam);
    return 0;
}

float PlatformWindowWin32::GetDpiScale() const {
    // Windows 桌面策略：显示系数 S = 窗口所在屏整屏分辨率 ÷ 基准屏(1920×1080)，
    // 与系统 DPI/任务栏无关（占屏比恒定 ≈67%，换屏不缩水）。Create/GetSize/
    // Refit/CurrentS0 与 runtime renderScale 全部同源：物理客户区 = 逻辑布局 × S。
    if (float forced = ForcedS0(); forced > 0.0f) return forced;    // [测试专用] golden image 定尺
    HMONITOR hMon = hwnd_ ? MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST) : nullptr;
    MONITORINFO mi{sizeof(mi)};
    if (hMon && GetMonitorInfoW(hMon, &mi)) {
        float sw = float(mi.rcMonitor.right - mi.rcMonitor.left) / kBaselineScreenW;
        float sh = float(mi.rcMonitor.bottom - mi.rcMonitor.top) / kBaselineScreenH;
        return sw < sh ? sw : sh;
    }
    return 1.0f;
}

void PlatformWindowWin32::GetDesignSize(int *width, int *height) const {
    // Create() 已保存未经缩放的设计尺寸（designWidth_/designHeight_ 成员）
    if (width) *width = designWidth_;
    if (height) *height = designHeight_;
}

void PlatformWindowWin32::GetScreenWorkArea(int *width, int *height) {
    // 窗口所在屏的工作区（非主屏）：跨屏/最大化时内容系数跟随所在屏
    HMONITOR hMon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    if (hMon && GetMonitorInfoW(hMon, &mi)) {
        if (width) *width = mi.rcWork.right - mi.rcWork.left;
        if (height) *height = mi.rcWork.bottom - mi.rcWork.top;
        return;
    }
    // 兜底：查询失败退回主屏
    RECT wa{};
    if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0)) {
        if (width) *width = wa.right - wa.left;
        if (height) *height = wa.bottom - wa.top;
    } else {
        if (width) *width = GetSystemMetrics(SM_CXSCREEN);
        if (height) *height = GetSystemMetrics(SM_CYSCREEN);
    }
}

bool PlatformWindowWin32::GetClipboardText(std::string &out) {
    if (!OpenClipboard(hwnd_)) return false;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (!h) {
        CloseClipboard();
        return false;
    }
    const wchar_t *w = static_cast<const wchar_t *>(GlobalLock(h));
    if (!w) {
        CloseClipboard();
        return false;
    }
    int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (len > 1) {
        out.resize(len - 1);
        WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), len, nullptr, nullptr);
    } else if (len == 1) {
        out.clear();    // 空剪贴板（仅 NUL 转换返回）：成功但无内容，不得残留调用方旧 out
    }
    GlobalUnlock(h);
    CloseClipboard();
    return true;
}

bool PlatformWindowWin32::SetClipboardText(const std::string &text) {
    if (!OpenClipboard(hwnd_)) return false;
    bool ok = false;
    // 先分配/编码/锁定全部就绪，再清空贴入——任一步失败旧剪贴板原样保留
    int wlen = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    if (wlen > 0) {
        if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (SIZE_T)wlen * sizeof(wchar_t))) {
            if (wchar_t *w = static_cast<wchar_t *>(GlobalLock(h))) {
                MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, w, wlen);
                GlobalUnlock(h);
                EmptyClipboard();
                if (SetClipboardData(CF_UNICODETEXT, h)) {
                    ok = true;
                } else {
                    GlobalFree(h);    // 贴入失败：系统不接管，自行释放
                }
            } else {
                GlobalFree(h);    // 锁失败：释放内存，剪贴板原样保留
            }
        }
    }
    CloseClipboard();
    return ok;
}

bool PlatformWindowWin32::GetClipboardCustom(const char *fmtName, std::string &out) {
    if (!fmtName || !*fmtName) return false;
    UINT f = RegisterClipboardFormatA(fmtName);
    if (!f || !OpenClipboard(hwnd_)) return false;
    HANDLE h = GetClipboardData(f);
    if (!h) {
        CloseClipboard();
        return false;
    }
    if (const void *p = GlobalLock(h)) {
        out.assign(static_cast<const char *>(p), GlobalSize(h));
        GlobalUnlock(h);
        CloseClipboard();
        return true;
    }
    CloseClipboard();
    return false;
}

bool PlatformWindowWin32::SetClipboardCustom(const char *fmtName, const std::string &bytes) {
    if (!fmtName || !*fmtName) return false;
    UINT f = RegisterClipboardFormatA(fmtName);
    if (!f || bytes.empty() || !OpenClipboard(hwnd_)) return false;
    bool ok = false;
    // 不 EmptyClipboard：向当前剪贴板追加格式（调用方先写 CF_UNICODETEXT 再追加本格式）
    if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes.size())) {
        if (void *p = GlobalLock(h)) {
            memcpy(p, bytes.data(), bytes.size());
            GlobalUnlock(h);
            if (SetClipboardData(f, h)) {
                ok = true;
            } else {
                GlobalFree(h);    // 贴入失败：系统不接管，自行释放
            }
        } else {
            GlobalFree(h);
        }
    }
    CloseClipboard();
    return ok;
}

void PlatformWindowWin32::SetRawEventCallback(PlatformWindow::RawEventCallback callback) {
    rawCallback_ = std::move(callback);
}

void PlatformWindowWin32::RefitToNearestMonitor() {
    HMONITOR hMon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    if (!hMon) return;
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(hMon, &mi)) return;

    // 目标屏固有系数：S0 = min(整屏宽÷1920, 整屏高÷1080)
    float sw = float(mi.rcMonitor.right - mi.rcMonitor.left) / kBaselineScreenW;
    float sh = float(mi.rcMonitor.bottom - mi.rcMonitor.top) / kBaselineScreenH;
    float s0 = sw < sh ? sw : sh;

    // 客户区目标 = 设计稿 × S0（与 Create 初值公式同源）
    int tgtW = int(designWidth_ * s0);
    int tgtH = int(designHeight_ * s0);
    RECT rc{0, 0, tgtW, tgtH};
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);

    // 尺寸已匹配则仅刷新归属屏：跨屏拖动的即时 Refit 随 WM_MOVE 触发，
    // 同 S0 屏间往返或重复触发时不重设窗口（幂等防线）
    RECT cli{};
    GetClientRect(hwnd_, &cli);
    if (cli.right - cli.left == tgtW && cli.bottom - cli.top == tgtH) {
        refitMon_ = hMon;
        return;
    }

    // 锚定落位（仅拖动中）：保持按下时的抓取比例 f 跨 Refit 不变。f 用
    // ENTERSIZEMOVE 的记录值而非现算——跨屏瞬间窗口可能已被系统按旧
    // grabOffset 或 DPICHANGED suggested 摆过，现算比例 ≠ 用户抓取比例，
    // 错误将被锚定固化（此前残余偏移根因之一）。非拖动场景保持左上角
    RECT now{};
    GetWindowRect(hwnd_, &now);
    const int winW = rc.right - rc.left, winH = rc.bottom - rc.top;

    int x = now.left, y = now.top;
    if (inMoveLoop_) {
        POINT cur{};
        GetCursorPos(&cur);
        x = int(cur.x - grabRelX_ * winW);
        y = int(cur.y - grabRelY_ * winH);
    }
    // 夹进虚拟桌面并集而非目标屏工作区：跨屏落位瞬间窗口通常骑跨边界，
    // 按目标屏夹紧会把窗口整体推挤（1K→2K 推向右、2K→1K 拉向左），光标
    // 相对位置随之漂移。并集只兜底窗口完全拖出桌面边缘的场景
    const int vdL = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vdT = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int vdR = vdL + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int vdB = vdT + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    x = std::max(vdL, std::min(x, vdR - winW));
    y = std::max(vdT, std::min(y, vdB - winH));
    SetWindowPos(hwnd_, NULL, x, y, winW, winH, SWP_NOZORDER | SWP_NOACTIVATE);
    refitMon_ = hMon;    // 归属屏记账：WM_MOVE 翻转检测的基准（早退路径同样刷新）

    // 二次校正：PMv2 下非客户区按目标屏实际缩放，实测客户区增量补偿装饰误差
    for (int i = 0; i < 2; ++i) {
        RECT cli{};
        GetClientRect(hwnd_, &cli);
        int dW = tgtW - (cli.right - cli.left);
        int dH = tgtH - (cli.bottom - cli.top);
        if (std::abs(dW) <= 1 && std::abs(dH) <= 1) break;
        RECT cur{};
        GetWindowRect(hwnd_, &cur);
        SetWindowPos(hwnd_, NULL, 0, 0, cur.right - cur.left + dW, cur.bottom - cur.top + dH,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}