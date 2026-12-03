// vk_smoke_linux.cpp — Linux/Wayland 最小 Vulkan 冒烟测试：测驱动/ICD 逐进程内存地板
// 用法: vk_smoke_linux [width] [height] [autoExitSec]  默认 1920x1080，0=等待关窗
// 无渲染内容、无 kwik 代码：只建 instance/窗口+surface/device/swapchain 后空转。
// 每阶段打印进程内存（/proc/self/status：VmRSS/VmHWM/RssAnon/RssFile）+ 显存预算
// （VK_EXT_memory_budget）。与 example 的 RSS 对照即可拆出 Vulkan 占比。
//
// 窗口用 libdecor-0 核心（与 kwik Wayland 后端同路径，只建 xdg_surface/toplevel，
// 不加载装饰插件），保证 surface 可正常 configure/呈现。
#define VK_USE_PLATFORM_WAYLAND_KHR
#include <libdecor-0/libdecor.h>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_wayland.h>
#include <wayland-client.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <sys/stat.h>
#include <vector>

namespace {

struct Wayland {
    wl_display *display = nullptr;
    wl_registry *registry = nullptr;
    wl_compositor *compositor = nullptr;
    wl_surface *surface = nullptr;
    libdecor *decor = nullptr;
    libdecor_frame *frame = nullptr;
    bool configured = false;
    bool running = true;
};

// ── /proc/self/status 快照 ────────────────────────────────────────────────
struct Mem {
    long rss = 0, hwm = 0, anon = 0, file = 0;
};
double g_lastRss = 0.0, g_lastHwm = 0.0;

bool readMem(Mem &m) {
    FILE *f = std::fopen("/proc/self/status", "r");
    if (!f) return false;
    char line[256];
    while (std::fgets(line, sizeof(line), f)) {
        if (std::sscanf(line, "VmRSS: %ld kB", &m.rss) == 1) continue;
        if (std::sscanf(line, "VmHWM: %ld kB", &m.hwm) == 1) continue;
        if (std::sscanf(line, "RssAnon: %ld kB", &m.anon) == 1) continue;
        if (std::sscanf(line, "RssFile: %ld kB", &m.file) == 1) continue;
    }
    std::fclose(f);
    return true;
}

void memSnapshot(const char *phase) {
    Mem m;
    if (!readMem(m)) return;
    const double rss = m.rss / 1024.0, hwm = m.hwm / 1024.0, anon = m.anon / 1024.0, file = m.file / 1024.0;
    std::printf("[%s] RSS %.1fM (Δ%+.1f)  峰值 %.1fM  anon %.1fM  file %.1fM\n", phase, rss, rss - g_lastRss,
                hwm, anon, file);
    g_lastRss = rss;
    g_lastHwm = hwm;
}

// ── libdecor / Wayland ───────────────────────────────────────────────────
void forceCoreOnlyPluginDir() {
    if (std::getenv("LIBDECOR_PLUGIN_DIR")) return;
    const char *runtime = std::getenv("XDG_RUNTIME_DIR");
    const char *base = (runtime && *runtime) ? runtime : "/tmp";
    char path[512];
    std::snprintf(path, sizeof(path), "%s/kwik-libdecor-plugins", base);
    ::mkdir(path, 0700);
    setenv("LIBDECOR_PLUGIN_DIR", path, 0);
}

void frameConfigure(libdecor_frame *frame, libdecor_configuration *cfg, void *data) {
    auto *w = static_cast<Wayland *>(data);
    int cw = 1920, ch = 1080;
    libdecor_configuration_get_content_size(cfg, frame, &cw, &ch);
    auto *state = libdecor_state_new(cw, ch);
    libdecor_frame_commit(frame, state, cfg);
    libdecor_state_free(state);
    w->configured = true;
}
void frameClose(libdecor_frame *, void *data) { static_cast<Wayland *>(data)->running = false; }
void frameCommit(libdecor_frame *, void *) {}
void frameDismissPopup(libdecor_frame *, const char *, void *) {}
void decorError(libdecor *, libdecor_error e, const char *msg) {
    std::printf("libdecor error %d: %s\n", static_cast<int>(e), msg ? msg : "");
}

libdecor_interface g_decorIface = {decorError};
libdecor_frame_interface g_frameIface = {frameConfigure, frameClose, frameCommit, frameDismissPopup};

void registryGlobal(void *data, wl_registry *registry, std::uint32_t name, const char *iface, std::uint32_t version) {
    auto *w = static_cast<Wayland *>(data);
    if (std::strcmp(iface, wl_compositor_interface.name) == 0 && !w->compositor) {
        w->compositor = static_cast<wl_compositor *>(
            wl_registry_bind(registry, name, &wl_compositor_interface, std::min(version, 4u)));
    }
}
void registryGlobalRemove(void *, wl_registry *, std::uint32_t) {}
const wl_registry_listener kRegistryListener = {registryGlobal, registryGlobalRemove};

bool createWindowAndSurface(Wayland &w) {
    w.display = wl_display_connect(nullptr);
    if (!w.display) {
        std::printf("FAILED wl_display_connect（确认在 Wayland 会话内运行）\n");
        return false;
    }
    w.registry = wl_display_get_registry(w.display);
    wl_registry_add_listener(w.registry, &kRegistryListener, &w);
    if (wl_display_roundtrip(w.display) < 0 || !w.compositor) {
        std::printf("FAILED Wayland registry/compositor\n");
        return false;
    }
    w.surface = wl_compositor_create_surface(w.compositor);
    if (!w.surface) return false;

    forceCoreOnlyPluginDir();
    w.decor = libdecor_new(w.display, &g_decorIface);
    if (!w.decor) return false;
    w.frame = libdecor_decorate(w.decor, w.surface, &g_frameIface, &w);
    if (!w.frame) return false;
    libdecor_frame_set_title(w.frame, "vk_smoke_linux");
    libdecor_frame_set_app_id(w.frame, "vk-smoke-linux");
    libdecor_frame_set_visibility(w.frame, false);
    libdecor_frame_map(w.frame);
    while (!w.configured && w.running) {
        if (libdecor_dispatch(w.decor, -1) < 0) return false;
    }
    return w.configured;
}

void destroyWindowAndSurface(Wayland &w) {
    if (w.frame) libdecor_frame_unref(w.frame);
    if (w.decor) libdecor_unref(w.decor);
    if (w.surface) wl_surface_destroy(w.surface);
    if (w.compositor) wl_compositor_destroy(w.compositor);
    if (w.registry) wl_registry_destroy(w.registry);
    if (w.display) wl_display_disconnect(w.display);
}

// ── Vulkan ───────────────────────────────────────────────────────────────
VkInstance g_instance = VK_NULL_HANDLE;
VkSurfaceKHR g_surface = VK_NULL_HANDLE;
VkDevice g_device = VK_NULL_HANDLE;
VkSwapchainKHR g_swapchain = VK_NULL_HANDLE;
VkQueue g_queue = VK_NULL_HANDLE;
VkPhysicalDevice g_gpu = VK_NULL_HANDLE;
std::uint32_t g_queueFamily = 0;

bool ok(VkResult r, const char *what) {
    if (r == VK_SUCCESS) return true;
    std::printf("FAILED %s: %d\n", what, static_cast<int>(r));
    return false;
}

bool createInstance() {
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "vk_smoke_linux";
    app.apiVersion = VK_API_VERSION_1_0;
    std::vector<const char *> ext = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME};
    std::uint32_t n = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> avail(n);
    vkEnumerateInstanceExtensionProperties(nullptr, &n, avail.data());
    for (auto &e : avail)
        if (std::strcmp(e.extensionName, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME) == 0) {
            ext.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
            break;
        }
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = static_cast<std::uint32_t>(ext.size());
    ci.ppEnabledExtensionNames = ext.data();
    return ok(vkCreateInstance(&ci, nullptr, &g_instance), "vkCreateInstance");
}

bool createSurface(const Wayland &w) {
    VkWaylandSurfaceCreateInfoKHR si{VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR};
    si.display = w.display;
    si.surface = w.surface;
    return ok(vkCreateWaylandSurfaceKHR(g_instance, &si, nullptr, &g_surface), "vkCreateWaylandSurfaceKHR");
}

void reportBudget() {
    VkPhysicalDeviceMemoryProperties2 props2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2};
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    props2.pNext = &budget;
    vkGetPhysicalDeviceMemoryProperties2(g_gpu, &props2);
    for (std::uint32_t i = 0; i < props2.memoryProperties.memoryHeapCount; i++) {
        const double b = budget.heapBudget[i] / 1048576.0, u = budget.heapUsage[i] / 1048576.0;
        if (b > 1.0) std::printf("[heap%u] budget %.0fM  used %.1fM\n", i, b, u);
    }
}

bool createDeviceAndSwapchain(std::uint32_t w, std::uint32_t h) {
    std::uint32_t gpuCount = 0;
    if (!ok(vkEnumeratePhysicalDevices(g_instance, &gpuCount, nullptr), "enum gpus")) return false;
    std::vector<VkPhysicalDevice> gpus(gpuCount);
    vkEnumeratePhysicalDevices(g_instance, &gpuCount, gpus.data());
    g_gpu = gpus[0];
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(g_gpu, &props);
    std::printf("GPU: %s (api %u.%u.%u)\n", props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion),
                VK_API_VERSION_MINOR(props.apiVersion), VK_API_VERSION_PATCH(props.apiVersion));

    std::uint32_t qfamCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(g_gpu, &qfamCount, nullptr);
    std::vector<VkQueueFamilyProperties> qfam(qfamCount);
    vkGetPhysicalDeviceQueueFamilyProperties(g_gpu, &qfamCount, qfam.data());
    for (std::uint32_t i = 0; i < qfamCount; i++)
        if (qfam[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            g_queueFamily = i;
            break;
        }

    const char *devExt = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = g_queueFamily;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = &devExt;
    if (!ok(vkCreateDevice(g_gpu, &dci, nullptr, &g_device), "vkCreateDevice")) return false;
    vkGetDeviceQueue(g_device, g_queueFamily, 0, &g_queue);

    VkSurfaceCapabilitiesKHR caps;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_gpu, g_surface, &caps);
    std::uint32_t fmtCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(g_gpu, g_surface, &fmtCount, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(fmtCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(g_gpu, g_surface, &fmtCount, fmts.data());
    VkSurfaceFormatKHR fmt = fmts.empty() ? VkSurfaceFormatKHR{VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}
                                          : fmts[0];
    for (auto &f : fmts)
        if (f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) {
            fmt = f;
            break;
        }

    std::uint32_t imgCount = std::max(caps.minImageCount + 1, 3u);
    if (caps.maxImageCount > 0) imgCount = std::min(imgCount, caps.maxImageCount);
    VkSwapchainCreateInfoKHR sci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    sci.surface = g_surface;
    sci.minImageCount = imgCount;
    sci.imageFormat = fmt.format;
    sci.imageColorSpace = fmt.colorSpace;
    sci.imageExtent = {w, h};
    sci.imageArrayLayers = 1;
    sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    sci.preTransform = caps.currentTransform;
    sci.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
                             ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                             : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    sci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    sci.clipped = VK_TRUE;
    return ok(vkCreateSwapchainKHR(g_device, &sci, nullptr, &g_swapchain), "vkCreateSwapchainKHR");
}

void presentAFewFrames(const Wayland &w) {
    VkCommandPool pool;
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, g_queueFamily};
    if (vkCreateCommandPool(g_device, &pci, nullptr, &pool) != VK_SUCCESS) return;
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool,
                                    VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    VkCommandBuffer cb;
    vkAllocateCommandBuffers(g_device, &cai, &cb);
    for (int i = 0; i < 3; i++) {
        std::uint32_t idx = 0;
        if (vkAcquireNextImageKHR(g_device, g_swapchain, std::numeric_limits<std::uint64_t>::max(), VK_NULL_HANDLE,
                                  VK_NULL_HANDLE, &idx) != VK_SUCCESS)
            break;
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        vkBeginCommandBuffer(cb, &bi);
        vkEndCommandBuffer(cb);
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cb;
        vkQueueSubmit(g_queue, 1, &si, VK_NULL_HANDLE);
        vkQueueWaitIdle(g_queue);
        VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        pi.swapchainCount = 1;
        pi.pSwapchains = &g_swapchain;
        pi.pImageIndices = &idx;
        vkQueuePresentKHR(g_queue, &pi);
        vkQueueWaitIdle(g_queue);
        libdecor_dispatch(w.decor, 0);
    }
    vkDestroyCommandPool(g_device, pool, nullptr);
}

void destroyVulkan() {
    if (g_device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(g_device);
        if (g_swapchain) vkDestroySwapchainKHR(g_device, g_swapchain, nullptr);
        vkDestroyDevice(g_device, nullptr);
    }
    if (g_surface) vkDestroySurfaceKHR(g_instance, g_surface, nullptr);
    if (g_instance) vkDestroyInstance(g_instance, nullptr);
}

}    // namespace

int main(int argc, char **argv) {
    std::uint32_t w = 1920, h = 1080;
    int autoExitSec = 0;
    if (argc >= 3) {
        w = static_cast<std::uint32_t>(std::atoi(argv[1]));
        h = static_cast<std::uint32_t>(std::atoi(argv[2]));
    }
    if (argc >= 4) autoExitSec = std::atoi(argv[3]);

    memSnapshot("① 进程基线（Wayland/Vulkan 前）");
    if (!createInstance()) return 1;
    memSnapshot("② Vulkan instance 创建后");

    Wayland wl;
    if (!createWindowAndSurface(wl)) return 1;
    memSnapshot("③ 窗口+surface 创建后（Wayland+libdecor 核心）");
    if (!createSurface(wl)) return 1;
    if (!createDeviceAndSwapchain(w, h)) return 1;
    memSnapshot("④ device+swapchain 创建后");
    reportBudget();
    presentAFewFrames(wl);
    for (int i = 0; i < 10; i++) libdecor_dispatch(wl.decor, 100);    // 稳定 1s
    memSnapshot("⑤ 3 帧空提交+稳定 1s 后");

    std::printf(">>> ready %ux%u: 空转中（autoExitSec=%d）\n", w, h, autoExitSec);
    if (autoExitSec > 0) {
        for (int i = 0; i < autoExitSec * 10 && wl.running; i++) libdecor_dispatch(wl.decor, 100);
    } else {
        while (wl.running) libdecor_dispatch(wl.decor, -1);
    }

    destroyVulkan();
    destroyWindowAndSurface(wl);
    return 0;
}
