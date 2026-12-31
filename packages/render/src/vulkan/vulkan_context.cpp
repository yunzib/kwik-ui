module;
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
#include <vulkan/vulkan.h>
// Vulkan 1.1.70 旧头缺少 VK_ERROR_UNKNOWN（Vulkan 1.2 枚举，值 -13）；
// 新 SDK 头自带该枚举，此兼容宏仅旧头生效
#ifndef VK_ERROR_UNKNOWN
#define VK_ERROR_UNKNOWN ((VkResult)-13)
#endif
#if defined(_WIN32)
#include <Windows.h>
#include <vulkan/vulkan_win32.h>
#elif defined(__ANDROID__)
// Android 原生呈现：nativeHandle = ANativeWindow*（glue INIT_WINDOW 时下发）
#include <vulkan/vulkan_android.h>
#include <android/native_window.h>
#elif defined(__OHOS__)
// 鸿蒙原生呈现：nativeHandle = OHNativeWindow*（XComponent surface 回调下发）
// VK_USE_PLATFORM_OHOS 由构建定义；WSI 由系统 swapchain 层提供
#include <vulkan/vulkan_ohos.h>
#include <native_window/external_window.h>
#elif defined(__linux__) && !defined(KWIK_RENDER_DRM)
#if defined(KWIK_RENDER_X11)
// X11 原生呈现：nativeHandle = X11NativeHandle*（Display* + Window）。
// Xlib 头需先于 vulkan_xlib.h，随后清掉 Xlib 宏防污染模块代码。
#include <X11/Xlib.h>
#include <vulkan/vulkan_xlib.h>
#undef None
#undef Bool
#undef Status
#undef True
#undef False
#undef Success
#undef CursorShape    // X11/X.h 光标尺寸宏与 kwik::CursorShape 同名
#else
// Wayland 原生呈现：nativeHandle = wl_surface*，display 经 wl_surface_get_display 取回。
// DRM 后端（KWIK_RENDER_DRM）无 Wayland 依赖：Vulkan 走 surfaceless + dma-buf。
#include <vulkan/vulkan_wayland.h>
#include <wayland-client.h>
#endif
#endif
#if defined(__linux__) && defined(KWIK_RENDER_DRM)
#include <unistd.h>    // close（销毁导出的 dma-buf fd）
#endif
// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>
module kwik.render.vulkan.context;
import std;
import kwik.core.types;
import kwik.core.log;
#if defined(KWIK_RENDER_DRM)
// DRM WSI 配对：RenderThread 在 DRM 构建把 PlatformWindow* 作为 nativeHandle
// 下发，这里换成 KMS 扫描输出端（PresentDmabuf）
import kwik.platform.window;
import kwik.platform.drm_window;
#endif
#if defined(KWIK_RENDER_X11)
// X11 WSI 配对：nativeHandle 为 X11NativeHandle*（Display* + Window）
import kwik.platform.x11_window;
#endif

#include "kwik/compat.h"    // kwik::source_location / kwik::format（须在 import std 之后）

// DRM 扫描输出图的 pass 终态：外部 dma-buf 不是 swapchain 图，不能停在
// PRESENT_SRC_KHR；停在 COLOR_ATTACHMENT 供 KMS 直接扫描，下帧同布局复用。
#if defined(KWIK_RENDER_DRM)
constexpr VkImageLayout kScanoutLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
// DRM_FORMAT_MOD_LINEAR（drm_fourcc.h：linear 恒为 0，避免 render 依赖 libdrm 头）
constexpr std::uint64_t kDrmFormatModLinear = 0;
#else
constexpr VkImageLayout kScanoutLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
#endif

#if defined(KWIK_RENDER_DRM)
struct VulkanContext::DrmImpl {
    struct Image {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        int fd = -1;               ///< 导出的 dma-buf fd（本侧持有，销毁时关闭）
        std::uint32_t stride = 0;  ///< 行跨距（字节）
        std::uint32_t offset = 0;  ///< 首像素偏移
        std::uint64_t modifier = 0;///< DRM_FORMAT_MOD_LINEAR（=0）
    };
    PlatformWindowDRM *window = nullptr;    ///< KMS 扫描输出端（平台持有 master/mode/翻页）
    int fd = -1;                            ///< DRM 设备 fd（能力查询/日志）
    std::vector<Image> images;
    PFN_vkGetMemoryFdKHR getMemoryFd = nullptr;
};
#endif

// ── 单位四边形（所有管线复用）──────────────────────────────────
namespace {
const float kQuadVertices[] = {0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f};
const std::uint16_t kQuadIndices[] = {0, 1, 2, 0, 2, 3};
constexpr std::uint32_t MAX_FRAMES_IN_FLIGHT = VulkanContext::kMaxFramesInFlight;    // 别名到导出常量（唯一事实源）
}    // namespace

static VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                    VkDebugUtilsMessageTypeFlagsEXT /*type*/,
                                                    const VkDebugUtilsMessengerCallbackDataEXT *data,
                                                    void * /*userData*/) {
    if (!data) return VK_FALSE;
    switch (severity) {
    case VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT: Log::error("[VK] {}", data->pMessage); break;
    case VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT: Log::warn("[VK] {}", data->pMessage); break;
    default: Log::debug("[VK] {}", data->pMessage); break;
    }
    return VK_FALSE;
}

// ================================================================
// 析构 / shutdown
// ================================================================
VulkanContext::~VulkanContext() {
    shutdown();
#if defined(KWIK_RENDER_DRM)
    delete drm_;    // 初始化早退（vkDevice_ 未建）时的收尾
    drm_ = nullptr;
#endif
}
void VulkanContext::destroyDebugMessenger() {
    if (debugMessenger_ == VK_NULL_HANDLE) return;
    if (vkInstance_ != VK_NULL_HANDLE) {
        auto destroyFn =
            (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(vkInstance_, "vkDestroyDebugUtilsMessengerEXT");
        if (destroyFn) destroyFn(vkInstance_, debugMessenger_, nullptr);
        else Log::warn("destroyDebugMessenger: vkDestroyDebugUtilsMessengerEXT 入口缺失");
    }
    debugMessenger_ = VK_NULL_HANDLE;
}

void VulkanContext::shutdown() {
    if (vkDevice_ != VK_NULL_HANDLE) {
        VkResult idle = vkDeviceWaitIdle(vkDevice_);
        if (idle != VK_SUCCESS)
            Log::warn("VulkanContext::shutdown: vkDeviceWaitIdle failed {}", static_cast<int>(idle));
        destroyCanvas();    // scFramebuffers_ + depth（SC 图归 swapchain，随链销毁）
        for (auto &s : imageAvailableSemaphores_)
            if (s != VK_NULL_HANDLE) vkDestroySemaphore(vkDevice_, s, nullptr);
        imageAvailableSemaphores_.clear();
        for (auto &s : renderFinishedSemaphores_)
            if (s != VK_NULL_HANDLE) vkDestroySemaphore(vkDevice_, s, nullptr);
        renderFinishedSemaphores_.clear();
        for (auto &f : inFlightFences_)
            if (f != VK_NULL_HANDLE) vkDestroyFence(vkDevice_, f, nullptr);
        inFlightFences_.clear();
        if (commandPool_ != VK_NULL_HANDLE) {
            vkDestroyCommandPool(vkDevice_, commandPool_, nullptr);
            commandPool_ = VK_NULL_HANDLE;
        }
        if (indexBuffer_ != VK_NULL_HANDLE) {
            vkDestroyBuffer(vkDevice_, indexBuffer_, nullptr);
            indexBuffer_ = VK_NULL_HANDLE;
        }
        if (indexBufferMemory_ != VK_NULL_HANDLE) {
            vkFreeMemory(vkDevice_, indexBufferMemory_, nullptr);
            indexBufferMemory_ = VK_NULL_HANDLE;
        }
        if (vertexBuffer_ != VK_NULL_HANDLE) {
            vkDestroyBuffer(vkDevice_, vertexBuffer_, nullptr);
            vertexBuffer_ = VK_NULL_HANDLE;
        }
        if (vertexBufferMemory_ != VK_NULL_HANDLE) {
            vkFreeMemory(vkDevice_, vertexBufferMemory_, nullptr);
            vertexBufferMemory_ = VK_NULL_HANDLE;
        }
        if (renderPass_ != VK_NULL_HANDLE) vkDestroyRenderPass(vkDevice_, renderPass_, nullptr);
        if (renderPassPlain_ != VK_NULL_HANDLE) vkDestroyRenderPass(vkDevice_, renderPassPlain_, nullptr);
        renderPass_ = renderPassPlain_ = VK_NULL_HANDLE;
        if (pipelineCache_ != VK_NULL_HANDLE) {
            vkDestroyPipelineCache(vkDevice_, pipelineCache_, nullptr);
            pipelineCache_ = VK_NULL_HANDLE;
        }
        // [测试专用] golden image：回读缓冲（未开启时恒空）
        destroyCaptureBuffer();

        cleanupSwapchain();
        vkDestroyDevice(vkDevice_, nullptr);
        vkDevice_ = VK_NULL_HANDLE;
    }

    // 即使 device 从未建成（initialize 中途失败），instance 级对象也须按依赖
    // 逆序释放；debug messenger 必须先于 instance 销毁。
    if (vkSurface_ != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(vkInstance_, vkSurface_, nullptr);
        vkSurface_ = VK_NULL_HANDLE;
    }
    destroyDebugMessenger();
    if (vkInstance_ != VK_NULL_HANDLE) {
        vkDestroyInstance(vkInstance_, nullptr);
        vkInstance_ = VK_NULL_HANDLE;
    }
    vkPhysicalDevice_ = VK_NULL_HANDLE;
    vkQueue_ = VK_NULL_HANDLE;
    queueFamilyIndex_ = 0;
    getHostPointerProps_ = nullptr;
    hostImportAlignment_ = 0;
    nativeHandle_ = nullptr;
    justRecreated_ = false;
    suboptimalPending_ = false;
    surfaceLostPending_ = false;
#if defined(KWIK_RENDER_DRM)
    delete drm_;    // 图像环已在 cleanupSwapchain 释放；部分初始化失败也可收尾
    drm_ = nullptr;
#endif
}
// ================================================================
// initialize — 核心初始化（Instance → Device → Swapchain → ...）
// ================================================================
bool VulkanContext::initialize(void *nativeHandle, bool enable3D, int width, int height) {
    depthEnabled_ = enable3D;    // 114：静态声明，pass/framebuffer/depth 全链据此
    nativeHandle_ = nativeHandle;    // surface lost 自愈重绑同窗口用；rebindSurface 会更新
    justRecreated_ = false;
    suboptimalPending_ = false;
    surfaceLostPending_ = false;
#if defined(KWIK_RENDER_DRM)
    // DRM 构建：nativeHandle 是 PlatformWindow*（RenderThread 下发），换成
    // KMS 扫描输出端；没有它就无法呈现，直接失败而不是建出不能上屏的链
    drm_ = new DrmImpl();
    auto *platformWindow = static_cast<PlatformWindow *>(nativeHandle);
    drm_->window = platformWindow ? AsDrmWindow(platformWindow) : nullptr;
    if (!drm_->window) {
        Log::error("DRM: nativeHandle 不是 PlatformWindowDRM（RenderThread 未下发窗口）");
        delete drm_;
        drm_ = nullptr;
        return false;
    }
    drm_->fd = drm_->window->GetDeviceFd();
    if (drm_->fd < 0) {
        Log::error("DRM: 窗口未持有 DRM 设备 fd（Create 失败？）");
        delete drm_;
        drm_ = nullptr;
        return false;
    }
#endif
    // Wayland（及任何 currentExtent undefined 的 WSI）首次建链的唯一尺寸来源；
    // Win32 的 caps.currentExtent 恒有定义，传入值在 createSwapchain 内被覆盖
    if (width > 0 && height > 0) {
        swapchainExtent_ = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
    }
    auto t0 = std::chrono::steady_clock::now();
    if (!createInstance(nativeHandle)) {
        shutdown();
        return false;
    }
    Log::info("[startup] ctx.createInstance = {} ms",
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());

    auto t1 = std::chrono::steady_clock::now();
    if (!pickPhysicalDevice()) {
        shutdown();
        return false;
    }
    Log::info("[startup] ctx.pickPhysicalDevice = {} ms",
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t1).count());

    auto t2 = std::chrono::steady_clock::now();
    if (!createLogicalDevice()) {
        shutdown();
        return false;
    }
    Log::info("[startup] ctx.createLogicalDevice = {} ms",
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t2).count());
    vkGetDeviceQueue(vkDevice_, queueFamilyIndex_, 0, &vkQueue_);
    if (vkQueue_ == VK_NULL_HANDLE) {
        Log::error("initialize: vkGetDeviceQueue 返回空队列");
        shutdown();
        return false;
    }

    // ── 管线缓存（§四）：14 条管线工厂共用，加速同源派生（blurH/blurV 等）；
    //    进程内生效，磁盘持久化留作后续 ──
    VkPipelineCacheCreateInfo pcci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    if (vkCreatePipelineCache(vkDevice_, &pcci, nullptr, &pipelineCache_) != VK_SUCCESS) {
        pipelineCache_ = VK_NULL_HANDLE;    // 可选加速，失败降级为无缓存继续
    }

    auto t3 = std::chrono::steady_clock::now();
    if (!createSwapchain()) {
        shutdown();
        return false;
    }
    Log::info("[startup] ctx.createSwapchain = {} ms (extent {}x{})",
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t3).count(),
              swapchainExtent_.width, swapchainExtent_.height);

    auto t4 = std::chrono::steady_clock::now();
    if (!createRenderPass()) {
        shutdown();
        return false;
    }
    Log::info("[startup] ctx.createRenderPass(双变体) = {} ms",
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t4).count());

    auto t5 = std::chrono::steady_clock::now();
    if (!createCommandBuffers()) {
        shutdown();
        return false;
    }
    Log::info("[startup] ctx.createCommandBuffers = {} ms",
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t5).count());

    // 114 depth 静态声明：仅 enable3D 窗口建全屏 D16 附件（4.6M @1920×1200）；
    // 2D 窗口恒不建，主 pass 走 plain 变体
    if (depthEnabled_) {
        auto t6 = std::chrono::steady_clock::now();
        if (!createDepthImage()) {
            shutdown();
            return false;
        }
        Log::info("[startup] ctx.createDepthImage = {} ms",
                  std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t6).count());
    }

    auto t7 = std::chrono::steady_clock::now();
    if (!createScFramebuffers()) {
        shutdown();
        return false;
    }
    Log::info("[startup] ctx.createScFramebuffers = {} ms",
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t7).count());

    auto t8 = std::chrono::steady_clock::now();
    if (!createVertexBuffer()) {
        shutdown();
        return false;
    }
    Log::info("[startup] ctx.createVertexBuffer = {} ms",
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t8).count());

    auto t9 = std::chrono::steady_clock::now();
    if (!createSyncObjects()) {
        shutdown();
        return false;
    }
    Log::info("[startup] ctx.createSyncObjects = {} ms",
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t9).count());

    // ── [测试专用] golden image begin ──
    // env 开启逐帧回读（test/tools/golden.py 注入）。写成 env 而非公开 API
    // 调用点，是为了让 example 在两个构建线（cxx26/cxx17 快照）零改动即可
    // 出图；生产运行无此 env 时零开销。
    // DRM：扫描输出图是 B8G8R8A8 + 外部内存，回读通路（R8G8B8A8 swapchain）
    // 不适用，直接忽略该 env。
#if !defined(KWIK_RENDER_DRM)
    if (const char *capture = std::getenv("KWIK_CAPTURE"); capture && *capture) {
        capturePath_ = capture;
        Log::info("[capture] golden image readback -> {}", capturePath_);
    }
#endif
    // ── [测试专用] golden image end ──
    return true;
}
// ================================================================
// resize — 重建 swapchain + canvas，返回 bool
// ================================================================
// ================================================================
// resize — 重建 swapchain + canvas，返回 bool
// 短路判断改用 surface 实际尺寸（caps.currentExtent），事件参数 w/h 仅作日志参考；
// 成功重建后置位 justRecreated_，通知下一成功帧强制全量重绘。
// ================================================================
bool VulkanContext::resize(int w, int h, bool force) {
#if defined(KWIK_RENDER_DRM)
    // KMS mode 固定（面板原生分辨率）：窗口不可缩放，扫描输出图必须与 mode
    // 同尺寸。尺寸事件与当前 extent 不一致也不重建，保持既有图像环。
    (void)w;
    (void)h;
    (void)force;
    return drm_ && !drm_->images.empty();
#endif
    if (vkDevice_ == VK_NULL_HANDLE || vkPhysicalDevice_ == VK_NULL_HANDLE || vkSurface_ == VK_NULL_HANDLE) return false;
    // ── ① 查询 surface 当前真实尺寸（Windows 上 currentExtent 恒为窗口客户区）──
    VkSurfaceCapabilitiesKHR caps{};
    VkResult capsResult = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vkPhysicalDevice_, vkSurface_, &caps);
    if (capsResult != VK_SUCCESS) {
        if (capsResult == VK_ERROR_SURFACE_LOST_KHR) surfaceLostPending_ = true;
        Log::error("resize: vkGetPhysicalDeviceSurfaceCapabilitiesKHR failed: {}", static_cast<int>(capsResult),
                   kwik::source_location::current());
        return false;
    }

    // ── ② 最小化/不可见（0×0）：不可重建，直接失败（调用方决定跳帧/重试）──
    if (caps.currentExtent.width == 0 || caps.currentExtent.height == 0) {
        Log::debug("resize: surface 0x0 (minimized), skip (event {}x{})", w, h, kwik::source_location::current());
        return false;
    }

    // ── ③ 短路：以 surface 真实尺寸为准（而非事件参数，事件可能滞后）──
    //    currentExtent 为 std::numeric_limits<std::uint32_t>::max() 表示由 swapchain 决定（Win32 不会出现），此时退回事件尺寸比较。
    //    链缺失（上次失败遗留）时跳过短路必重建——extent 匹配不代表链存在
    const bool extentDefined = caps.currentExtent.width != std::numeric_limits<std::uint32_t>::max();
    // currentExtent undefined（Wayland）：事件尺寸为准；0×0 的"原地重建"
    // 调用（如 SUBOPTIMAL 自愈）沿用当前 extent，不得退回 0 被 clamp 成 1×1
    const std::uint32_t targetW =
        extentDefined ? caps.currentExtent.width : (w > 0 ? static_cast<std::uint32_t>(w) : swapchainExtent_.width);
    const std::uint32_t targetH =
        extentDefined ? caps.currentExtent.height : (h > 0 ? static_cast<std::uint32_t>(h) : swapchainExtent_.height);
    if (targetW == 0 || targetH == 0) {
        Log::error("resize: 无法确定有效 swapchain 尺寸（event {}x{}），拒绝退化重建", w, h,
                   kwik::source_location::current());
        return false;
    }
    if (!force && swapchain_ != VK_NULL_HANDLE && swapchainExtent_.width == targetW &&
        swapchainExtent_.height == targetH) {
        Log::debug("resize: extent unchanged {}x{} (event {}x{}), skip", swapchainExtent_.width,
                   swapchainExtent_.height, w, h, kwik::source_location::current());
        return true;
    }

    const std::uint32_t oldW = swapchainExtent_.width;
    const std::uint32_t oldH = swapchainExtent_.height;

    VkResult idle = vkDeviceWaitIdle(vkDevice_);
    if (idle != VK_SUCCESS) {
        Log::error("resize: vkDeviceWaitIdle failed {}", static_cast<int>(idle), kwik::source_location::current());
        return false;
    }

    // ── ④ 仅释放 + 重建 swapchain 和 canvas（不碰 sync objects / command buffers）──
    destroyCanvas();

    // 保留旧 swapchain 句柄，经 oldSwapchain 传入新建（spec 要求：同 surface 上存在
    // 未 retire 的 swapchain 时必须传 oldSwapchain，否则可能 NATIVE_WINDOW_IN_USE）
    VkSwapchainKHR oldSwapchain = swapchain_;
    swapchain_ = VK_NULL_HANDLE;
    for (auto &iv : swapchainImageViews_) {
        if (iv) vkDestroyImageView(vkDevice_, iv, nullptr);
    }
    swapchainImageViews_.clear();
    swapchainImages_.clear();
    accumulatedDirtyRects_.clear();
    accumulatedDamageLogical_.clear();    // 新链各图内容失效，双域账本一并重置
    swapchainImageLayouts_.clear();

    // currentExtent 未定义（Wayland）：createSwapchain 无法从 caps 取目标尺寸，
    // 只能 clamp 现有 swapchainExtent_——必须先把目标值写回，否则重建仍是旧尺寸
    // （最大化/手动缩放在 Wayland 下表现为 surface 变大、buffer 停在左上角的根因）
    if (!extentDefined) swapchainExtent_ = {targetW, targetH};

    if (!createSwapchain(oldSwapchain)) {
        Log::error("resize: createSwapchain failed ({}x{})", targetW, targetH, kwik::source_location::current());
        if (oldSwapchain != VK_NULL_HANDLE) { vkDestroySwapchainKHR(vkDevice_, oldSwapchain, nullptr); }
        // createSwapchain 可能在 view 创建步失败遗留新链半成品——统一释放，
        // 进入"无 swapchain"恢复态（beginFrame 帧首检测缺失并重试重建）
        cleanupSwapchain();
        return false;
    }

    // 新链已建立，安全销毁旧链
    if (oldSwapchain != VK_NULL_HANDLE) { vkDestroySwapchainKHR(vkDevice_, oldSwapchain, nullptr); }

    // present 等待信号量按图像索引，数量必须与新链一致（旧链信号量已无在飞
    // 呈现——上面已 waitIdle），此处整体重建
    if (!createRenderFinishedSemaphores()) {
        Log::error("resize: renderFinished semaphore recreation failed ({}x{})", targetW, targetH,
                   kwik::source_location::current());
        cleanupSwapchain();
        return false;
    }

    // depth 仅 enable3D 窗口随 resize 重建（2D 窗口恒无 depth 附件）
    if (depthEnabled_ && !createDepthImage()) {
        Log::error("resize: depth recreation failed ({}x{})", targetW, targetH, kwik::source_location::current());
        cleanupSwapchain();
        destroyCanvas();
        return false;
    }
    if (!createScFramebuffers()) {
        Log::error("resize: sc framebuffer recreation failed ({}x{})", targetW, targetH,
                   kwik::source_location::current());
        // 帧缓冲缺失新链同样不可呈现——释放进"无 swapchain"恢复态
        cleanupSwapchain();
        destroyCanvas();
        return false;
    }

    currentImageIndex_ = 0;
    frameIndex_ = 0;
    suboptimalPending_ = false;
    surfaceLostPending_ = false;
    justRecreated_ = true;    // ← 下一成功帧强制全量重绘（新链各图 layout UNDEFINED，内容全部失效）

    Log::info("resize: recreated swapchain+framebuffers {}x{} → {}x{} (event {}x{})", oldW, oldH, swapchainExtent_.width,
              swapchainExtent_.height, w, h, kwik::source_location::current());
    return true;
}

/**
 * @brief 释放 surface 绑定资源（移动端切后台/挂起）
 *
 * 只销毁 swapchain/帧缓冲/VkSurface，保留 instance/device/队列/管线/
 * 纹理/管线缓存——回前台 rebindSurface 后立即可画，无需重建设备。
 */
void VulkanContext::releaseSurface() {
#if defined(KWIK_RENDER_DRM)
    // 无 VkSurface；KMS 扫描输出图环常驻（裸屏无切后台语义）
    return;
#endif
    if (vkDevice_ == VK_NULL_HANDLE) return;
    VkResult idle = vkDeviceWaitIdle(vkDevice_);
    if (idle != VK_SUCCESS)
        Log::warn("releaseSurface: vkDeviceWaitIdle failed {}", static_cast<int>(idle));
    destroyCanvas();
    cleanupSwapchain();
    if (vkSurface_ != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(vkInstance_, vkSurface_, nullptr);
        vkSurface_ = VK_NULL_HANDLE;
    }
    // 保留最后一次有效 extent：新 surface 在 Wayland 等 currentExtent
    // undefined 平台若未带尺寸 rebind，需沿用该值，不能归零后 clamp 成 1×1。
    suboptimalPending_ = false;
    surfaceLostPending_ = false;
    Log::info("[surface] Vulkan surface 已释放（设备/管线保留，保留 extent {}x{}）", swapchainExtent_.width,
              swapchainExtent_.height);
}

/**
 * @brief 用新原生窗口重建 surface + swapchain（回前台/窗口重建）
 *
 * 与 initialize 的区别：不重建 instance/device/队列/管线，只重做
 * surface 相关链。render pass 按 swapchainFormat_ 创建；createSwapchain
 * 从 surface 支持列表选 UNORM（优先 RGBA8，否则 BGRA8），同一平台窗口重建
 * 时格式稳定，因此 render pass/管线无需重建。
 */
bool VulkanContext::rebindSurface(void *nativeHandle, int width, int height) {
#if defined(KWIK_RENDER_DRM)
    // 无 surface 可重绑；图像环随窗口生命周期常驻
    (void)nativeHandle;
    (void)width;
    (void)height;
    return drm_ && !drm_->images.empty();
#endif
    if (vkDevice_ == VK_NULL_HANDLE || vkInstance_ == VK_NULL_HANDLE) return false;
    // 新 surface 的目标尺寸：width/height > 0 时优先采用；<=0 沿用最近有效 extent
    if (width > 0 && height > 0) {
        swapchainExtent_ = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
    }
    nativeHandle_ = nativeHandle;
    VkResult idle = vkDeviceWaitIdle(vkDevice_);
    if (idle != VK_SUCCESS) {
        Log::error("[surface] vkDeviceWaitIdle failed {}", static_cast<int>(idle));
        return false;
    }
    destroyCanvas();
    cleanupSwapchain();
    if (vkSurface_ != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(vkInstance_, vkSurface_, nullptr);
        vkSurface_ = VK_NULL_HANDLE;
    }
    if (!createSurface(nativeHandle)) {
        Log::error("[surface] 新原生窗口创建 VkSurface 失败");
        return false;
    }
    if (!createSwapchain()) {
        Log::error("[surface] 重建 swapchain 失败");
        cleanupSwapchain();
        return false;
    }
    // present 等待信号量按图像数索引：新链图像数可能变化，整体重建
    if (!createRenderFinishedSemaphores()) {
        cleanupSwapchain();
        return false;
    }
    if (depthEnabled_ && !createDepthImage()) {
        cleanupSwapchain();
        destroyCanvas();
        return false;
    }
    if (!createScFramebuffers()) {
        cleanupSwapchain();
        destroyCanvas();
        return false;
    }

    currentImageIndex_ = 0;
    frameIndex_ = 0;
    suboptimalPending_ = false;
    surfaceLostPending_ = false;
    justRecreated_ = true;    // 新链内容全部失效 → 下一成功帧全量重绘
    Log::info("[surface] 重建 swapchain 完成 {}x{}", swapchainExtent_.width, swapchainExtent_.height);
    return true;
}

// ================================================================
// createInstance — Vulkan 实例 + 平台 Surface
// ================================================================
bool VulkanContext::createInstance(void *nativeHandle) {
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "KwiK UI";
    app.apiVersion = VK_API_VERSION_1_1;
    std::vector<const char *> ext;
#if !(defined(__linux__) && defined(KWIK_RENDER_DRM))
    ext.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
#endif
#if defined(_WIN32)
    ext.push_back(VK_KHR_WIN32_SURFACE_EXTENSION_NAME);
#elif defined(__ANDROID__)
    // Android 7.0+ 系统自带 libvulkan.so（NDK 直接链接，无 loader 库）
    ext.push_back(VK_KHR_ANDROID_SURFACE_EXTENSION_NAME);
#elif defined(__OHOS__)
    // 鸿蒙：系统 libvulkan.so（Vulkan 1.4 接口面，实际能力由 GPU 驱动决定）；
    // 表面扩展为 VK_OHOS_surface（系统 swapchain 层隐式提供）
    ext.push_back(VK_OHOS_SURFACE_EXTENSION_NAME);
#elif defined(__linux__) && !defined(KWIK_RENDER_DRM)
#if defined(KWIK_RENDER_X11)
    ext.push_back(VK_KHR_XLIB_SURFACE_EXTENSION_NAME);
#else
    ext.push_back(VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME);
#endif
#endif
#if defined(__linux__) && defined(KWIK_RENDER_DRM)
    // 1.0 设备（PanVK）导出 dma-buf 需要的能力查询入口：external_memory_capabilities
    // 提供 vkGetPhysicalDeviceExternalImageFormatProperties，properties2 提供
    // 带 pNext 的格式查询。1.1 实例上已核心化，但显式启用无害。
    {
        std::uint32_t n = 0;
        VkResult enumRes = vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr);
        if (enumRes == VK_SUCCESS && n > 0) {
            std::vector<VkExtensionProperties> props(n);
            enumRes = vkEnumerateInstanceExtensionProperties(nullptr, &n, props.data());
            if (enumRes != VK_SUCCESS) props.clear();
            auto has = [&props](const char *name) {
                for (const auto &p : props)
                    if (strcmp(p.extensionName, name) == 0) return true;
                return false;
            };
            for (const char *name :
                 {VK_KHR_EXTERNAL_MEMORY_CAPABILITIES_EXTENSION_NAME,
                  VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME}) {
                if (has(name)) ext.push_back(name);
            }
        }
    }
#endif
    ext.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = (std::uint32_t)ext.size();
    ci.ppEnabledExtensionNames = ext.data();

    // 条件启用 validation layer
    const char *validationLayers[] = {"VK_LAYER_KHRONOS_validation"};
    std::uint32_t layerCount = 0;
    bool hasValidation = false;
    VkResult layerEnum = vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
    if (layerEnum == VK_SUCCESS && layerCount > 0) {
        std::vector<VkLayerProperties> available(layerCount);
        layerEnum = vkEnumerateInstanceLayerProperties(&layerCount, available.data());
        if (layerEnum == VK_SUCCESS) {
            for (auto &l : available) {
                if (strcmp(l.layerName, "VK_LAYER_KHRONOS_validation") == 0) {
                    hasValidation = true;
                    break;
                }
            }
        }
    }
    // KWIK_VALIDATION 环境变量覆盖编译期开关：=1 强制开（自查/冒烟），=0 强制关，
    // 未设则按 KWIK_ENABLE_VALIDATION 编译选项
    bool wantValidation = false;
#ifdef KWIK_ENABLE_VALIDATION
    wantValidation = true;
#endif
    if (const char *venv = std::getenv("KWIK_VALIDATION")) { wantValidation = (venv[0] == '1'); }
    if (wantValidation && hasValidation) {
        ci.enabledLayerCount = 1;
        ci.ppEnabledLayerNames = validationLayers;
    }

    // 创建实例（若不支持 VK_EXT_debug_utils 则降级重试）
    vkInstance_ = VK_NULL_HANDLE;
    bool debugUtilsEnabled = true;
    VkResult instResult = vkCreateInstance(&ci, nullptr, &vkInstance_);
    if (instResult == VK_ERROR_EXTENSION_NOT_PRESENT) {
        ext.pop_back();    // 去掉 VK_EXT_debug_utils
        debugUtilsEnabled = false;
        ci.enabledExtensionCount = (std::uint32_t)ext.size();
        instResult = vkCreateInstance(&ci, nullptr, &vkInstance_);
    }
    // PanVK 24.0.9 只声明 Vulkan 1.0：1.1 实例被拒时降级重试
    if (instResult == VK_ERROR_INCOMPATIBLE_DRIVER && app.apiVersion == VK_API_VERSION_1_1) {
        app.apiVersion = VK_API_VERSION_1_0;
        instResult = vkCreateInstance(&ci, nullptr, &vkInstance_);
    }
    if (instResult != VK_SUCCESS) return false;

    // ── 注册 Debug Messenger ──
    auto vkCreateDebugUtilsMessengerEXT =
        (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(vkInstance_, "vkCreateDebugUtilsMessengerEXT");
    if (debugUtilsEnabled && vkCreateDebugUtilsMessengerEXT && hasValidation) {
        VkDebugUtilsMessengerCreateInfoEXT dci{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
        dci.messageSeverity =
            VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
        dci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT
                          | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        dci.pfnUserCallback = debugCallback;
        VkResult messengerResult = vkCreateDebugUtilsMessengerEXT(vkInstance_, &dci, nullptr, &debugMessenger_);
        if (messengerResult != VK_SUCCESS) {
            debugMessenger_ = VK_NULL_HANDLE;
            // 验证层仍会运行，但消息无出口；不阻断初始化，仅提示
            Log::warn("debug messenger 创建失败 result={}（验证层输出不可用）", static_cast<int>(messengerResult));
        }
    }

    if (!createSurface(nativeHandle)) {
        // 部分初始化失败：debug messenger 必须先于 instance 销毁，避免泄漏/校验报错
        destroyDebugMessenger();
        vkDestroyInstance(vkInstance_, nullptr);
        vkInstance_ = VK_NULL_HANDLE;
        return false;
    }
    return true;
}

/**
 * @brief 创建平台 surface（从当前 vkInstance_ 与原生窗口句柄）
 *
 * 与 createInstance 拆开：移动端切后台/回前台只需换 surface（Qt/引擎
 * 通用做法），instance/device/管线全部保留。
 */
bool VulkanContext::createSurface(void *nativeHandle) {
    if (vkSurface_ != VK_NULL_HANDLE) return true;
    auto fail = [](const char *what, VkResult r) {
        Log::error("createSurface: {} failed {}", what, static_cast<int>(r));
        return false;
    };
    VkResult surfaceResult = VK_SUCCESS;
#if defined(_WIN32)
    if (!nativeHandle) {
        Log::error("createSurface: HWND 为空");
        return false;
    }
    VkWin32SurfaceCreateInfoKHR si{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
    si.hinstance = GetModuleHandle(nullptr);
    si.hwnd = static_cast<HWND>(nativeHandle);
    surfaceResult = vkCreateWin32SurfaceKHR(vkInstance_, &si, nullptr, &vkSurface_);
    if (surfaceResult != VK_SUCCESS) {
        vkSurface_ = VK_NULL_HANDLE;
        return fail("vkCreateWin32SurfaceKHR", surfaceResult);
    }
#elif defined(__ANDROID__)
    // Android 原生：nativeHandle 即 ANativeWindow*（窗口壳经
    // GetNativeHandle 下发，glue 的 APP_CMD_INIT_WINDOW 时取得）
    auto *anWindow = static_cast<ANativeWindow *>(nativeHandle);
    if (!anWindow) {
        Log::error("createSurface: ANativeWindow 为空");
        return false;
    }
    VkAndroidSurfaceCreateInfoKHR si{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
    si.window = anWindow;
    surfaceResult = vkCreateAndroidSurfaceKHR(vkInstance_, &si, nullptr, &vkSurface_);
    if (surfaceResult != VK_SUCCESS) {
        vkSurface_ = VK_NULL_HANDLE;
        return fail("vkCreateAndroidSurfaceKHR", surfaceResult);
    }
#elif defined(__OHOS__)
    // 鸿蒙原生：nativeHandle 即 OHNativeWindow*（XComponent surface 回调下发）
    auto *ohWindow = static_cast<OHNativeWindow *>(nativeHandle);
    if (!ohWindow) {
        Log::error("createSurface: OHNativeWindow 为空");
        return false;
    }
    VkSurfaceCreateInfoOHOS si{VK_STRUCTURE_TYPE_SURFACE_CREATE_INFO_OHOS};
    si.window = ohWindow;
    surfaceResult = vkCreateSurfaceOHOS(vkInstance_, &si, nullptr, &vkSurface_);
    if (surfaceResult != VK_SUCCESS) {
        vkSurface_ = VK_NULL_HANDLE;
        return fail("vkCreateSurfaceOHOS", surfaceResult);
    }
#elif defined(__linux__) && defined(KWIK_RENDER_DRM)
    // DRM surfaceless：无 VkSurfaceKHR；呈现走 dma-buf → KMS 页翻转
    (void)nativeHandle;
    (void)surfaceResult;
#elif defined(__linux__)
#if defined(KWIK_RENDER_X11)
    // X11 原生：nativeHandle 为 X11NativeHandle*（Display* + Window）
    auto *x11 = static_cast<X11NativeHandle *>(nativeHandle);
    if (!x11 || !x11->display || !x11->window) {
        Log::error("createSurface: X11NativeHandle 为空");
        return false;
    }
    VkXlibSurfaceCreateInfoKHR si{VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR};
    si.dpy = static_cast<Display *>(x11->display);
    si.window = static_cast<::Window>(x11->window);
    surfaceResult = vkCreateXlibSurfaceKHR(vkInstance_, &si, nullptr, &vkSurface_);
    if (surfaceResult != VK_SUCCESS) {
        vkSurface_ = VK_NULL_HANDLE;
        return fail("vkCreateXlibSurfaceKHR", surfaceResult);
    }
#else
    // Wayland 原生：nativeHandle 即 wl_surface*；wl_display 由 surface 反查，
    // 与窗口后端同一连接（合成器要求 surface 与 display 同源）
    auto *wlSurface = static_cast<wl_surface *>(nativeHandle);
    if (!wlSurface) {
        Log::error("createSurface: wl_surface 为空");
        return false;
    }
    VkWaylandSurfaceCreateInfoKHR si{VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR};
    si.display = wl_proxy_get_display(reinterpret_cast<wl_proxy *>(wlSurface));
    si.surface = wlSurface;
    surfaceResult = vkCreateWaylandSurfaceKHR(vkInstance_, &si, nullptr, &vkSurface_);
    if (surfaceResult != VK_SUCCESS) {
        vkSurface_ = VK_NULL_HANDLE;
        return fail("vkCreateWaylandSurfaceKHR", surfaceResult);
    }
#endif
#endif
    return true;
}
// ================================================================
// pickPhysicalDevice — 选取第一个满足条件的 GPU
// ================================================================
bool VulkanContext::pickPhysicalDevice() {
    std::uint32_t n = 0;
    VkResult enumResult = vkEnumeratePhysicalDevices(vkInstance_, &n, nullptr);
    if (enumResult != VK_SUCCESS || n == 0) {
        Log::error("pickPhysicalDevice: 枚举设备失败 result={} n={}", static_cast<int>(enumResult), n);
        return false;
    }
    std::vector<VkPhysicalDevice> devs(n);
    enumResult = vkEnumeratePhysicalDevices(vkInstance_, &n, devs.data());
    if (enumResult != VK_SUCCESS || n == 0) {
        Log::error("pickPhysicalDevice: 二次枚举设备失败 result={} n={}", static_cast<int>(enumResult), n);
        return false;
    }
    vkPhysicalDevice_ = devs[0];
    std::uint32_t fn = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(vkPhysicalDevice_, &fn, nullptr);
    if (fn == 0) {
        Log::error("pickPhysicalDevice: 设备无队列族");
        return false;
    }
    std::vector<VkQueueFamilyProperties> fams(fn);
    vkGetPhysicalDeviceQueueFamilyProperties(vkPhysicalDevice_, &fn, fams.data());
    for (std::uint32_t i = 0; i < fn; i++) {
        if (fams[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
#if defined(KWIK_RENDER_DRM)
            // surfaceless：无 surface 可查 present 支持，取首个图形队列
            queueFamilyIndex_ = i;
            return true;
#else
            VkBool32 present = VK_FALSE;
            VkResult supportResult = vkGetPhysicalDeviceSurfaceSupportKHR(vkPhysicalDevice_, i, vkSurface_, &present);
            if (supportResult != VK_SUCCESS) {
                Log::warn("pickPhysicalDevice: 队列族 {} surface support 查询失败 result={}", i,
                          static_cast<int>(supportResult));
                continue;
            }
            if (present) {
                queueFamilyIndex_ = i;
                return true;
            }
#endif
        }
    }
    Log::error("pickPhysicalDevice: 无满足 present 支持的图形队列（队列族数={}，设备={}）", fn, n);
    return false;
}
// ================================================================
// createLogicalDevice
// ================================================================
bool VulkanContext::createLogicalDevice() {
    float pri = 1.0f;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, queueFamilyIndex_, 1, &pri};
#if defined(KWIK_RENDER_DRM)
    // surfaceless：无 swapchain。导出 dma-buf 扫描输出所需的四条扩展缺一不可，
    // 缺任何一条直接失败（比建出不能上屏的链更好排查）。
    std::vector<const char *> exts;
    {
        std::uint32_t n = 0;
        VkResult enumRes = vkEnumerateDeviceExtensionProperties(vkPhysicalDevice_, nullptr, &n, nullptr);
        std::vector<VkExtensionProperties> props;
        if (enumRes == VK_SUCCESS && n > 0) {
            props.resize(n);
            enumRes = vkEnumerateDeviceExtensionProperties(vkPhysicalDevice_, nullptr, &n, props.data());
            if (enumRes != VK_SUCCESS) props.clear();
        }
        auto has = [&props](const char *name) {
            for (const auto &p : props)
                if (strcmp(p.extensionName, name) == 0) return true;
            return false;
        };
        const char *required[] = {
            VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME,
            VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,
            VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME,
            VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME,
        };
        for (const char *name : required) {
            if (!has(name)) {
                Log::error("DRM: 设备缺少扩展 {}（dma-buf 扫描输出不可用）", name);
                return false;
            }
            exts.push_back(name);
        }
        Log::info("DRM: dma-buf 扫描输出扩展就绪（external_memory_fd + dma_buf + drm_format_modifier）");
    }
#else
    std::vector<const char *> exts = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
#endif

    // ── 宿主内存导入（V1 推流批 3 零拷贝）：设备支持即启用；
    //    KWIK_VK_NO_HOST_IMPORT=1 强制关（回退 memcpy 路径，A/B 对比与兜底）。
    //    依赖 VK_KHR_external_memory（1.1 核心，实例 API 1.1 满足）──
    bool hostImport = false;
#if defined(__ANDROID__) || defined(__OHOS__)
    // Android/鸿蒙首版无 video（zero-copy host memory import 的唯一消费方），
    // 且 1.1 实例入口（Properties2/ExternalBufferProperties）系统库不静态
    // 导出需经 ProcAddr 解析——直接关闭，走普通上传路径
#else
    {
        const char *off = std::getenv("KWIK_VK_NO_HOST_IMPORT");
        std::uint32_t n = 0;
        VkResult enumRes = vkEnumerateDeviceExtensionProperties(vkPhysicalDevice_, nullptr, &n, nullptr);
        std::vector<VkExtensionProperties> props;
        if (enumRes == VK_SUCCESS && n > 0) {
            props.resize(n);
            enumRes = vkEnumerateDeviceExtensionProperties(vkPhysicalDevice_, nullptr, &n, props.data());
            if (enumRes != VK_SUCCESS) props.clear();
        }
        for (const auto &p : props)
            if (strcmp(p.extensionName, VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME) == 0) hostImport = true;
        if (off && off[0] == '1') hostImport = false;
        if (hostImport) {
            // 拷贝源缓冲（TRANSFER_SRC）须支持宿主分配句柄的导入——规范要求先查能力
            VkPhysicalDeviceExternalBufferInfo bi{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_BUFFER_INFO};
            bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            bi.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
            VkExternalBufferProperties ep{VK_STRUCTURE_TYPE_EXTERNAL_BUFFER_PROPERTIES};
            vkGetPhysicalDeviceExternalBufferProperties(vkPhysicalDevice_, &bi, &ep);
            if (!(ep.externalMemoryProperties.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT))
                hostImport = false;
        }
    }
#endif
    if (hostImport) exts.push_back(VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);

    // 启用 dualSrcBlend: LCD 子像素文字需要每通道独立混合因子
    VkPhysicalDeviceFeatures supported{};
    vkGetPhysicalDeviceFeatures(vkPhysicalDevice_, &supported);
    VkPhysicalDeviceFeatures enabled{};
    enabled.dualSrcBlend = supported.dualSrcBlend;

    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.queueCreateInfoCount = 1;
    di.pQueueCreateInfos = &qi;
    di.enabledExtensionCount = static_cast<std::uint32_t>(exts.size());
    di.ppEnabledExtensionNames = exts.data();
    di.pEnabledFeatures = &enabled;
    VkResult devResult = vkCreateDevice(vkPhysicalDevice_, &di, nullptr, &vkDevice_);
    if (devResult != VK_SUCCESS) {
        Log::error("createLogicalDevice: vkCreateDevice 失败 {}", static_cast<int>(devResult));
        return false;
    }
#if defined(KWIK_RENDER_DRM)
    drm_->getMemoryFd = reinterpret_cast<PFN_vkGetMemoryFdKHR>(
        vkGetDeviceProcAddr(vkDevice_, "vkGetMemoryFdKHR"));
    if (!drm_->getMemoryFd) {
        Log::error("DRM: 取 vkGetMemoryFdKHR 失败（loader/驱动不一致）");
        return false;
    }
#endif

#if !defined(__ANDROID__) && !defined(__OHOS__)
    if (hostImport) {
        getHostPointerProps_ = reinterpret_cast<PFN_vkGetMemoryHostPointerPropertiesEXT>(
            vkGetDeviceProcAddr(vkDevice_, "vkGetMemoryHostPointerPropertiesEXT"));
        VkPhysicalDeviceExternalMemoryHostPropertiesEXT hp{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        p2.pNext = &hp;
        vkGetPhysicalDeviceProperties2(vkPhysicalDevice_, &p2);
        hostImportAlignment_ = hp.minImportedHostPointerAlignment;
        if (!getHostPointerProps_ || hostImportAlignment_ == 0) getHostPointerProps_ = nullptr;
    }
#endif
    Log::info("[startup] host memory import (zero-copy video) = {}{}", getHostPointerProps_ ? "on" : "off",
              getHostPointerProps_ ? kwik::format(", align {}", hostImportAlignment_) : std::string());
    return true;
}
// ================================================================
// beginFrame — 获取 swapchain + 结转伤害账本 + 开主 pass（直渲当前 SC 图）
// 返回 FrameToken（drawable=U 物理域 / drawableLogical=U 逻辑域）或
// nullopt（swapchain 不可用）
// 增量绘制核心：U = 本帧伤害 ∪ 当前图陈旧区 H_i；带外像素 = 该图上次呈现
// 后未被动过的区域（内容没变过），旧像素即最新像素，不画即正确；带内用
// 本帧保留式清单重放覆盖，画出来即最新状态。U 必须"实际重绘"而非只框住：
// renderArea/scissor 用 U 物理域，回放剔除带用 U 逻辑域（FrameToken
// drawableLogical 供 render_thread 传给 replay）——只框不画会让陈旧区
// 永不修正（闪烁/残留根因）。三兜底升级全量：首用（layout UNDEFINED）/
// justRecreated / U 面积>65% 屏幕——判定对象从旧拷贝方案的"拷贝区域"
// 平移为"重放区域"。
// ================================================================
std::optional<FrameToken> VulkanContext::beginFrame(const Rect &frameDamagePhysical,
                                                    const Rect &frameDamageLogical) {
#if defined(KWIK_RENDER_DRM)
    // surfaceless：没有 acquire/out-of-date；图像环常驻，按帧槽轮转。
    // 帧槽与图像一一对应（3 槽 3 图），槽 fence 等待即该图 GPU 完成。
    if (!drm_ || drm_->images.empty()) return std::nullopt;
    if (drm_->images.size() != MAX_FRAMES_IN_FLIGHT) {
        Log::error("beginFrame: DRM 图像数({})与帧槽数({})不一致", drm_->images.size(), MAX_FRAMES_IN_FLIGHT);
        return std::nullopt;
    }
#else
    const int recoverW = static_cast<int>(swapchainExtent_.width);
    const int recoverH = static_cast<int>(swapchainExtent_.height);
    // ── ⓪'' 上一帧报告过 SURFACE_LOST（acquire/present）：必须销毁重建
    //    VkSurface + swapchain 链，否则旧 surface 永久失效、画面无法恢复 ──
    if (surfaceLostPending_) {
        surfaceLostPending_ = false;
        Log::info("beginFrame: surface lost pending -> recreate surface + swapchain");
        if (!rebindSurface(nativeHandle_, recoverW > 0 ? recoverW : 0, recoverH > 0 ? recoverH : 0)) {
            Log::error("beginFrame: surface recovery failed（下帧按缺失链继续重试）");
        }
        return std::nullopt;    // 重建后跳过本帧，下一帧使用新链
    }
    // ── ⓪' swapchain/surface 缺失（上次 resize/rebind 失败遗留）：先尝试
    //    重建——缺失态下每帧对 NULL 句柄 acquire 属非法调用（画面永久冻结
    //    且无法自愈）；仍不可用（最小化等）则跳帧，下帧再试 ──
    if (swapchain_ == VK_NULL_HANDLE) {
        if (vkSurface_ == VK_NULL_HANDLE) {
            Log::info("beginFrame: surface + swapchain missing -> try rebind");
            if (!rebindSurface(nativeHandle_, recoverW > 0 ? recoverW : 0, recoverH > 0 ? recoverH : 0))
                return std::nullopt;
        } else {
            Log::info("beginFrame: swapchain missing -> try recreate");
            if (!resize(0, 0)) return std::nullopt;
        }
    }
    // ── ⓪ 上一帧报告过 SUBOPTIMAL/OUT_OF_DATE：surface 与 swapchain 已不匹配 ──
    // 主动重建（resize 内部以 caps.currentExtent 为准，参数仅作日志），
    // 本帧跳过；重建置位 justRecreated_，下一帧强制全量重绘。
    if (suboptimalPending_) {
        suboptimalPending_ = false;
        Log::info("beginFrame: suboptimal/out-of-date pending -> recreate swapchain");
        resize(0, 0, true);    // 强制重建：链已过期，即使同尺寸也不能跳过
        return std::nullopt;
    }
#endif
    // ── ① 等待当前帧槽完成 ──
    VkResult fenceWait = vkWaitForFences(vkDevice_, 1, &inFlightFences_[frameIndex_], VK_TRUE, std::numeric_limits<std::uint64_t>::max());
    if (fenceWait != VK_SUCCESS) {
        Log::error("beginFrame: vkWaitForFences failed: {}", static_cast<int>(fenceWait),
                   kwik::source_location::current());
        return std::nullopt;
    }

#if defined(KWIK_RENDER_DRM)
    // ── ② DRM：图像环按帧槽轮转（present 内翻页完成才返回，复用安全）──
    currentImageIndex_ = frameIndex_ % static_cast<std::uint32_t>(drm_->images.size());
#else
    // ── ② 获取 swapchain 图像 ──
    VkResult r = vkAcquireNextImageKHR(vkDevice_, swapchain_, std::numeric_limits<std::uint64_t>::max(), imageAvailableSemaphores_[frameIndex_],
                                       VK_NULL_HANDLE, &currentImageIndex_);

    // ── swapchain out-of-date → 重建后跳过当前帧 ──
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        VkSurfaceCapabilitiesKHR caps{};
        VkResult capsRes = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vkPhysicalDevice_, vkSurface_, &caps);
        if (capsRes != VK_SUCCESS) {
            if (capsRes == VK_ERROR_SURFACE_LOST_KHR) {
                Log::error("beginFrame: OUT_OF_DATE 后查询 surface 能力报告 SURFACE_LOST -> schedule surface recovery",
                           kwik::source_location::current());
                surfaceLostPending_ = true;
            } else {
                Log::error("beginFrame: OUT_OF_DATE 后查询 surface 能力失败: {}", static_cast<int>(capsRes),
                           kwik::source_location::current());
            }
            return std::nullopt;
        }
        if (caps.currentExtent.width == 0 || caps.currentExtent.height == 0) {
            return std::nullopt;    // 窗口最小化/不可见
        }
        // Wayland 的 currentExtent 为 undefined（UINT32_MAX）：resize(0,0)
        // 在内部退回当前 extent / 事件值，不能把 UINT32_MAX 强转 int 传入
        const bool extentDefined = caps.currentExtent.width != std::numeric_limits<std::uint32_t>::max();
        Log::debug("beginFrame: swapchain out-of-date, {}x{} → {}x{}, recreating + skip frame", swapchainExtent_.width,
                   swapchainExtent_.height, extentDefined ? caps.currentExtent.width : swapchainExtent_.width,
                   extentDefined ? caps.currentExtent.height : swapchainExtent_.height, kwik::source_location::current());
        resize(extentDefined ? static_cast<int>(caps.currentExtent.width) : 0,
               extentDefined ? static_cast<int>(caps.currentExtent.height) : 0, true);
        // ── 已重建 swapchain，但当前帧命令仍按旧尺寸录制 → 跳过，下帧尺寸匹配 ──
        return std::nullopt;
    }

    if (r == VK_ERROR_SURFACE_LOST_KHR) {
        Log::error("beginFrame: VK_ERROR_SURFACE_LOST_KHR -> schedule surface recovery", kwik::source_location::current());
        surfaceLostPending_ = true;
        return std::nullopt;
    }
    // VK_SUBOPTIMAL_KHR 视为成功，不触发 resize
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
        Log::error("beginFrame: vkAcquireNextImageKHR failed: {}", static_cast<int>(r),
                   kwik::source_location::current());
        return std::nullopt;
    }

    // ── SUBOPTIMAL：图像本身可用（信号量已 signal，必须正常走完本帧消费它），──
    // ── 但 surface 与 swapchain 尺寸已不匹配，标记下一帧重建。              ──
    // ── 注意：不能像 OUT_OF_DATE 一样直接跳帧——跳帧会遗留已 signal 的     ──
    // ── imageAvailable 信号量，破坏后续 acquire/submit 同步。              ──
    if (r == VK_SUBOPTIMAL_KHR) {
        Log::info("beginFrame: acquire SUBOPTIMAL -> schedule recreate");
        suboptimalPending_ = true;
    }
#endif    // KWIK_RENDER_DRM

    // Log::info("beginFrame: acquired img={} slot={} result={}", currentImageIndex_, frameIndex_, (int)r);

    VkResult resetFenceResult = vkResetFences(vkDevice_, 1, &inFlightFences_[frameIndex_]);
    if (resetFenceResult != VK_SUCCESS) {
        Log::error("beginFrame: vkResetFences failed: {}", static_cast<int>(resetFenceResult),
                   kwik::source_location::current());
        return std::nullopt;
    }

    // ── ③ 开始录制 ──
    VkResult resetCbResult = vkResetCommandBuffer(commandBuffers_[frameIndex_], 0);
    if (resetCbResult != VK_SUCCESS) {
        Log::error("beginFrame: vkResetCommandBuffer failed: {}", static_cast<int>(resetCbResult),
                   kwik::source_location::current());
        return std::nullopt;
    }
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VkResult beginCbResult = vkBeginCommandBuffer(commandBuffers_[frameIndex_], &bi);
    if (beginCbResult != VK_SUCCESS) {
        Log::error("beginFrame: vkBeginCommandBuffer failed: {}", static_cast<int>(beginCbResult),
                   kwik::source_location::current());
        return std::nullopt;
    }

    // ── ③' 每帧显式清深度一次（depth=1；仅 enable3D 窗口）──
    // pass 用 LOAD 保留（液态玻璃中断/恢复不丢深度），清深改由帧首完成：
    // UNDEFINED→TRANSFER_DST（弃旧内容）→ clear → DEPTH_ATTACHMENT（= initialLayout）
    if (depthEnabled_) {
        VkCommandBuffer cbk = commandBuffers_[frameIndex_];
        VkImageSubresourceRange dsRange{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
        VkImageMemoryBarrier toClear{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toClear.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        toClear.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toClear.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        toClear.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toClear.image = canvasDepthImage_;
        toClear.subresourceRange = dsRange;
        toClear.srcQueueFamilyIndex = toClear.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vkCmdPipelineBarrier(cbk, VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &toClear);
        VkClearDepthStencilValue dsv{1.0f, 0};
        vkCmdClearDepthStencilImage(cbk, canvasDepthImage_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &dsv, 1, &dsRange);
        VkImageMemoryBarrier toAtt{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toAtt.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toAtt.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        toAtt.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toAtt.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        toAtt.image = canvasDepthImage_;
        toAtt.subresourceRange = dsRange;
        toAtt.srcQueueFamilyIndex = toAtt.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vkCmdPipelineBarrier(cbk, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &toAtt);
    }

    // ── ③'' 帧首预处理钩子（V1 推流）──
    // 此刻 fence 等待刚完成（③ 前）且命令缓冲已开始（③ 后）、主 pass 未开：
    // 录流纹理上传等 transfer 命令的唯一合法窗口。资源通道 drain 也移此
    // （VulkanBackend::prePassRecord），语义与原 beginFrame 内调用一致。
    if (prePassHook_) prePassHook_(commandBuffers_[frameIndex_]);

    // ── ④ 伤害账本结转 + 可画域计算（增量绘制核心，无持久画布）──
    // U 双域 = 本帧伤害 ∪ 当前图陈旧区 H_i（像素对齐取整）；三兜底升级全量。
    // 当前图账本不在此时清零——present 成功后才清（present 失败重试时 H_i
    // 未消费，重试帧 U 不缩水，幂等）；其余图并入本帧伤害（union 幂等）
    const bool firstUse = swapchainImageLayouts_[currentImageIndex_] == VK_IMAGE_LAYOUT_UNDEFINED;
    auto [U, ULogical] = resolveFrameDamage(frameDamagePhysical, frameDamageLogical);
    const double screenArea = static_cast<double>(swapchainExtent_.width) * swapchainExtent_.height;
    if (firstUse || justRecreated_ || (U.width * U.height) > screenArea * 0.65) {
        U = Rect{0.0f, 0.0f, static_cast<float>(swapchainExtent_.width), static_cast<float>(swapchainExtent_.height)};
        ULogical = U;    // 双域同步全量（逻辑域与清单 bounds 同系）
    }
    justRecreated_ = false;    // 兜底已消费（原 consumeJustRecreated 语义并入）

    // ── ④' 主图布局就位：tracked → COLOR_ATTACHMENT（与 pass initialLayout 对齐）──
    // 首用 UNDEFINED（内容弃用，全量兜底已覆盖）/ 上帧呈现后 PRESENT_SRC，均需
    // 显式转换；pass 结束 finalLayout 自动回 PRESENT_SRC（endFrame 记账）。
    // UNDEFINED 按规范要求 TOP_OF_PIPE 源阶段
    {
        VkImageMemoryBarrier toColor{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toColor.srcAccessMask = 0;
        toColor.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        toColor.oldLayout = swapchainImageLayouts_[currentImageIndex_];
        toColor.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        toColor.srcQueueFamilyIndex = toColor.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toColor.image = swapchainImages_[currentImageIndex_];
        toColor.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(commandBuffers_[frameIndex_], VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1, &toColor);
        swapchainImageLayouts_[currentImageIndex_] = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }

    // ── ⑤ 主 pass：直渲当前 SC image（framebuffer=当前图，renderArea=U）──
    // LOAD_OP_LOAD 保留带外历史像素（增量正确性根基）；renderArea 收口到 U
    // 免 tile GPU 全屏 on-tile load（renderArea 外 load/store 不触碰，规范保证）
    // 114：pass 变体随 enable3D（2D 窗口跑 plain，仅色附件）
    VkRenderPassBeginInfo rpInfo{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rpInfo.renderPass = depthEnabled_ ? renderPass_ : renderPassPlain_;
    rpInfo.framebuffer = scFramebuffers_[currentImageIndex_];
    rpInfo.renderArea = {{static_cast<std::int32_t>(U.x), static_cast<std::int32_t>(U.y)},
                         {static_cast<std::uint32_t>(U.width), static_cast<std::uint32_t>(U.height)}};
    VkClearValue cvs[2];
    cvs[0].color = {{0.96f, 0.96f, 0.96f, 1.0f}};    // LOAD_OP_LOAD 下不生效，占位防驱动告警
    cvs[1].depthStencil = {1.0f, 0};
    rpInfo.clearValueCount = depthEnabled_ ? 2 : 1;
    rpInfo.pClearValues = cvs;
    vkCmdBeginRenderPass(commandBuffers_[frameIndex_], &rpInfo, VK_SUBPASS_CONTENTS_INLINE);

    // ── ⑥ Viewport 全屏 / Scissor = U（回放绘制被硬件限制在可画域内）──
    VkViewport vp{0,    0,   static_cast<float>(swapchainExtent_.width), static_cast<float>(swapchainExtent_.height),
                  0.0f, 1.0f};
    vkCmdSetViewport(commandBuffers_[frameIndex_], 0, 1, &vp);
    VkRect2D sc{{static_cast<std::int32_t>(U.x), static_cast<std::int32_t>(U.y)},
                {static_cast<std::uint32_t>(U.width), static_cast<std::uint32_t>(U.height)}};
    vkCmdSetScissor(commandBuffers_[frameIndex_], 0, 1, &sc);

    return FrameToken{
        .commandBuffer = commandBuffers_[frameIndex_],
        .extent = swapchainExtent_,
        .vertexBuffer = vertexBuffer_,
        .indexBuffer = indexBuffer_,
        .drawable = U,
        .drawableLogical = ULogical,
    };
}
// ================================================================
// endFrame — 结束 render pass（finalLayout=PRESENT_SRC_KHR 自动达呈现布局）
// 无持久画布后不再有 canvas→SC 拷贝段：正常帧零手动 barrier、零拷贝带宽；
// 伤害账本已在 beginFrame 结转（resolveFrameDamage），present 直接提交
// ================================================================
void VulkanContext::endFrame() {
    vkCmdEndRenderPass(commandBuffers_[frameIndex_]);
    // pass finalLayout 已把颜色附件转到扫描输出终态——记账供下帧 beginFrame
    // 的布局就位 barrier（终态→COLOR）与首用判定（UNDEFINED）使用
    swapchainImageLayouts_[currentImageIndex_] = kScanoutLayout;
    // ── [测试专用] golden image begin ──
    // 布局往返（终态→TRANSFER_SRC→copy→终态）录在同帧命令缓冲尾部；
    // present 语义不变，未开启时零命令、零开销（DRM 无回读通路）
#if !defined(KWIK_RENDER_DRM)
    if (!capturePath_.empty()) recordCapture(commandBuffers_[frameIndex_]);
#endif
    // ── [测试专用] golden image end ──
    VkResult endCbResult = vkEndCommandBuffer(commandBuffers_[frameIndex_]);
    if (endCbResult != VK_SUCCESS) {
        Log::error("endFrame: vkEndCommandBuffer failed: {}", static_cast<int>(endCbResult));
    }
}

// ================================================================
// present — 提交 + 呈现，内含 out-of-date 自愈
// ================================================================
bool VulkanContext::present() {
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
#if defined(KWIK_RENDER_DRM)
    // surfaceless：无 acquire 信号量。帧槽 fence 即 GPU 完成信号；present
    // 等待该 fence 后才把 dma-buf 交给 KMS 扫描（写入可见性由 fence 保证）
    si.waitSemaphoreCount = 0;
    si.signalSemaphoreCount = 0;
#else
    VkPipelineStageFlags stages[] = {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT};
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &imageAvailableSemaphores_[frameIndex_];
    si.pWaitDstStageMask = stages;
    // present 等待信号量必须按被呈现的图像索引：该图完成呈现前它仍被
    // swapchain 占用，按帧槽复用会与上一轮同槽的 present 重叠（VUID 00067）
    VkSemaphore renderDone = renderFinishedSemaphores_[currentImageIndex_];
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &renderDone;
#endif
    si.commandBufferCount = 1;
    si.pCommandBuffers = &commandBuffers_[frameIndex_];

    VkResult submitResult = vkQueueSubmit(vkQueue_, 1, &si, inFlightFences_[frameIndex_]);
    if (submitResult != VK_SUCCESS) {
        Log::error("present: vkQueueSubmit failed: {}", static_cast<int>(submitResult),
                   kwik::source_location::current());
#if defined(KWIK_RENDER_DRM)
        // 无 acquire 信号量需回收：本帧 fence 已 reset 但无人 signal，
        // 后续轮回到该槽会永久阻塞——这里不轮转槽位，直接留给下一帧
        // 重新提交同一命令缓冲不可行（内容已失效），故显式空提交 signal。
        VkSubmitInfo recovery{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        if (vkQueueSubmit(vkQueue_, 1, &recovery, inFlightFences_[frameIndex_]) != VK_SUCCESS) {
            Log::error("present: DRM recovery submit failed", kwik::source_location::current());
        }
#else
        // 恢复槽位不变量：本帧 fence 已在 beginFrame reset、imageAvailable 已被
        // acquire signal——失败帧无提交者，轮转回本槽时 vkWaitForFences
        // (std::numeric_limits<std::uint64_t>::max()) 将永久阻塞；且已 signal 的信号量复用给下轮 acquire
        // 属未定义行为。空提交等掉信号量并 signal fence。
        VkSubmitInfo recovery{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        VkPipelineStageFlags recoveryStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        recovery.waitSemaphoreCount = 1;
        recovery.pWaitSemaphores = &imageAvailableSemaphores_[frameIndex_];
        recovery.pWaitDstStageMask = &recoveryStage;
        VkResult recoveryResult = vkQueueSubmit(vkQueue_, 1, &recovery, inFlightFences_[frameIndex_]);
        if (recoveryResult != VK_SUCCESS) {
            // 空提交也失败 = 设备级错误（LOST/OOM），fence 无法恢复，后续
            // 等待/提交将逐个显式失败——只记日志不吞错
            Log::error("present: recovery submit failed: {}", static_cast<int>(recoveryResult),
                       kwik::source_location::current());
        }
#endif
        frameIndex_ = (frameIndex_ + 1) % MAX_FRAMES_IN_FLIGHT;    // 保持槽位轮转
        return false;
    }

    bool ok = false;
#if defined(KWIK_RENDER_DRM)
    // 等 GPU 写完 → dma-buf 交 KMS 页翻转；PresentDmabuf 同步等翻转完成，
    // 返回时该图可安全复用（下一轮 acquire 语义由帧槽轮转承担）
    VkResult wait = vkWaitForFences(vkDevice_, 1, &inFlightFences_[frameIndex_], VK_TRUE,
                                    std::numeric_limits<std::uint64_t>::max());
    if (wait == VK_SUCCESS) {
        const DrmImpl::Image &img = drm_->images[currentImageIndex_];
        ok = drm_->window->PresentDmabuf(img.fd, img.stride, img.offset, img.modifier);
        if (!ok) Log::warn("present: DRM 页翻转失败（帧丢弃，img={}）", currentImageIndex_);
    } else {
        Log::error("present: vkWaitForFences failed: {}", static_cast<int>(wait));
    }
#else
    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &renderDone;
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain_;
    pi.pImageIndices = &currentImageIndex_;

    VkResult presentResult = vkQueuePresentKHR(vkQueue_, &pi);
    // Log::info("present: result={} img={} slot={}", (int)presentResult, currentImageIndex_, frameIndex_);
    if (presentResult == VK_SUBOPTIMAL_KHR) {
        // 帧已正常呈现但被拉伸：下一帧重建 swapchain
        suboptimalPending_ = true;
    } else if (presentResult == VK_ERROR_OUT_OF_DATE_KHR) {
        // present 侧 OUT_OF_DATE：swapchain 已过期，下一帧重建链并跳到新尺寸
        suboptimalPending_ = true;
        Log::warn("present: OUT_OF_DATE -> schedule swapchain recreate");
    } else if (presentResult == VK_ERROR_SURFACE_LOST_KHR) {
        // present 侧 SURFACE_LOST：必须销毁重建 VkSurface 而非仅 swapchain
        surfaceLostPending_ = true;
        Log::error("present: SURFACE_LOST -> schedule surface + swapchain recovery");
    } else if (presentResult != VK_SUCCESS) {
        Log::warn("present: failed result={} (frame not shown)", (int)presentResult);
    }

    // ── [测试专用] golden image begin ──
    // 等本帧命令（含回读 COPY）完成后再映射缓冲落盘。submit 失败时没有
    // 有效像素（recovery 是空提交），丢弃本次回读。
    if (captureRecorded_) {
        if (submitResult == VK_SUCCESS) {
            VkResult wait = vkWaitForFences(vkDevice_, 1, &inFlightFences_[frameIndex_], VK_TRUE,
                                            std::numeric_limits<std::uint64_t>::max());
            if (wait == VK_SUCCESS)
                writeCapture();
            else {
                Log::error("[capture] vkWaitForFences failed: {}", static_cast<int>(wait));
                captureRecorded_ = false;
            }
        } else {
            captureRecorded_ = false;
        }
    }
    // ── [测试专用] golden image end ──

    ok = presentResult == VK_SUCCESS || presentResult == VK_SUBOPTIMAL_KHR;
#endif
    frameIndex_ = (frameIndex_ + 1) % MAX_FRAMES_IN_FLIGHT;
    if (ok) {
        // 呈现成功：本图 U 区已上屏，陈旧账清零（物理+逻辑双域）。账本在此清
        // 而非 beginFrame——present 失败重试时 H_i 未消费，重试帧 U 不缩水
        // （幂等），丢帧后该图下次 acquire 仍会重放陈旧区自愈
        accumulatedDirtyRects_[currentImageIndex_] = {};
        accumulatedDamageLogical_[currentImageIndex_] = {};
    }
    return ok;
}

// ======================================================================
// [测试专用] golden image 回读 begin
//   仅 test/tools/golden.py 注入 KWIK_CAPTURE 时启用；生产路径零开销。
//   未开启（capturePath_ 为空）时 endFrame/present 均不进入本段。
// ======================================================================
void VulkanContext::recordCapture(VkCommandBuffer cb) {
    // 回读支持 RGBA8/BGRA8（按 swapchainFormat_ 转成 PPM RGB）；其他 8bit
    // 以外的 swapchain 格式（少见）直接关闭，避免写出通道错位的“假基线”。
    // 告警一次后清空路径。
    if (swapchainFormat_ != VK_FORMAT_R8G8B8A8_UNORM &&
        swapchainFormat_ != VK_FORMAT_B8G8R8A8_UNORM) {
        Log::error("[capture] 仅支持 R8G8B8A8_UNORM / B8G8R8A8_UNORM swapchain（当前 {}），已关闭回读",
                   static_cast<int>(swapchainFormat_));
        capturePath_.clear();
        return;
    }
    const VkDeviceSize need =
        static_cast<VkDeviceSize>(swapchainExtent_.width) * swapchainExtent_.height * 4;
    if (need == 0) return;
    if (captureBuffer_ == VK_NULL_HANDLE || captureBufferBytes_ < need) {
        destroyCaptureBuffer();
        if (!createBuffer(need, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                          captureBuffer_, captureBufferMemory_)) {
            Log::error("[capture] 回读缓冲分配失败（{} bytes），已关闭回读", static_cast<std::uint64_t>(need));
            capturePath_.clear();
            return;
        }
        captureBufferBytes_ = need;
    }

    // PRESENT_SRC → TRANSFER_SRC（copy 源合法布局；pass finalLayout 已到 PRESENT）
    VkImageMemoryBarrier toSrc{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toSrc.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toSrc.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    toSrc.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    toSrc.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    toSrc.srcQueueFamilyIndex = toSrc.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSrc.image = swapchainImages_[currentImageIndex_];
    toSrc.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0,
                         nullptr, 0, nullptr, 1, &toSrc);

    VkBufferImageCopy region{};
    region.bufferOffset = 0;
    region.bufferRowLength = 0;        // 紧凑行距 = extent.width
    region.bufferImageHeight = 0;
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageOffset = {0, 0, 0};
    region.imageExtent = {swapchainExtent_.width, swapchainExtent_.height, 1};
    vkCmdCopyImageToBuffer(cb, swapchainImages_[currentImageIndex_], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           captureBuffer_, 1, &region);

    // TRANSFER_SRC → PRESENT_SRC：present 要求呈现布局，且下帧 beginFrame
    // 的布局记账必须与实际一致
    VkImageMemoryBarrier toPresent{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toPresent.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    toPresent.dstAccessMask = 0;
    toPresent.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    toPresent.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    toPresent.srcQueueFamilyIndex = toPresent.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toPresent.image = swapchainImages_[currentImageIndex_];
    toPresent.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0,
                         nullptr, 1, &toPresent);
    swapchainImageLayouts_[currentImageIndex_] = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    captureRecorded_ = true;
}

bool VulkanContext::writeCapture() {
    captureRecorded_ = false;
    if (captureBuffer_ == VK_NULL_HANDLE || captureBufferBytes_ == 0 || capturePath_.empty()) return false;

    void *map = nullptr;
    if (vkMapMemory(vkDevice_, captureBufferMemory_, 0, captureBufferBytes_, 0, &map) != VK_SUCCESS) {
        Log::error("[capture] vkMapMemory failed（{} bytes）", static_cast<std::uint64_t>(captureBufferBytes_));
        return false;
    }

    const std::uint32_t w = swapchainExtent_.width, h = swapchainExtent_.height;
    std::ofstream out(capturePath_, std::ios::binary | std::ios::trunc);
    if (!out) {
        Log::error("[capture] 无法写入 {}", capturePath_);
        vkUnmapMemory(vkDevice_, captureBufferMemory_);
        return false;
    }
    out << "P6\n" << w << " " << h << "\n255\n";
    const auto *src = static_cast<const std::uint8_t *>(map);
    const bool bgra = swapchainFormat_ == VK_FORMAT_B8G8R8A8_UNORM;
    std::vector<std::uint8_t> row(static_cast<std::size_t>(w) * 3);
    for (std::uint32_t y = 0; y < h; ++y) {
        const std::uint8_t *p = src + static_cast<std::size_t>(y) * w * 4;
        for (std::uint32_t x = 0; x < w; ++x) {
            row[x * 3 + 0] = bgra ? p[x * 4 + 2] : p[x * 4 + 0];
            row[x * 3 + 1] = p[x * 4 + 1];
            row[x * 3 + 2] = bgra ? p[x * 4 + 0] : p[x * 4 + 2];
        }
        out.write(reinterpret_cast<const char *>(row.data()), static_cast<std::streamsize>(row.size()));
    }
    const bool ok = out.good();
    out.close();
    vkUnmapMemory(vkDevice_, captureBufferMemory_);
    if (!ok) {
        Log::error("[capture] 写文件失败 {}", capturePath_);
        return false;
    }
    Log::info("[capture] {} ({}x{})", capturePath_, w, h);
    return true;
}

void VulkanContext::destroyCaptureBuffer() {
    if (captureBuffer_ != VK_NULL_HANDLE) {
        vkDestroyBuffer(vkDevice_, captureBuffer_, nullptr);
        captureBuffer_ = VK_NULL_HANDLE;
    }
    if (captureBufferMemory_ != VK_NULL_HANDLE) {
        vkFreeMemory(vkDevice_, captureBufferMemory_, nullptr);
        captureBufferMemory_ = VK_NULL_HANDLE;
    }
    captureBufferBytes_ = 0;
    captureRecorded_ = false;
}
// ======================================================================
// [测试专用] golden image 回读 end
// ======================================================================

// ======================================================================
// 交换链
// ======================================================================
bool VulkanContext::createSwapchain(VkSwapchainKHR oldSwapchain) {
#if defined(KWIK_RENDER_DRM)
    (void)oldSwapchain;    // 无 swapchain：DRM 扫描输出图像环
    return createDrmImages();
#else
    VkSurfaceCapabilitiesKHR caps{};
    VkResult enumRes = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vkPhysicalDevice_, vkSurface_, &caps);
    if (enumRes != VK_SUCCESS) {
        if (enumRes == VK_ERROR_SURFACE_LOST_KHR) surfaceLostPending_ = true;
        Log::error("createSwapchain: 查询 surface 能力失败 {}", static_cast<int>(enumRes));
        return false;
    }
    std::uint32_t fmtCount = 0;
    enumRes = vkGetPhysicalDeviceSurfaceFormatsKHR(vkPhysicalDevice_, vkSurface_, &fmtCount, nullptr);
    if (enumRes != VK_SUCCESS || fmtCount == 0) {
        Log::error("createSwapchain: 查询 surface 格式数量失败 result={} count={}", static_cast<int>(enumRes),
                   fmtCount);
        return false;
    }
    std::vector<VkSurfaceFormatKHR> fmts(fmtCount);
    enumRes = vkGetPhysicalDeviceSurfaceFormatsKHR(vkPhysicalDevice_, vkSurface_, &fmtCount, fmts.data());
    if (enumRes != VK_SUCCESS) {
        Log::error("createSwapchain: 查询 surface 格式失败 {}", static_cast<int>(enumRes));
        return false;
    }
    // 使用 UNORM 而非 SRGB: SRGB 格式会导致硬件在线性空间混合, 使文字边缘偏软
    // UNORM + SRGB_NONLINEAR 色彩空间 = sRGB 空间混合, 与浏览器一致, 文字更清晰
    // 必须从 surface 实际支持的列表里选：Win32/Android 常见 RGBA8，Mesa X11 WSI
    // 只提供 B8G8R8A8_*；硬指定 RGBA8 会被驱动接受但呈现到 X11 时红蓝通道交换。
    swapchainFormat_ = VK_FORMAT_R8G8B8A8_UNORM;
    bool pickedFormat = false;
    for (auto &f : fmts) {
        if (f.format == VK_FORMAT_R8G8B8A8_UNORM) {
            swapchainFormat_ = f.format;
            pickedFormat = true;
            break;
        }
    }
    if (!pickedFormat) {
        for (auto &f : fmts) {
            if (f.format == VK_FORMAT_B8G8R8A8_UNORM) {
                swapchainFormat_ = f.format;
                pickedFormat = true;
                break;
            }
        }
    }
    if (!pickedFormat) {
        swapchainFormat_ = fmts[0].format;
    }
    std::uint32_t pmCount = 0;
    enumRes = vkGetPhysicalDeviceSurfacePresentModesKHR(vkPhysicalDevice_, vkSurface_, &pmCount, nullptr);
    if (enumRes != VK_SUCCESS || pmCount == 0) {
        Log::error("createSwapchain: 查询 present mode 数量失败 result={} count={}", static_cast<int>(enumRes), pmCount);
        return false;
    }
    std::vector<VkPresentModeKHR> pms(pmCount);
    enumRes = vkGetPhysicalDeviceSurfacePresentModesKHR(vkPhysicalDevice_, vkSurface_, &pmCount, pms.data());
    if (enumRes != VK_SUCCESS) {
        Log::error("createSwapchain: 查询 present mode 失败 {}", static_cast<int>(enumRes));
        return false;
    }
    VkPresentModeKHR pm = VK_PRESENT_MODE_FIFO_KHR;
    for (auto &m : pms) {
        if (m == VK_PRESENT_MODE_MAILBOX_KHR) {
            pm = m;
            break;
        }
    }
    if (caps.currentExtent.width != std::numeric_limits<std::uint32_t>::max()) {
        swapchainExtent_ = caps.currentExtent;
    } else {
        if (swapchainExtent_.width == 0 || swapchainExtent_.height == 0) {
            Log::error("createSwapchain: currentExtent undefined 且无有效目标尺寸，拒绝退化到 1×1");
            return false;
        }
        swapchainExtent_ = {
            std::clamp((std::uint32_t)swapchainExtent_.width, caps.minImageExtent.width, caps.maxImageExtent.width),
            std::clamp((std::uint32_t)swapchainExtent_.height, caps.minImageExtent.height, caps.maxImageExtent.height)};
    }
    if (swapchainExtent_.width == 0 || swapchainExtent_.height == 0) {
        Log::error("createSwapchain: 解析到 0×0 swapchain extent，放弃创建");
        return false;
    }

    std::uint32_t imgCount = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && imgCount > caps.maxImageCount) imgCount = caps.maxImageCount;
    if (imgCount < 3) imgCount = 3;

    // 诊断（ARM/PanVK 首帧排查）：协商结果落日志——失败时能直接看出是
    // 格式/模式/尺寸/用量哪一项不被驱动接受
    Log::info("createSwapchain: fmtCount={} pmCount={} fmt={} pm={} imgCount={} extent={}x{}",
              fmtCount, pmCount, static_cast<int>(swapchainFormat_), static_cast<int>(pm), imgCount,
              swapchainExtent_.width, swapchainExtent_.height);

    // ── 驱动兼容回退（ARM/PanVK 首帧实测）────────────────────────
    // PanVK 24.0（RK3566）对 MAILBOX / TRANSFER_SRC 组合返回
    // VK_ERROR_OUT_OF_HOST_MEMORY。按“语义优先 → 基本可用”逐档降级：
    // present mode → usage → format → 最小 imageCount；取首个成功档位并
    // 记录日志（换驱动时按日志核对降级到了哪一档）。
    VkFormat altFormat = VK_FORMAT_B8G8R8A8_UNORM;
    for (auto &f : fmts) {
        if (f.format == VK_FORMAT_B8G8R8A8_UNORM) {
            altFormat = f.format;
            break;
        }
    }
    constexpr VkImageUsageFlags kUsageCA = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    constexpr VkImageUsageFlags kUsageNoSrc = kUsageCA | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    // 玻璃捕获源=当前 SC 图（直渲 swapchain，无离屏画布）→ 首选带 TRANSFER_SRC
    constexpr VkImageUsageFlags kUsageFull =
        kUsageCA | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    struct SwapchainAttempt {
        VkPresentModeKHR presentMode;
        VkImageUsageFlags usage;
        VkFormat format;
        std::uint32_t imageCount;
        const char *tag;
    };
    const SwapchainAttempt attempts[] = {
        {pm, kUsageFull, swapchainFormat_, imgCount, "preferred"},
        {VK_PRESENT_MODE_FIFO_KHR, kUsageFull, swapchainFormat_, imgCount, "fifo"},
        {VK_PRESENT_MODE_FIFO_KHR, kUsageNoSrc, swapchainFormat_, imgCount, "fifo/no-src"},
        {VK_PRESENT_MODE_FIFO_KHR, kUsageFull, altFormat, imgCount, "fifo/bgra"},
        {VK_PRESENT_MODE_FIFO_KHR, kUsageCA, swapchainFormat_, caps.minImageCount, "minimal"},
    };
    VkResult scResult = VK_ERROR_UNKNOWN;
    for (const SwapchainAttempt &a : attempts) {
        VkSwapchainCreateInfoKHR sci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        sci.surface = vkSurface_;
        sci.minImageCount = a.imageCount;
        sci.imageFormat = a.format;
        sci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        sci.imageExtent = swapchainExtent_;
        sci.imageArrayLayers = 1;
        sci.imageUsage = a.usage;
        sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        sci.preTransform = caps.currentTransform;
        sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        sci.presentMode = a.presentMode;
        sci.clipped = VK_TRUE;
        sci.oldSwapchain = oldSwapchain;
        swapchain_ = VK_NULL_HANDLE;    // 失败不写 handle，逐档显式重置
        scResult = vkCreateSwapchainKHR(vkDevice_, &sci, nullptr, &swapchain_);
        if (scResult == VK_SUCCESS) {
            swapchainFormat_ = a.format;
            Log::info("createSwapchain: 采用档位 {}（fmt={} pm={} usage={:#x} images={}）", a.tag,
                      static_cast<int>(a.format), static_cast<int>(a.presentMode),
                      static_cast<std::uint32_t>(a.usage), a.imageCount);
            break;
        }
        Log::error("createSwapchain: 档位 {} 失败 {}（fmt={} pm={} usage={:#x} images={}）", a.tag,
                   static_cast<int>(scResult), static_cast<int>(a.format), static_cast<int>(a.presentMode),
                   static_cast<std::uint32_t>(a.usage), a.imageCount);
    }
    if (scResult != VK_SUCCESS) {
        Log::error("createSwapchain: 全部档位失败（extent={}x{}）", swapchainExtent_.width,
                   swapchainExtent_.height);
        return false;
    }
    std::uint32_t n = 0;
    VkResult imagesResult = vkGetSwapchainImagesKHR(vkDevice_, swapchain_, &n, nullptr);
    if (imagesResult != VK_SUCCESS || n == 0) {
        Log::error("createSwapchain: 查询 swapchain 图像数失败 result={} count={}", static_cast<int>(imagesResult), n);
        return false;
    }
    swapchainImages_.resize(n);
    accumulatedDirtyRects_.resize(n);
    accumulatedDamageLogical_.resize(n);
    swapchainImageLayouts_.resize(n, VK_IMAGE_LAYOUT_UNDEFINED);

    imagesResult = vkGetSwapchainImagesKHR(vkDevice_, swapchain_, &n, swapchainImages_.data());
    if (imagesResult != VK_SUCCESS) {
        Log::error("createSwapchain: 获取 swapchain 图像失败 {}", static_cast<int>(imagesResult));
        return false;
    }
    swapchainImages_.resize(n);
    accumulatedDirtyRects_.resize(n);
    accumulatedDamageLogical_.resize(n);
    swapchainImageLayouts_.resize(n, VK_IMAGE_LAYOUT_UNDEFINED);
    swapchainImageViews_.resize(n);
    for (std::uint32_t i = 0; i < n; i++) {
        VkImageViewCreateInfo iv{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        iv.image = swapchainImages_[i];
        iv.viewType = VK_IMAGE_VIEW_TYPE_2D;
        iv.format = swapchainFormat_;
        iv.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        iv.subresourceRange.levelCount = 1;
        iv.subresourceRange.layerCount = 1;
        VkResult ivResult = vkCreateImageView(vkDevice_, &iv, nullptr, &swapchainImageViews_[i]);
        if (ivResult != VK_SUCCESS) {
            Log::error("createSwapchain: vkCreateImageView 失败 {}（image {}/{} fmt={}）", static_cast<int>(ivResult),
                       i, n, static_cast<int>(swapchainFormat_));
            return false;
        }
    }
    return true;
#endif    // KWIK_RENDER_DRM
}

#if defined(KWIK_RENDER_DRM)
// ================================================================
// createDrmImages — DRM 扫描输出图像环（surfaceless 零拷贝）
//
// 3× B8G8R8A8_UNORM（内存序 B,G,R,A = DRM_FORMAT_ARGB8888）+ 显式
// DRM_FORMAT_MOD_LINEAR（=0）→ 外部 dma-buf 内存 → vkGetMemoryFdKHR
// 导出 fd/stride/offset，交给 PlatformWindowDRM 导入 FB 并页翻转。
// 图像同时作 COLOR_ATTACHMENT 与 TRANSFER_SRC（玻璃捕获源）。
// ================================================================
bool VulkanContext::createDrmImages() {
    DrmImpl &d = *drm_;
    // B8G8R8A8 与 KMS 的 XRGB8888 同字节序（平台侧忽略 alpha，UI 全不透明）
    swapchainFormat_ = VK_FORMAT_B8G8R8A8_UNORM;

    auto getFormatProps2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFormatProperties2>(
        vkGetInstanceProcAddr(vkInstance_, "vkGetPhysicalDeviceFormatProperties2"));
    if (!getFormatProps2)
        getFormatProps2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFormatProperties2>(
            vkGetInstanceProcAddr(vkInstance_, "vkGetPhysicalDeviceFormatProperties2KHR"));
    auto getImageProps2 = reinterpret_cast<PFN_vkGetPhysicalDeviceImageFormatProperties2>(
        vkGetInstanceProcAddr(vkInstance_, "vkGetPhysicalDeviceImageFormatProperties2"));
    if (!getImageProps2)
        getImageProps2 = reinterpret_cast<PFN_vkGetPhysicalDeviceImageFormatProperties2>(
            vkGetInstanceProcAddr(vkInstance_, "vkGetPhysicalDeviceImageFormatProperties2KHR"));
    if (!getFormatProps2 || !getImageProps2) {
        Log::error("DRM: 取 PhysicalDevice*Properties2 入口失败（实例未启用 properties2）");
        return false;
    }

    // ── 线性 modifier 能力 ──
    VkDrmFormatModifierPropertiesListEXT modList{VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT};
    VkFormatProperties2 fmtProps{VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2};
    fmtProps.pNext = &modList;
    getFormatProps2(vkPhysicalDevice_, swapchainFormat_, &fmtProps);
    std::vector<VkDrmFormatModifierPropertiesEXT> modProps(modList.drmFormatModifierCount);
    modList.pDrmFormatModifierProperties = modProps.data();
    getFormatProps2(vkPhysicalDevice_, swapchainFormat_, &fmtProps);
    bool linear = false;
    VkFormatFeatureFlags linearFeatures = 0;
    for (const auto &m : modProps) {
        if (m.drmFormatModifier == kDrmFormatModLinear) {
            linear = true;
            linearFeatures = m.drmFormatModifierTilingFeatures;
            break;
        }
    }
    if (!linear || !(linearFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT)) {
        Log::error("DRM: {} 不支持 linear modifier 颜色附件（mods={}）",
                   static_cast<int>(swapchainFormat_), modProps.size());
        return false;
    }

    // ── 外部 dma-buf 可导出能力 ──
    // 规范要求：tiling=DRM_FORMAT_MODIFIER_EXT 时 pNext 必须带
    // VkPhysicalDeviceImageDrmFormatModifierInfoEXT（缺了 PanVK 会空指针崩溃）
    const VkImageUsageFlags usage =
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VkPhysicalDeviceImageDrmFormatModifierInfoEXT modQuery{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT};
    modQuery.drmFormatModifier = kDrmFormatModLinear;
    modQuery.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkPhysicalDeviceExternalImageFormatInfo extInfo{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO};
    extInfo.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
    extInfo.pNext = &modQuery;
    VkExternalImageFormatProperties extProps{VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
    VkPhysicalDeviceImageFormatInfo2 fi{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2};
    fi.format = swapchainFormat_;
    fi.type = VK_IMAGE_TYPE_2D;
    fi.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
    fi.usage = usage;
    fi.pNext = &extInfo;
    VkImageFormatProperties2 ifp{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2};
    ifp.pNext = &extProps;
    VkResult propsResult = getImageProps2(vkPhysicalDevice_, &fi, &ifp);
    if (propsResult != VK_SUCCESS) {
        Log::error("DRM: 格式/用途组合查询失败 {}", static_cast<int>(propsResult));
        return false;
    }
    const auto extFeatures = extProps.externalMemoryProperties.externalMemoryFeatures;
    if (!(extFeatures & VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT)) {
        Log::error("DRM: dma-buf 不可导出（externalMemoryFeatures={:#x}）",
                   static_cast<std::uint32_t>(extFeatures));
        return false;
    }
    Log::info("DRM: linear modifier 可导出（features={:#x}, maxExtent={}x{}）",
              static_cast<std::uint32_t>(linearFeatures), ifp.imageFormatProperties.maxExtent.width,
              ifp.imageFormatProperties.maxExtent.height);

    // ── 建 3 张可扫描图 + 导出 fd ──
    const std::uint32_t count = MAX_FRAMES_IN_FLIGHT;
    d.images.clear();
    d.images.reserve(count);
    swapchainImages_.clear();
    swapchainImages_.reserve(count);
    swapchainImageViews_.clear();
    swapchainImageViews_.reserve(count);

    for (std::uint32_t i = 0; i < count; ++i) {
        DrmImpl::Image img;
        std::uint64_t modifier = kDrmFormatModLinear;

        VkImageDrmFormatModifierListCreateInfoEXT modCI{
            VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_LIST_CREATE_INFO_EXT};
        modCI.drmFormatModifierCount = 1;
        modCI.pDrmFormatModifiers = &modifier;
        VkExternalMemoryImageCreateInfo extCI{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
        extCI.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
        extCI.pNext = &modCI;

        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.pNext = &extCI;
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.format = swapchainFormat_;
        ci.extent = {swapchainExtent_.width, swapchainExtent_.height, 1};
        ci.mipLevels = 1;
        ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
        ci.usage = usage;
        ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VkResult r = vkCreateImage(vkDevice_, &ci, nullptr, &img.image);
        if (r != VK_SUCCESS) {
            Log::error("DRM: vkCreateImage[{}] 失败 {}", i, static_cast<int>(r));
            cleanupSwapchain();
            return false;
        }

        VkMemoryRequirements mr{};
        vkGetImageMemoryRequirements(vkDevice_, img.image, &mr);
        // findMemoryType 无匹配时回退 0 并告警（驱动差异由内存类型日志暴露）
        const std::uint32_t memType = findMemoryType(vkPhysicalDevice_, mr.memoryTypeBits,
                                                     VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

        // 外部内存导出按规范走专用分配（PanVK 的 dma-buf 导出要求 dedicated）
        VkMemoryDedicatedAllocateInfo ded{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
        ded.image = img.image;
        VkExportMemoryAllocateInfo exp{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO};
        exp.pNext = &ded;
        exp.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.pNext = &exp;
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = memType;
        r = vkAllocateMemory(vkDevice_, &ai, nullptr, &img.memory);
        if (r != VK_SUCCESS) {
            Log::error("DRM: vkAllocateMemory[{}] 失败 {}（type={} size={}）", i, static_cast<int>(r),
                       memType, mr.size);
            cleanupSwapchain();
            return false;
        }
        r = vkBindImageMemory(vkDevice_, img.image, img.memory, 0);
        if (r != VK_SUCCESS) {
            Log::error("DRM: vkBindImageMemory[{}] 失败 {}", i, static_cast<int>(r));
            cleanupSwapchain();
            return false;
        }

        // 线性图可取真实行跨距/偏移（modifier 非 LINEAR 时规范未定义）
        VkImageSubresource sub{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0};
        VkSubresourceLayout layout{};
        vkGetImageSubresourceLayout(vkDevice_, img.image, &sub, &layout);
        img.stride = static_cast<std::uint32_t>(layout.rowPitch);
        img.offset = static_cast<std::uint32_t>(layout.offset);
        img.modifier = kDrmFormatModLinear;
        if (img.stride == 0) img.stride = swapchainExtent_.width * 4;    // 兜底

        VkMemoryGetFdInfoKHR gf{VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR};
        gf.memory = img.memory;
        gf.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
        r = d.getMemoryFd(vkDevice_, &gf, &img.fd);
        if (r != VK_SUCCESS || img.fd < 0) {
            Log::error("DRM: vkGetMemoryFdKHR[{}] 失败 {}", i, static_cast<int>(r));
            img.fd = -1;
            cleanupSwapchain();
            return false;
        }

        VkImageViewCreateInfo iv{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        iv.image = img.image;
        iv.viewType = VK_IMAGE_VIEW_TYPE_2D;
        iv.format = swapchainFormat_;
        iv.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        r = vkCreateImageView(vkDevice_, &iv, nullptr, &img.view);
        if (r != VK_SUCCESS) {
            Log::error("DRM: vkCreateImageView[{}] 失败 {}", i, static_cast<int>(r));
            cleanupSwapchain();
            return false;
        }

        Log::info("DRM: scanout image[{}] fd={} stride={} offset={} modifier={:#x}", i, img.fd,
                  img.stride, img.offset, img.modifier);
        swapchainImages_.push_back(img.image);
        swapchainImageViews_.push_back(img.view);
        d.images.push_back(img);
    }

    accumulatedDirtyRects_.assign(count, {});
    accumulatedDamageLogical_.assign(count, {});
    swapchainImageLayouts_.assign(count, VK_IMAGE_LAYOUT_UNDEFINED);
    Log::info("DRM: 扫描输出环就绪 {}x{} ×{}（linear dmabuf，零拷贝）",
              swapchainExtent_.width, swapchainExtent_.height, count);
    return true;
}
#endif    // KWIK_RENDER_DRM

void VulkanContext::cleanupSwapchain() {
#if defined(KWIK_RENDER_DRM)
    for (auto &img : drm_->images) {
        if (img.view) vkDestroyImageView(vkDevice_, img.view, nullptr);
        if (img.image) vkDestroyImage(vkDevice_, img.image, nullptr);
        if (img.memory) vkFreeMemory(vkDevice_, img.memory, nullptr);
        if (img.fd >= 0) ::close(img.fd);
    }
    drm_->images.clear();
    swapchainImages_.clear();
    swapchainImageViews_.clear();
    accumulatedDirtyRects_.clear();
    accumulatedDamageLogical_.clear();
    swapchainImageLayouts_.clear();
    return;
#endif
    for (auto &iv : swapchainImageViews_)
        if (iv) vkDestroyImageView(vkDevice_, iv, nullptr);
    swapchainImageViews_.clear();
    if (swapchain_ != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(vkDevice_, swapchain_, nullptr);
        swapchain_ = VK_NULL_HANDLE;
    }
    swapchainImages_.clear();

    accumulatedDirtyRects_.clear();
    accumulatedDamageLogical_.clear();
    swapchainImageLayouts_.clear();
}
// ================================================================
// RenderPass — 主 pass 双变体（114 depth 惰性）：
//   renderPass_      = color + depth（D16_UNORM, 1x, LOAD；0.2.10 SDF 裁剪
//                      后无 stencil——D24S8 全屏附件退役为 D16 纯 depth，
//                      仅 mesh 3D 消费）
//   renderPassPlain_ = 仅 color（无 depth 引用——subpass 引用 depth 时
//                      framebuffer 必须在场，惰性激活前 framebuffer 只有
//                      色附件，故 depth 变体须独立 pass；两变体互不兼容，
//                      管线按各自变体创建）
// 主色附件 = SC image（1x, LOAD_OP_LOAD, finalLayout=PRESENT_SRC）直渲
// swapchain，pass 结束自动达 present 布局；LOAD_OP_LOAD 保留带外历史像素。
// Depth 用 LOAD + ATTACHMENT initialLayout：液态玻璃帧中途中断/恢复主 pass
// 时深度内容不丢；每帧开头由 beginFrame 显式清一次 depth=1。
// ================================================================
bool VulkanContext::createRenderPass() {
    VkAttachmentDescription colorAtt{};
    colorAtt.format = swapchainFormat_;
    colorAtt.samples = VK_SAMPLE_COUNT_1_BIT;
    colorAtt.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    colorAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAtt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAtt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAtt.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    // pass 结束直达扫描输出终态：普通后端 = PRESENT_SRC_KHR（swapchain 呈现）；
    // DRM = COLOR_ATTACHMENT_OPTIMAL（外部 dma-buf 图，KMS 直接扫描）
    colorAtt.finalLayout = kScanoutLayout;

    VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};

    // ── depth 格式探测前移至此（114：depth 图惰性建，但 depth 变体 pass 在
    //    init 即创建——格式必须先定，createDepthImage 沿用不再探测）──
    //    D16 → D32 → D24S8（首个支持 depth attachment 用途者）
    const VkFormat candidates[] = {VK_FORMAT_D16_UNORM, VK_FORMAT_D32_SFLOAT, VK_FORMAT_D24_UNORM_S8_UINT};
    depthFormat_ = VK_FORMAT_D16_UNORM;
    for (auto fmt : candidates) {
        VkImageFormatProperties p{};
        if (vkGetPhysicalDeviceImageFormatProperties(vkPhysicalDevice_, fmt, VK_IMAGE_TYPE_2D,
                                                     VK_IMAGE_TILING_OPTIMAL,
                                                     VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, 0, &p) == VK_SUCCESS) {
            depthFormat_ = fmt;
            break;
        }
    }

    // ── plain 变体（仅 color，激活前主 pass）──
    VkSubpassDescription plainSubpass{};
    plainSubpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    plainSubpass.colorAttachmentCount = 1;
    plainSubpass.pColorAttachments = &colorRef;
    VkRenderPassCreateInfo plainInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    plainInfo.attachmentCount = 1;
    plainInfo.pAttachments = &colorAtt;
    plainInfo.subpassCount = 1;
    plainInfo.pSubpasses = &plainSubpass;
    if (vkCreateRenderPass(vkDevice_, &plainInfo, nullptr, &renderPassPlain_) != VK_SUCCESS) return false;

    // ── depth 变体（color + depth，mesh 3D 用）──
    VkAttachmentDescription depthAtt{};
    depthAtt.format = depthFormat_;
    depthAtt.samples = VK_SAMPLE_COUNT_1_BIT;
    depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depthAtt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depthAtt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAtt.initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    depthAtt.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkAttachmentReference depthRef{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &colorRef;
    subpass.pDepthStencilAttachment = &depthRef;

    VkAttachmentDescription atts[] = {colorAtt, depthAtt};
    VkRenderPassCreateInfo rpInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rpInfo.attachmentCount = 2;
    rpInfo.pAttachments = atts;
    rpInfo.subpassCount = 1;
    rpInfo.pSubpasses = &subpass;
    return vkCreateRenderPass(vkDevice_, &rpInfo, nullptr, &renderPass_) == VK_SUCCESS;
}
// ================================================================
// createScFramebuffers — 每张 SC image 一个 framebuffer（直渲 swapchain，
// 无持久画布）；颜色附件各绑各的 view。114 depth 惰性：depthActive_ 时
// 绑 depth pass + 共享单份 depth view（帧首显式清一次，跨帧不承载内容），
// 否则绑 plain 变体、仅色附件。随 swapchain 生命周期重建。
// ================================================================
bool VulkanContext::createScFramebuffers() {
    const bool withDepth = depthEnabled_;
    scFramebuffers_.resize(swapchainImageViews_.size());
    for (std::size_t i = 0; i < swapchainImageViews_.size(); i++) {
        VkImageView plainAtts[] = {swapchainImageViews_[i]};
        VkImageView depthAtts[] = {swapchainImageViews_[i], canvasDepthView_};
        VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fb.renderPass = withDepth ? renderPass_ : renderPassPlain_;
        fb.attachmentCount = withDepth ? 2 : 1;
        fb.pAttachments = withDepth ? depthAtts : plainAtts;
        fb.width = swapchainExtent_.width;
        fb.height = swapchainExtent_.height;
        fb.layers = 1;
        if (vkCreateFramebuffer(vkDevice_, &fb, nullptr, &scFramebuffers_[i]) != VK_SUCCESS) {
            // 失败即清全部已建项，防半成品残留（resize 进入"无链"恢复态重试）
            for (std::size_t j = 0; j <= i; j++) {
                if (scFramebuffers_[j]) vkDestroyFramebuffer(vkDevice_, scFramebuffers_[j], nullptr);
            }
            scFramebuffers_.clear();
            return false;
        }
    }
    return true;
}
// ================================================================
// 顶点 / 索引缓冲
// ================================================================
bool VulkanContext::createVertexBuffer() {
    VkDeviceSize vbSize = sizeof(kQuadVertices);
    VkDeviceSize ibSize = sizeof(kQuadIndices);
    VkBuffer stagingVB, stagingIB;
    VkDeviceMemory stagingVBMem, stagingIBMem;
    if (!createBuffer(vbSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stagingVB,
                      stagingVBMem))
        return false;
    if (!createBuffer(ibSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stagingIB,
                      stagingIBMem)) {
        vkDestroyBuffer(vkDevice_, stagingVB, nullptr);
        vkFreeMemory(vkDevice_, stagingVBMem, nullptr);
        return false;
    }
    void *data = nullptr;
    // map 失败时 data 指针无效，继续 memcpy 即野指针写——释放 staging 按 init 失败收场
    if (vkMapMemory(vkDevice_, stagingVBMem, 0, vbSize, 0, &data) != VK_SUCCESS) {
        Log::error("createVertexBuffer: vkMapMemory (vertex staging) failed", kwik::source_location::current());
        vkDestroyBuffer(vkDevice_, stagingVB, nullptr);
        vkFreeMemory(vkDevice_, stagingVBMem, nullptr);
        vkDestroyBuffer(vkDevice_, stagingIB, nullptr);
        vkFreeMemory(vkDevice_, stagingIBMem, nullptr);
        return false;
    }
    memcpy(data, kQuadVertices, vbSize);
    vkUnmapMemory(vkDevice_, stagingVBMem);
    if (vkMapMemory(vkDevice_, stagingIBMem, 0, ibSize, 0, &data) != VK_SUCCESS) {
        Log::error("createVertexBuffer: vkMapMemory (index staging) failed", kwik::source_location::current());
        vkDestroyBuffer(vkDevice_, stagingVB, nullptr);
        vkFreeMemory(vkDevice_, stagingVBMem, nullptr);
        vkDestroyBuffer(vkDevice_, stagingIB, nullptr);
        vkFreeMemory(vkDevice_, stagingIBMem, nullptr);
        return false;
    }
    memcpy(data, kQuadIndices, ibSize);
    vkUnmapMemory(vkDevice_, stagingIBMem);
    auto cleanupStaging = [&] {
        vkDestroyBuffer(vkDevice_, stagingVB, nullptr);
        vkFreeMemory(vkDevice_, stagingVBMem, nullptr);
        vkDestroyBuffer(vkDevice_, stagingIB, nullptr);
        vkFreeMemory(vkDevice_, stagingIBMem, nullptr);
    };
    auto cleanupAll = [&] {
        if (vertexBuffer_ != VK_NULL_HANDLE) vkDestroyBuffer(vkDevice_, vertexBuffer_, nullptr);
        if (vertexBufferMemory_ != VK_NULL_HANDLE) vkFreeMemory(vkDevice_, vertexBufferMemory_, nullptr);
        if (indexBuffer_ != VK_NULL_HANDLE) vkDestroyBuffer(vkDevice_, indexBuffer_, nullptr);
        if (indexBufferMemory_ != VK_NULL_HANDLE) vkFreeMemory(vkDevice_, indexBufferMemory_, nullptr);
        vertexBuffer_ = indexBuffer_ = VK_NULL_HANDLE;
        vertexBufferMemory_ = indexBufferMemory_ = VK_NULL_HANDLE;
        cleanupStaging();
    };
    if (!createBuffer(vbSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, vertexBuffer_, vertexBufferMemory_)
        || !createBuffer(ibSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                         VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, indexBuffer_, indexBufferMemory_)) {
        cleanupAll();
        return false;
    }
    // 拷贝失败 = 顶点/索引内容未初始化，绘制输出未定义；按 init 失败收场
    if (!copyBuffer(stagingVB, vertexBuffer_, vbSize) || !copyBuffer(stagingIB, indexBuffer_, ibSize)) {
        Log::error("createVertexBuffer: copyBuffer failed");
        cleanupAll();
        return false;
    }
    cleanupStaging();    // 只释放 staging；device-local 缓冲保留
    return true;
}
// ================================================================
// createCommandBuffers — 按 MAX_FRAMES_IN_FLIGHT 创建
// ================================================================
bool VulkanContext::createCommandBuffers() {
    if (commandPool_ != VK_NULL_HANDLE) {
        vkDestroyCommandPool(vkDevice_, commandPool_, nullptr);
        commandPool_ = VK_NULL_HANDLE;
    }
    VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    cp.queueFamilyIndex = queueFamilyIndex_;
    cp.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    if (vkCreateCommandPool(vkDevice_, &cp, nullptr, &commandPool_) != VK_SUCCESS) return false;
    commandBuffers_.resize(MAX_FRAMES_IN_FLIGHT);
    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = commandPool_;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = MAX_FRAMES_IN_FLIGHT;
    return vkAllocateCommandBuffers(vkDevice_, &ai, commandBuffers_.data()) == VK_SUCCESS;
}
// ================================================================
// createSyncObjects — 图像可用/围栏按飞行槽，renderFinished 按 SC 图像
// ================================================================
bool VulkanContext::createSyncObjects() {
    imageAvailableSemaphores_.resize(MAX_FRAMES_IN_FLIGHT);
    inFlightFences_.resize(MAX_FRAMES_IN_FLIGHT);
    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
    for (std::uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        if (vkCreateSemaphore(vkDevice_, &si, nullptr, &imageAvailableSemaphores_[i]) != VK_SUCCESS) return false;
        if (vkCreateFence(vkDevice_, &fi, nullptr, &inFlightFences_[i]) != VK_SUCCESS) return false;
    }
    return createRenderFinishedSemaphores();
}

bool VulkanContext::createRenderFinishedSemaphores() {
    // 旧链的 present 信号量全部回收（调用方保证 vkDeviceWaitIdle 或尚无在飞帧）
    for (auto &s : renderFinishedSemaphores_)
        if (s != VK_NULL_HANDLE) vkDestroySemaphore(vkDevice_, s, nullptr);
    renderFinishedSemaphores_.clear();
    if (swapchainImages_.empty()) return false;
    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    renderFinishedSemaphores_.resize(swapchainImages_.size(), VK_NULL_HANDLE);
    for (auto &s : renderFinishedSemaphores_) {
        VkResult r = vkCreateSemaphore(vkDevice_, &si, nullptr, &s);
        if (r != VK_SUCCESS) {
            Log::error("createRenderFinishedSemaphores: vkCreateSemaphore 失败 {}", static_cast<int>(r));
            for (auto &created : renderFinishedSemaphores_)
                if (created != VK_NULL_HANDLE) vkDestroySemaphore(vkDevice_, created, nullptr);
            renderFinishedSemaphores_.clear();
            return false;
        }
    }
    return true;
}
// ================================================================
// 工具函数（VulkanContext 成员 + 静态）
// ================================================================
std::uint32_t VulkanContext::findMemoryType(VkPhysicalDevice physDevice, std::uint32_t typeFilter, VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(physDevice, &mp);
    for (std::uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((typeFilter & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props) return i;
    // 无匹配时保留历史回退 0（typeFilter 位有效则 0 通常是合法类型）；告警
    // 便于定位“分配成功但属性不符/后续绑定失败”的驱动差异
    Log::warn("findMemoryType: 无匹配内存类型（typeFilter=0x{:x}, props=0x{:x}），回退 0", typeFilter, props);
    return 0;
}
bool VulkanContext::createBuffer(VkDevice device, VkPhysicalDevice physDevice, VkDeviceSize size,
                                 VkBufferUsageFlags usage, VkMemoryPropertyFlags props, VkBuffer &buffer,
                                 VkDeviceMemory &memory) {
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, size, usage, VK_SHARING_MODE_EXCLUSIVE};
    if (vkCreateBuffer(device, &bi, nullptr, &buffer) != VK_SUCCESS) {
        Log::error("createBuffer: vkCreateBuffer failed ({} bytes)", static_cast<std::uint64_t>(size));
        return false;
    }
    VkMemoryRequirements mr;
    vkGetBufferMemoryRequirements(device, buffer, &mr);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, mr.size,
                            findMemoryType(physDevice, mr.memoryTypeBits, props)};
    if (vkAllocateMemory(device, &ai, nullptr, &memory) != VK_SUCCESS) {
        Log::error("createBuffer: vkAllocateMemory failed ({} bytes)", static_cast<std::uint64_t>(mr.size));
        vkDestroyBuffer(device, buffer, nullptr);
        buffer = VK_NULL_HANDLE;
        return false;
    }
    // 绑定失败时缓冲无后备内存，后续上传/绘制操作非法句柄——回收后按失败收场
    if (vkBindBufferMemory(device, buffer, memory, 0) != VK_SUCCESS) {
        Log::error("createBuffer: vkBindBufferMemory failed");
        vkDestroyBuffer(device, buffer, nullptr);
        vkFreeMemory(device, memory, nullptr);
        buffer = VK_NULL_HANDLE;
        memory = VK_NULL_HANDLE;
        return false;
    }
    return true;
}
bool VulkanContext::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props,
                                 VkBuffer &buffer, VkDeviceMemory &memory) {
    return createBuffer(vkDevice_, vkPhysicalDevice_, size, usage, props, buffer, memory);
}
bool VulkanContext::copyBuffer(VkBuffer src, VkBuffer dst, VkDeviceSize size) {
    return runOneOff(vkDevice_, commandPool_, vkQueue_, [&](VkCommandBuffer cmd) {
        VkBufferCopy region{0, 0, size};
        vkCmdCopyBuffer(cmd, src, dst, 1, &region);
    });
}
// ================================================================
// runOneOff — 一次性命令缓冲骨架（§四收口）：
// alloc→begin→record→end→submit→wait→free。调用方只写录制体。
// ================================================================
bool VulkanContext::runOneOff(VkDevice device, VkCommandPool pool, VkQueue queue,
                              const std::function<void(VkCommandBuffer)> &record) {
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool,
                                   VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    VkCommandBuffer cmd;
    if (vkAllocateCommandBuffers(device, &ai, &cmd) != VK_SUCCESS) {
        Log::error("runOneOff: vkAllocateCommandBuffers failed");
        return false;
    }
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, 0, nullptr};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(cmd, &bi) != VK_SUCCESS) {
        Log::error("runOneOff: vkBeginCommandBuffer failed");
        vkFreeCommandBuffers(device, pool, 1, &cmd);
        return false;
    }
    record(cmd);
    if (vkEndCommandBuffer(cmd) != VK_SUCCESS) {
        Log::error("runOneOff: vkEndCommandBuffer failed");
        vkFreeCommandBuffers(device, pool, 1, &cmd);
        return false;
    }
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    if (vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE) != VK_SUCCESS) {
        // 未提交成功 = 命令未执行，可安全释放
        Log::error("runOneOff: vkQueueSubmit failed");
        vkFreeCommandBuffers(device, pool, 1, &cmd);
        return false;
    }
    if (vkQueueWaitIdle(queue) != VK_SUCCESS) {
        // 设备级错误：命令缓冲可能仍在飞（或设备已丢），不释放，随命令池回收
        Log::error("runOneOff: vkQueueWaitIdle failed");
        return false;
    }
    vkFreeCommandBuffers(device, pool, 1, &cmd);
    return true;
}
VkShaderModule VulkanContext::createShaderModule(VkDevice device, const std::uint8_t *spv, std::size_t size) {
    VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, size,
                                reinterpret_cast<const std::uint32_t *>(spv)};
    VkShaderModule mod = VK_NULL_HANDLE;
    if (vkCreateShaderModule(device, &ci, nullptr, &mod) != VK_SUCCESS) {
        Log::error("createShaderModule: vkCreateShaderModule failed ({} bytes)", static_cast<std::uint64_t>(size));
        return VK_NULL_HANDLE;
    }
    return mod;
}
// ================================================================
// createDepthImage — Depth 附件（1x，单份，不随 swapchain 轮转）
// 114 depth 惰性：由 activateDepth（首次含 mesh 帧）调用，非 3D 窗口恒不建。
// 0.2.10 SDF 裁剪后无 stencil：D24S8 全屏附件退役为 D16_UNORM 纯 depth
// （4B→2B/px，1920×1200 省 4.6M），仅 mesh 3D 消费。无持久颜色画布：
// 主色即各 SC image（直渲 swapchain）。帧首每帧显式清一次（跨帧不承载
// 内容），玻璃中断/恢复靠 pass LOAD 保留帧内值。
// 格式探测已前移至 createRenderPass（depth 变体 pass 在 init 即建），此处
// 沿用 depthFormat_。
// ================================================================
bool VulkanContext::createDepthImage() {
    VkExtent2D ext = swapchainExtent_;

    // ── Depth 附件（1x，单份）──
    // TRANSFER_DST：beginFrame 帧首显式清需要（pass 内 LOAD 保留，
    // 液态玻璃中断/恢复主 pass 时深度不丢）
    VkImageCreateInfo sImg{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    sImg.imageType = VK_IMAGE_TYPE_2D;
    sImg.format = depthFormat_;
    sImg.extent = {ext.width, ext.height, 1};
    sImg.mipLevels = 1;
    sImg.arrayLayers = 1;
    sImg.samples = VK_SAMPLE_COUNT_1_BIT;
    sImg.tiling = VK_IMAGE_TILING_OPTIMAL;
    sImg.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    sImg.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    auto cleanupDepth = [this] {
        // 复用画布清理：depth view/image/memory 与 SC 帧缓冲（此阶段尚未建）
        destroyCanvas();
    };
    if (vkCreateImage(vkDevice_, &sImg, nullptr, &canvasDepthImage_) != VK_SUCCESS) {
        Log::error("createDepthImage: vkCreateImage failed");
        return false;
    }
    VkMemoryRequirements smr;
    vkGetImageMemoryRequirements(vkDevice_, canvasDepthImage_, &smr);
    VkMemoryAllocateInfo sAlloc{
        VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, smr.size,
        findMemoryType(vkPhysicalDevice_, smr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
    if (vkAllocateMemory(vkDevice_, &sAlloc, nullptr, &canvasDepthMemory_) != VK_SUCCESS) {
        Log::error("createDepthImage: vkAllocateMemory failed ({} bytes)", static_cast<std::uint64_t>(smr.size));
        cleanupDepth();
        return false;
    }
    // 绑定失败后续 depth 清屏/描边对非法句柄操作——回收半成品按建 depth 失败收场
    if (vkBindImageMemory(vkDevice_, canvasDepthImage_, canvasDepthMemory_, 0) != VK_SUCCESS) {
        Log::error("createDepthImage: vkBindImageMemory failed");
        cleanupDepth();
        return false;
    }
    VkImageViewCreateInfo sView{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    sView.image = canvasDepthImage_;
    sView.viewType = VK_IMAGE_VIEW_TYPE_2D;
    sView.format = depthFormat_;
    sView.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(vkDevice_, &sView, nullptr, &canvasDepthView_) != VK_SUCCESS) {
        Log::error("createDepthImage: vkCreateImageView failed");
        cleanupDepth();
        return false;
    }

    // ── 初始化 Depth Image 布局（UNDEFINED→ATTACHMENT；颜色画布已不存在，
    //    SC 图首用帧由全量兜底重放负责内容）──
    if (!runOneOff(vkDevice_, commandPool_, vkQueue_, [this](VkCommandBuffer initCb) {
        VkImageMemoryBarrier depthBar{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        depthBar.srcAccessMask = 0;
        depthBar.dstAccessMask =
            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
        depthBar.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        depthBar.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depthBar.srcQueueFamilyIndex = depthBar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        depthBar.image = canvasDepthImage_;
        depthBar.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(initCb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, 0,
                             0, nullptr, 0, nullptr, 1, &depthBar);
    })) {
        Log::error("createDepthImage: 布局初始化命令失败");
        cleanupDepth();
        return false;
    }
    return true;
}
// ================================================================
// destroyCanvas
// ================================================================
void VulkanContext::destroyCanvas() {
    // framebuffer 引用 SC image view 与 depth view，须先于两者销毁
    // （直渲 swapchain：此处只销毁每图帧缓冲 + depth，SC 图归 swapchain 管）
    for (auto fb : scFramebuffers_) {
        if (fb) vkDestroyFramebuffer(vkDevice_, fb, nullptr);
    }
    scFramebuffers_.clear();
    if (canvasDepthView_) {
        vkDestroyImageView(vkDevice_, canvasDepthView_, nullptr);
        canvasDepthView_ = VK_NULL_HANDLE;
    }
    if (canvasDepthImage_) {
        vkDestroyImage(vkDevice_, canvasDepthImage_, nullptr);
        canvasDepthImage_ = VK_NULL_HANDLE;
    }
    if (canvasDepthMemory_) {
        vkFreeMemory(vkDevice_, canvasDepthMemory_, nullptr);
        canvasDepthMemory_ = VK_NULL_HANDLE;
    }
}
// ── accessor 实现 ──
VkDevice VulkanContext::device() const {
    return vkDevice_;
}
VkQueue VulkanContext::graphicsQueue() const {
    return vkQueue_;
}
VkCommandPool VulkanContext::commandPool() const {
    return commandPool_;
}
VkRenderPass VulkanContext::renderPass() const {
    return renderPass_;
}
VkRenderPass VulkanContext::activeRenderPass() const {
    return depthEnabled_ ? renderPass_ : renderPassPlain_;
}
VkPhysicalDevice VulkanContext::physicalDevice() const {
    return vkPhysicalDevice_;
}
VkPipelineCache VulkanContext::pipelineCache() const {
    return pipelineCache_;
}
VkBuffer VulkanContext::vertexBuffer() const {
    return vertexBuffer_;
}
VkBuffer VulkanContext::indexBuffer() const {
    return indexBuffer_;
}

// ================================================================
// resolveFrameDamage — 伤害账本结转 + 本帧可画域计算（无持久画布核心）
//
// 语义（直渲 swapchain 增量正确性根基）：
//   H_i = accumulatedDirtyRects_[i] = 该图自上次呈现以来内容发生变化的并集
//   （陈旧区地图，物理+逻辑双域）。U = 本帧伤害 ∪ H_acquired：U 外像素 =
//   该图上次呈现后从未被任何帧伤害触及（没变过），旧像素即最新像素，不画
//   即正确；U 内陈旧，本帧保留式清单重放覆盖（剔除带必须用 U 逻辑域），
//   画出来即最新状态。
// 结转：其余图并入本帧伤害（它们未被刷新，陈旧度增长；union 幂等，present
// 失败重试安全）。当前图不清账——present 成功后清（此刻 U 内已上屏），
// 重试帧 H_i 保持原样 → U 不缩水 → 陈旧区仍被重放。
// 取整：floor/ceil 像素对齐（原 VulkanBackend::beginFrame 逻辑移入，
// renderArea/scissor 与账本同源同矩形）。
// ================================================================
std::pair<Rect, Rect> VulkanContext::resolveFrameDamage(const Rect &frameDamagePhysical,
                                                        const Rect &frameDamageLogical) {
    // 本帧伤害像素对齐（物理域，≥1px 防 0 尺寸 scissor）
    const double dw = std::ceil(frameDamagePhysical.x + frameDamagePhysical.width);
    const double dh = std::ceil(frameDamagePhysical.y + frameDamagePhysical.height);
    Rect frame{std::max(0.0f, static_cast<float>(std::floor(frameDamagePhysical.x))),
               std::max(0.0f, static_cast<float>(std::floor(frameDamagePhysical.y))),
               std::max(1.0f, static_cast<float>(dw - std::floor(frameDamagePhysical.x))),
               std::max(1.0f, static_cast<float>(dh - std::floor(frameDamagePhysical.y)))};
    // 逻辑域伤害只做界内裁剪（与清单 bounds 同系，不取整——剔除带判交用）
    Rect frameLogical = frameDamageLogical;
    frameLogical.x = std::max(0.0f, frameLogical.x);
    frameLogical.y = std::max(0.0f, frameLogical.y);
    frameLogical.width = std::min(frameLogical.width, swapchainExtent_.width - frameLogical.x);
    frameLogical.height = std::min(frameLogical.height, swapchainExtent_.height - frameLogical.y);

    // U = 本帧伤害 ∪ 当前图陈旧区 H_i（双域并集，物理域裁剪到屏内）
    Rect &acquiredPhys = accumulatedDirtyRects_[currentImageIndex_];
    Rect &acquiredLog = accumulatedDamageLogical_[currentImageIndex_];
    Rect U = acquiredPhys.isEmpty() ? frame : frame.unionRect(acquiredPhys);
    U.x = std::max(0.0f, U.x);
    U.y = std::max(0.0f, U.y);
    U.width = std::min(U.width, swapchainExtent_.width - U.x);
    U.height = std::min(U.height, swapchainExtent_.height - U.y);
    U.width = std::max(1.0f, U.width);
    U.height = std::max(1.0f, U.height);
    Rect ULogical = acquiredLog.isEmpty() ? frameLogical : frameLogical.unionRect(acquiredLog);
    ULogical.x = std::max(0.0f, ULogical.x);
    ULogical.y = std::max(0.0f, ULogical.y);
    ULogical.width = std::min(ULogical.width, swapchainExtent_.width - ULogical.x);
    ULogical.height = std::min(ULogical.height, swapchainExtent_.height - ULogical.y);

    // 结转账本：其余图并入本帧伤害（玻璃扩带后）；当前图不动（present 成功后清）
    for (std::size_t i = 0; i < accumulatedDirtyRects_.size(); i++) {
        if (i == currentImageIndex_) continue;
        auto &accPhys = accumulatedDirtyRects_[i];
        auto &accLog = accumulatedDamageLogical_[i];
        accPhys = accPhys.isEmpty() ? frame : accPhys.unionRect(frame);
        accLog = accLog.isEmpty() ? frameLogical : accLog.unionRect(frameLogical);
    }
    return {U, ULogical};
}

void VulkanContext::endRenderPass() {
    // pass finalLayout 自动达扫描输出终态——玻璃捕获需 TRANSFER_SRC 布局，
    // 此处补转换并记账（终态不可作拷贝源，规范约束）
    vkCmdEndRenderPass(commandBuffers_[frameIndex_]);
    VkCommandBuffer cb = commandBuffers_[frameIndex_];
    VkImageMemoryBarrier toSrc{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toSrc.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toSrc.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    toSrc.oldLayout = kScanoutLayout;
    toSrc.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    toSrc.srcQueueFamilyIndex = toSrc.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSrc.image = swapchainImages_[currentImageIndex_];
    toSrc.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0,
                         nullptr, 0, nullptr, 1, &toSrc);
    swapchainImageLayouts_[currentImageIndex_] = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
}

void VulkanContext::beginMainRenderPass() {
    // 恢复主 pass（玻璃中断后）：TRANSFER_SRC→COLOR barrier + LOAD_OP_LOAD
    // 保留主图（当前 SC 图）；depth 激活时 pass LOAD 保留深度（布局未动，
    // 仍在 DEPTH_STENCIL_ATTACHMENT，跨中断保留）。renderArea 全屏：玻璃帧
    // 低频，LOAD 全屏语义与旧画布方案一致，增量收益由 scissor 保证
    VkCommandBuffer cb = commandBuffers_[frameIndex_];
    VkImageMemoryBarrier bar{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    bar.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;    // endRenderPass 后的实际布局
    bar.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    bar.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    bar.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    bar.srcQueueFamilyIndex = bar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bar.image = swapchainImages_[currentImageIndex_];    // 主图=当前 SC 图（无持久画布）
    bar.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1, &bar);
    swapchainImageLayouts_[currentImageIndex_] = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rp.renderPass = depthEnabled_ ? renderPass_ : renderPassPlain_;
    rp.framebuffer = scFramebuffers_[currentImageIndex_];
    rp.renderArea = {{0, 0}, swapchainExtent_};
    VkClearValue cvs[2];
    cvs[0].color = {{0,0,0,0}};    // LOAD_OP_LOAD 下不生效，占位
    cvs[1].depthStencil = {1.0f, 0};
    rp.clearValueCount = depthEnabled_ ? 2 : 1;
    rp.pClearValues = cvs;
    vkCmdBeginRenderPass(cb, &rp, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp{0,0,(float)swapchainExtent_.width,(float)swapchainExtent_.height,0,1};
    vkCmdSetViewport(cb, 0, 1, &vp);
    VkRect2D sc{{0,0}, swapchainExtent_};
    vkCmdSetScissor(cb, 0, 1, &sc);
}