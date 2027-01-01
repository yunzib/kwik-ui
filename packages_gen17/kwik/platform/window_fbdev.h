#ifndef KWIK_PLATFORM_WINDOW_FBDEV_H
#define KWIK_PLATFORM_WINDOW_FBDEV_H

#include "kwik/platform/window.h"
#include "kwik/std_umbrella.h"

/**
 * @brief Linux Framebuffer（/dev/fb*）平台窗口实现——fbdev 兼容输出路径
 *
 * 全屏接管：Create() 打开 /dev/fb0，FBIOGET_VSCREENINFO/FSCREENINFO 取当前
 * mode（设备上是 480×800 / 32bpp / XRGB8888）并 mmap 整块 framebuffer；
 * 无标题栏/拖动/缩放语义（SetDecoration/SetShape/SetResizable 为 no-op）。
 *
 * 呈现边界：
 * - 软件模拟不做——LockBackBuffer 恒返回 false；
 * - GPU 渲染由 GLES 3.0 后端（KWIK_RENDER_FBDEV）经 GBM/EGL 离屏渲染后，
 *   调 PresentPixels() 把 32 位 ARGB8888 帧拷入 /dev/fb0 映射（单缓冲直扫，
 *   无页翻转，可能有撕裂）。
 * - fbdev 模拟本身由内核 DRM fbdev emulation 提供，GLES/GBM 仍需 GPU 设备
 *   节点（/dev/dri/card*）创建离屏上下文；屏幕上同时只能由本窗口或
 *   合成器/DRM 应用之一显示。
 *
 * 输入：libevdev 读 /dev/input/event*（与 drm 后端同款翻译层）。
 * DPI：固定 1.0（物理像素直出）。
 */
class PlatformWindowFBDev : public PlatformWindow {
public:
    PlatformWindowFBDev();
    ~PlatformWindowFBDev() override;

    // 窗口生命周期
    using PlatformWindow::Create;    // 保留带 WindowOptions 的基类重载（全屏后端忽略选项）
    bool Create(const std::string &title, int width, int height) override;
    void Destroy() override;
    void Show() override;
    void Hide() override;
    void GetSize(int *width, int *height) const override;
    float GetDpiScale() const override;
    void GetScreenWorkArea(int *width, int *height) override;
    // 软件渲染——按既有边界恒不支持（本后端仅 GPU 离屏渲染 + fbdev 拷贝）
    bool LockBackBuffer(void **pixels, int *stride) override;
    void UnlockBackBuffer() override;
    void Present() override;

    /**
     * @brief 提交一帧 32 位像素到 /dev/fb0（GLES 后端呈现出口）
     *
     * 源像素为小端 32 位 ARGB8888（内存序 B,G,R,A），行 0 = 屏幕顶部；
     * 尺寸必须与当前 framebuffer 的 xres/yres 一致；按 fb 的 RGBA 位偏移
     * 写入 mmap 映射（XRGB8888 时等价逐行 memcpy）。
     * @return true 已写入；false 参数不匹配 / 未创建 / 写失败
     */
    bool PresentPixels(const std::uint8_t *pixels, int width, int height, int stride);

    // GPU 渲染：nativeHandle 返回 nullptr（RenderThread 在 KWIK_RENDER_FBDEV
    // 构建把 &window_ 下发给 GLBackend，经 AsFbdevWindow 取本窗口）
    void *GetNativeHandle() const override { return nullptr; }
    // 事件
    void PollEvents() override;
    void WaitEvents() override;
    /** @brief 输入 fd 聚合的 epoll fd（无输入设备返回 -1，主循环退回 4ms 轮询） */
    int BeginBlockingPoll(bool *readHeld) override;
    void SetRawEventCallback(RawEventCallback callback) override;
    // 窗口定制（全屏接管语义，恒 no-op）
    void SetDecoration(WindowDecoration decoration) override;
    void SetShape(const std::vector<std::pair<int, int>> &polygon) override;
    void SetShapeMask(const std::uint8_t *maskData, int width, int height) override;
    void SetResizable(bool resizable) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    int width_ = 0;
    int height_ = 0;
    bool created_ = false;
    RawEventCallback rawCallback_ = nullptr;
};

/**
 * @brief fbdev WSI 配对桥：从通用窗口取 fbdev 输出端
 *
 * fbdev 渲染后端（KWIK_RENDER_FBDEV）与 fbdev 窗口是编译期绑定的 WSI 对——
 * 该构建下窗口唯一实现就是 PlatformWindowFBDev，所以这是全函数；不匹配
 * 返回 nullptr（非 fbdev 构建不会编译本模块）。不让 PlatformWindow 长出
 * fbdev 专有能力。
 */
PlatformWindowFBDev *AsFbdevWindow(PlatformWindow *window);
#endif // KWIK_PLATFORM_WINDOW_FBDEV_H
