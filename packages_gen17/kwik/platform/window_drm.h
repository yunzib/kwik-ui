#ifndef KWIK_PLATFORM_WINDOW_DRM_H
#define KWIK_PLATFORM_WINDOW_DRM_H

#include "kwik/platform/window.h"
#include "kwik/std_umbrella.h"

/**
 * @brief DRM/KMS 平台窗口实现——无合成器的裸 Linux 路径
 *
 * 全屏接管：Create() 打开 /dev/dri/cardN，挑 connected connector 的
 * preferred mode（设备上是 DSI-1 480×800@60），保存原 CRTC 后 SetCrtc
 * 到本地 dumb buffer 上；窗口无标题栏/拖动/缩放语义（SetDecoration/
 * SetShape/SetResizable 为 no-op）。
 *
 * 呈现两条路：
 * - 软件：LockBackBuffer 直接写 dumb buffer 映射，Present 做页翻转
 * - GPU：Vulkan surfaceless + dma-buf 零拷贝——渲染器出可扫描 VkImage，
 *   导出 fd/stride/offset 经 PresentDmabuf 交给平台建 FB 并翻页
 *
 * 输入：evdev（/dev/input/event*）触摸 + 键盘。GetDpiScale 固定 1.0
 * （物理像素直出）。
 */
class PlatformWindowDRM : public PlatformWindow {
public:
    PlatformWindowDRM();
    ~PlatformWindowDRM() override;

    // 窗口生命周期
    using PlatformWindow::Create;    // 保留带 WindowOptions 的基类重载（全屏后端忽略选项）
    bool Create(const std::string &title, int width, int height) override;
    void Destroy() override;
    void Show() override;
    void Hide() override;
    void GetSize(int *width, int *height) const override;
    float GetDpiScale() const override;
    void GetScreenWorkArea(int *width, int *height) override;
    // 软件渲染
    bool LockBackBuffer(void **pixels, int *stride) override;
    void UnlockBackBuffer() override;
    void Present() override;
    // GPU 渲染（surfaceless；扫描输出由本窗口承担）
    void *GetNativeHandle() const override { return nullptr; }

    /**
     * @brief DRM 设备 fd（card0，KMS/页翻转由本窗口独占）
     *
     * 渲染器的 DRM WSI 用它查询 dma-buf/modifier 能力（VkPhysicalDeviceDrmPropertiesEXT）。
     */
    int GetDeviceFd() const;

    /**
     * @brief 提交一帧 dma-buf 可扫描图像（零拷贝扫描输出）
     *
     * 渲染器出 DRM_FORMAT_MOD_LINEAR 的 VkImage 并导出 fd/stride/offset；
     * 本方法导入成 FB 后页翻转，返回时翻转已完成（100ms 超时保护）。
     * @return true 已上屏；false 导入/翻页失败（该帧丢弃）
     */
    bool PresentDmabuf(int dmabufFd, std::uint32_t stride, std::uint32_t offset, std::uint64_t modifier);
    // 事件
    void PollEvents() override;
    void WaitEvents() override;
    /** @brief 输入 fd 聚合的 epoll fd（无输入设备返回 -1，主循环退回 4ms 轮询） */
    int BeginBlockingPoll(bool *readHeld) override;
    void SetRawEventCallback(RawEventCallback callback) override;
    // 窗口定制（全屏裸屏下无意义）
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
 * @brief DRM WSI 配对桥：从通用窗口取 KMS 扫描输出端
 *
 * DRM 渲染后端（KWIK_RENDER_DRM）与 DRM 窗口是编译期绑定的 WSI 对——
 * 该构建下窗口唯一实现就是 PlatformWindowDRM，所以这是全函数；不匹配
 * 返回 nullptr（非 DRM 构建不会编译本模块）。不让 PlatformWindow 长出
 * DRM 专有能力。
 */
PlatformWindowDRM *AsDrmWindow(PlatformWindow *window);
#endif // KWIK_PLATFORM_WINDOW_DRM_H
