#ifndef KWIK_PLATFORM_WINDOW_X11_H
#define KWIK_PLATFORM_WINDOW_X11_H

#include "kwik/platform/window.h"
#include "kwik/event/event.h"
#include "kwik/core/types.h"
#include "kwik/core/input_session.h"
#include "kwik/core/log.h"
#include "kwik/std_umbrella.h"

struct X11Impl;    // 实现单元定义（Xlib Display/Window/XIM/剪贴板状态集中于此）

/**
 * @brief X11 原生句柄（接口不泄漏 Display/Window 类型）
 *
 * GetNativeHandle() 返回本结构地址；Vulkan X11 WSI 与 OpenGL X11 后端从
 * display + window 创建 surface/上下文；结构由 PlatformWindowX11 持有，
 * 生命周期覆盖窗口。
 */
struct X11NativeHandle {
    void *display = nullptr;    ///< Display*（XOpenDisplay 返回，窗口主线程持有）
    unsigned long window = 0;   ///< X11 Window XID（客户区窗口）
};

/**
 * @brief X11 平台窗口实现（Xlib 原生窗口 + XIM 输入法 + Vulkan/GL 呈现）
 *
 * 装饰：_MOTIF_WM_HINTS 控制 Normal / Borderless（Transparent 暂按无边框处理）；
 *   无边框下自绘标题栏经 SetDragRegions 声明，按下走 EWMH _NET_WM_MOVERESIZE
 *   移动/缩放，双击切换最大化（命中算法复用 ComputeFramelessHitTest）。
 * 呈现：GetNativeHandle 返回 X11NativeHandle{Display*, Window}；Vulkan 经
 *   VK_KHR_xlib_surface，OpenGL 经 X11 EGL 路径；无软件位图路径。
 * 输入：鼠标/滚轮/键盘事件；XIM（XOpenIM/XCreateIC，XIMPreeditNothing |
 *   XIMStatusNothing）+ Xutf8LookupString 产出提交后的 UTF-8 文本并逐码点
 *   发送 RawEvent::TextInput；不走上层 ImeTextCallback 全文镜像链路。
 * 尺寸：X11 按物理像素 1:1，S₀ = 1.0；ConfigureNotify 合并后发 WindowResize。
 * 剪贴板：CLIPBOARD selection（UTF8_STRING/text/plain + 自定义 atom）；v1
 *   不支持 INCR 超大内容。
 * 已知限制：SetShape/SetShapeMask、窗口图标首版 no-op/false；GLES 不支持。
 */
class PlatformWindowX11 : public PlatformWindow {
public:
    PlatformWindowX11();
    ~PlatformWindowX11() override;

    // 窗口生命周期
    bool Create(const std::string &title, int width, int height) override;
    bool Create(const std::string &title, int width, int height, const WindowOptions &options) override;
    void Destroy() override;
    void Show() override;
    void Hide() override;
    void GetSize(int *width, int *height) const override;
    void GetPhysicalSize(int *width, int *height) const override;
    /** @brief X11 无模态循环：ConfigureNotify 合并后由主循环统一渲染 */
    bool NeedsSyncResizeRender() const override { return false; }
    float GetDpiScale() const override;
    void GetDesignSize(int *width, int *height) const override;
    void GetScreenWorkArea(int *width, int *height) override;
    // 软件渲染（X11 后端只走 GPU WSI，无位图路径）
    bool LockBackBuffer(void **pixels, int *stride) override;
    void UnlockBackBuffer() override;
    void Present() override;
    // GPU 渲染：返回 X11NativeHandle*
    void *GetNativeHandle() const override;
    // 事件
    void PollEvents() override;
    void WaitEvents() override;
    /** @brief X11 连接 fd 直接参与 poll；读权恒为 true（Xlib 无 Wayland 读协议） */
    int BeginBlockingPoll(bool *readHeld) override;
    /** @brief 无 Wayland prepare_read 收尾语义，no-op */
    void FinishBlockingPoll(bool fdReadable) override;
    // 窗口定制
    void SetDecoration(WindowDecoration decoration) override;
    void SetDragRegions(const std::vector<DragRegion> &regions) override;
    void SetShape(const std::vector<std::pair<int, int>> &polygon) override;
    void SetShapeMask(const std::uint8_t *maskData, int width, int height) override;
    void SetResizable(bool resizable) override;
    /** @brief 设置鼠标指针形状（XCreateFontCursor + XDefineCursor；边缘缩放优先） */
    void SetCursorShape(CursorShape shape) override;

    // 系统 IME（XIM：提交文本经 RawEvent::TextInput；XIC 不可用时返回 false）
    bool ShowKeyboard(const TextInputTraits &traits) override;
    void HideKeyboard() override;
    void SetImeTextCallback(ImeTextCallback callback) override;
    // 声明在接口、定义在 impl（与 Wayland/win32 同口径；类内内联会与
    // src/window_x11.cpp 的定义重复，cxx17 快照线直接重定义报错）
    void SetRawEventCallback(RawEventCallback callback) override;

    // 窗口控制（EWMH _NET_WM_STATE / XIconifyWindow）
    void MinimizeWindow() override;
    void MaximizeWindow() override;
    void RestoreWindow() override;
    bool IsWindowMaximized() const override;
    void CloseWindow() override;
    bool SetWindowIcon(const std::string &path) override { (void)path; return false; }

    // 剪贴板（CLIPBOARD selection：UTF8_STRING/text + 自定义 atom）
    bool GetClipboardText(std::string &out) override;
    bool SetClipboardText(const std::string &text) override;
    bool GetClipboardCustom(const char *fmtName, std::string &out) override;
    bool SetClipboardCustom(const char *fmtName, const std::string &bytes) override;

private:
    friend struct X11Impl;

    /// 向 Application 交付原始事件（回调空 = 拆卸序已摘，静默丢弃）
    void emit(const RawEvent &event);

    void *impl_ = nullptr;       // X11Impl*（.cpp 定义，接口不泄漏 Xlib 类型）
    int width_ = 0;              // 客户区宽（像素）
    int height_ = 0;             // 客户区高（像素）
    int designWidth_ = 1280;     // Create 传入的逻辑设计宽
    int designHeight_ = 800;     // Create 传入的逻辑设计高
    float s0_ = 1.0f;            // X11 像素 1:1，显示系数恒 1.0
    WindowDecoration decoration_ = WindowDecoration::Normal;
    bool resizable_ = true;
    bool fullscreen_ = false;    // 初始全屏（EWMH _NET_WM_STATE_FULLSCREEN）
    std::vector<DragRegion> dragRegions_;    // 自绘标题栏拖拽区（逻辑窗口坐标）
    RawEventCallback rawCallback_ = nullptr;
    ImeTextCallback imeCallback_ = nullptr;    // 保存但 XIM 提交走 TextInput（不双写）
};
#endif // KWIK_PLATFORM_WINDOW_X11_H
