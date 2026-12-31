#ifndef KWIK_PLATFORM_WINDOW_WAYLAND_H
#define KWIK_PLATFORM_WINDOW_WAYLAND_H

#include "kwik/platform/window.h"
#include "kwik/event/event.h"
#include "kwik/core/types.h"
#include "kwik/core/input_session.h"
#include "kwik/core/log.h"
#include "kwik/std_umbrella.h"

struct WaylandImpl;    // 实现单元定义（libdecor / wl_seat / 输入状态集中于此）

/**
 * @brief Wayland 平台窗口实现（xdg-shell 原生窗口 + Vulkan WSI 呈现）
 *
 * 装饰：统一无边框（borderless-only）。窗口的 xdg_surface/xdg_toplevel 与
 *   move/resize/minimize/maximize 由 **libdecor-0 核心**管理；不加载 GTK/
 *   Cairo 装饰插件，因此合成器/插件都不画标题栏——标题栏由应用自绘
 *   （SetDragRegions 声明拖拽区，后端翻译成 libdecor_frame_move/resize）。
 * 呈现：GetNativeHandle 返回 wl_surface*，VulkanContext 经
 *   VK_KHR_wayland_surface 建 VkSurfaceKHR；无软件位图路径
 *   （LockBackBuffer 返回 false，始终走 GPU 抽象——本环境为 lavapipe 软实现）。
 * 输入：wl_seat 的 wl_pointer/wl_keyboard；evdev 键码映射成与 win32
 *   同口径的虚拟键码（Esc=27、Tab=9、方向键 37..40），文本输入按 US
 *   布局表产出 ASCII 码点（不做 IME/布局切换）。
 * 尺寸：libdecor configure 的逻辑尺寸 × 有效缩放 = 物理像素（物理像素按
 *   wp_fractional_scale_v1.preferred_scale 计算，缺该扩展时回退 wl_output
 *   整数 scale；分数路径经 wp_viewport 映射目标逻辑尺寸，buffer_scale 固定 1）；
 *   GetSize 仍按 PlatformWindow 契约返回 逻辑像素（物理 ÷ S₀）。
 * 光标：wp_cursor_shape_v1 枚举光标（悬停形状由 SetCursorShape 下发，窗口
 *   边缘缩放优先显示对应 resize 形状）；合成器缺该扩展时回落默认箭头。
 * 输入法：zwp_text_input_v3；ShowKeyboard 下发 enable/surrounding_text/
 *   content_type/cursor_rectangle（候选窗跟随光标），commit_string/
 *   delete_surrounding_text 在 done 时结算并经 ImeTextCallback 回送全文与选区；
 *   preedit 不内联绘制（由合成器/IME 候选窗显示）；缺扩展时回落应用内键盘。
 * 剪贴板：wl_data_device_manager（核心协议）；selection 持有方经 wl_data_source
 *   服务 send，读取其它客户端 selection 经 wl_data_offer.receive + pipe；
 *   set_selection 需要最近输入事件的 serial（未收到输入前 Set 返回 false）。
 * 已知限制：无合成器标题栏（统一自绘）、无自由多边形遮罩。
 */
class PlatformWindowWayland : public PlatformWindow {
public:
    PlatformWindowWayland();
    ~PlatformWindowWayland() override;

    // 窗口生命周期
    bool Create(const std::string &title, int width, int height) override;
    bool Create(const std::string &title, int width, int height, const WindowOptions &options) override;
    void Destroy() override;
    void Show() override;
    void Hide() override;
    void GetSize(int *width, int *height) const override;
    void GetPhysicalSize(int *width, int *height) const override;
    /** @brief Wayland 无模态循环：resize 只挂 pending，由主循环合并渲染 */
    bool NeedsSyncResizeRender() const override { return false; }
    float GetDpiScale() const override;
    void GetDesignSize(int *width, int *height) const override;
    void GetScreenWorkArea(int *width, int *height) override;
    // 软件渲染（本后端无位图路径：Vulkan WSI 直接呈现）
    bool LockBackBuffer(void **pixels, int *stride) override;
    void UnlockBackBuffer() override;
    void Present() override;
    // GPU 渲染：返回 wl_surface*
    void *GetNativeHandle() const override;
    // 事件
    void PollEvents() override;
    void WaitEvents() override;
    /** @brief 阻塞 poll 读协调：prepare_read 持读权（渲染线程在读时让出） */
    int BeginBlockingPoll(bool *readHeld) override;
    /** @brief 持读权收尾：fdReadable（含出错）→ read_events，否则 cancel_read */
    void FinishBlockingPoll(bool fdReadable) override;
    // 窗口定制
    void SetDecoration(WindowDecoration decoration) override;
    void SetDragRegions(const std::vector<DragRegion> &regions) override;
    void SetShape(const std::vector<std::pair<int, int>> &polygon) override;
    void SetShapeMask(const std::uint8_t *maskData, int width, int height) override;
    void SetResizable(bool resizable) override;
    /** @brief 设置鼠标指针形状（wp_cursor_shape_v1；缺扩展时回落默认箭头） */
    void SetCursorShape(CursorShape shape) override;

    // 系统 IME（zwp_text_input_v3：enable/状态/commit；候选窗由 cursor_rectangle 定位）
    bool ShowKeyboard(const TextInputTraits &traits) override;
    void HideKeyboard() override;
    void SetImeTextCallback(ImeTextCallback callback) override;
    // 声明在接口、定义在 impl（与 win32/drm 同口径；类内内联会与
    // src/window_wayland.cpp 的定义重复，cxx17 快照线直接重定义报错）
    void SetRawEventCallback(RawEventCallback callback) override;

    // 窗口控制（xdg_toplevel 能力内实现；无能力项 no-op）
    void MinimizeWindow() override;
    void MaximizeWindow() override;
    void RestoreWindow() override;
    bool IsWindowMaximized() const override;
    void CloseWindow() override;
    bool SetWindowIcon(const std::string &path) override { (void)path; return false; }

    // 剪贴板（wl_data_device_manager：文本 + 自定义格式 mime；需最近输入 serial 才能持有 selection）
    bool GetClipboardText(std::string &out) override;
    bool SetClipboardText(const std::string &text) override;
    bool GetClipboardCustom(const char *fmtName, std::string &out) override;
    bool SetClipboardCustom(const char *fmtName, const std::string &bytes) override;

private:
    friend struct WaylandImpl;

    /// 向 Application 交付原始事件（回调空 = 拆卸序已摘，静默丢弃）
    void emit(const RawEvent &event);
    /// 按 wl_output 物理工作区重算固有系数 S₀（工作区 ÷ 1920×1080 基准屏）
    void recomputeScale();

    void *impl_ = nullptr;    // WaylandImpl*（.cpp 定义，接口不泄漏 Wayland 类型）
    int width_ = 0;           // 物理客户区宽（swapchain 口径）
    int height_ = 0;          // 物理客户区高
    int designWidth_ = 1280;     // Create 传入的逻辑设计宽
    int designHeight_ = 800;     // Create 传入的逻辑设计高
    float s0_ = 1.0f;            // 显示系数 S（wl_output scale = 物理 ÷ 逻辑）
    WindowDecoration decoration_ = WindowDecoration::Normal;
    bool resizable_ = true;
    bool fullscreen_ = false;    // 全屏：窗口尺寸由合成器下发（嵌入式 kiosk）
    std::vector<DragRegion> dragRegions_;    // 自绘标题栏拖拽区（逻辑窗口坐标）
    RawEventCallback rawCallback_ = nullptr;
    ImeTextCallback imeCallback_ = nullptr;    // 平台→框架最终文本回送
};
#endif // KWIK_PLATFORM_WINDOW_WAYLAND_H
