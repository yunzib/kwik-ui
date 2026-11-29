// vk_smoke.cpp — 最小 Vulkan 冒烟测试：测驱动/ICD 逐进程内存地板
// 用法: vk_smoke [width] [height] [autoExitSec]   默认 1920x1080，autoExitSec=0 关窗退出
// 无任何渲染/无 kwik 代码, 只建 instance/device/surface/swapchain 后空转。
// 每阶段打印进程内存快照（工作集/提交字节，Psapi）+ 显存预算（VK_EXT_memory_budget）：
// 与 example.exe 的任务管理器读数对照，即可拆出 Vulkan 占比
#define WIN32_LEAN_AND_MEAN
#define VK_USE_PLATFORM_WIN32_KHR
#include <windows.h>
#include <psapi.h>
#include <vulkan/vulkan.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cstdint>
#include <vector>

static double lastWS = 0, lastCommit = 0;    // 上一阶段快照（算增量用）

// 进程内存快照：WorkingSetSize = 任务管理器"内存"列口径（私有工作集近似），
// PrivateUsage = 提交字节（PROCESS_MEMORY_COUNTERS_EX 专属字段）
static void memSnapshot(const char *phase) {
    PROCESS_MEMORY_COUNTERS_EX mc{};
    mc.cb = sizeof(mc);
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&mc), sizeof(mc));
    double ws = mc.WorkingSetSize / 1048576.0, commit = mc.PrivateUsage / 1048576.0;
    std::printf("[%s] 工作集 %.1fM (Δ%+.1f)  提交 %.1fM (Δ%+.1f)\n", phase, ws, ws - lastWS, commit, commit - lastCommit);
    lastWS = ws;
    lastCommit = commit;
}

// 显存预算（VK_EXT_memory_budget）：budget=该堆驱动允许上限，used=当前已用
// ——含本进程全部 Vulkan 分配（swapchain 等），iGPU/共享内存场景即任务管理器可见部分
static void reportBudget(VkPhysicalDevice gpu) {
    VkPhysicalDeviceMemoryProperties2 props2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2};
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    props2.pNext = &budget;
    vkGetPhysicalDeviceMemoryProperties2(gpu, &props2);
    for (std::uint32_t i = 0; i < props2.memoryProperties.memoryHeapCount; i++) {
        double b = budget.heapBudget[i] / 1048576.0, u = budget.heapUsage[i] / 1048576.0;
        if (b > 1.0) std::printf("[heap%u] budget %.0fM  used %.1fM\n", i, b, u);
    }
}

static VkInstance g_instance = VK_NULL_HANDLE;
static VkSurfaceKHR g_surface = VK_NULL_HANDLE;
static VkDevice g_device = VK_NULL_HANDLE;
static VkSwapchainKHR g_swapchain = VK_NULL_HANDLE;
static VkQueue g_queue = VK_NULL_HANDLE;
static std::uint32_t g_queueFamily = 0;
static VkPhysicalDevice g_gpu = VK_NULL_HANDLE;

static bool ok(VkResult r, const char *what) {
    if (r == VK_SUCCESS) return true;
    std::printf("FAILED %s: %d\n", what, (int)r);
    return false;
}

static bool createInstance() {
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "vk_smoke";
    app.applicationVersion = 1;
    app.apiVersion = VK_API_VERSION_1_0;

    // memory_budget 用于显存占用拆分（探测支持才启用，缺扩展不阻塞）
    std::vector<const char *> ext = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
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
    ci.enabledExtensionCount = (std::uint32_t)ext.size();
    ci.ppEnabledExtensionNames = ext.data();
    return ok(vkCreateInstance(&ci, nullptr, &g_instance), "vkCreateInstance");
}

static bool createWindowAndSurface(HWND &hwnd, std::uint32_t w, std::uint32_t h) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = [](HWND h, UINT m, WPARAM, LPARAM) -> LRESULT {
        return m == WM_DESTROY ? (PostQuitMessage(0), 0L) : DefWindowProcW(h, m, 0, 0);
    };
    wc.lpszClassName = L"vk_smoke";
    wc.hInstance = GetModuleHandleW(nullptr);
    RegisterClassW(&wc);

    RECT r{0, 0, (LONG)w, (LONG)h};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    hwnd = CreateWindowW(wc.lpszClassName, L"vk_smoke", WS_OVERLAPPEDWINDOW, 100, 100, r.right - r.left,
                         r.bottom - r.top, nullptr, nullptr, wc.hInstance, nullptr);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    VkWin32SurfaceCreateInfoKHR si{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
    si.hinstance = GetModuleHandleW(nullptr);
    si.hwnd = hwnd;
    return ok(vkCreateWin32SurfaceKHR(g_instance, &si, nullptr, &g_surface), "vkCreateWin32SurfaceKHR");
}

static bool createDeviceAndSwapchain(HWND hwnd, std::uint32_t w, std::uint32_t h) {
    std::uint32_t gpuCount = 0;
    if (!ok(vkEnumeratePhysicalDevices(g_instance, &gpuCount, nullptr), "enum gpus")) return false;
    std::vector<VkPhysicalDevice> gpus(gpuCount);
    vkEnumeratePhysicalDevices(g_instance, &gpuCount, gpus.data());
    VkPhysicalDevice gpu = gpus[0];
    g_gpu = gpu;

    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(gpu, &props);
    std::printf("GPU: %s\n", props.deviceName);

    std::uint32_t qfamCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &qfamCount, nullptr);
    std::vector<VkQueueFamilyProperties> qfam(qfamCount);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &qfamCount, qfam.data());
    g_queueFamily = 0;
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
    if (!ok(vkCreateDevice(gpu, &dci, nullptr, &g_device), "vkCreateDevice")) return false;
    vkGetDeviceQueue(g_device, g_queueFamily, 0, &g_queue);

    VkSurfaceCapabilitiesKHR caps;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, g_surface, &caps);
    std::uint32_t fmtCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, g_surface, &fmtCount, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(fmtCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, g_surface, &fmtCount, fmts.data());
    VkSurfaceFormatKHR fmt =
        fmts.empty() ? VkSurfaceFormatKHR{VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR} : fmts[0];

    VkSwapchainCreateInfoKHR sci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    sci.surface = g_surface;
    sci.minImageCount = 2;
    sci.imageFormat = fmt.format;
    sci.imageColorSpace = fmt.colorSpace;
    sci.imageExtent = {w, h};
    sci.imageArrayLayers = 1;
    sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    sci.preTransform = caps.currentTransform;
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    sci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    sci.clipped = VK_TRUE;
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    return ok(vkCreateSwapchainKHR(g_device, &sci, nullptr, &g_swapchain), "vkCreateSwapchainKHR");
}

static void presentAFewFrames() {
    // 让驱动把呈现路径/命令分配器激活, 再回到空闲
    VkCommandPool pool;
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, g_queueFamily};
    if (vkCreateCommandPool(g_device, &pci, nullptr, &pool) != VK_SUCCESS) return;
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool,
                                    VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    VkCommandBuffer cb;
    vkAllocateCommandBuffers(g_device, &cai, &cb);

    std::uint32_t imgCount = 0;
    vkGetSwapchainImagesKHR(g_device, g_swapchain, &imgCount, nullptr);
    std::vector<VkImage> images(imgCount);
    vkGetSwapchainImagesKHR(g_device, g_swapchain, &imgCount, images.data());

    for (int i = 0; i < 3; i++) {
        std::uint32_t idx = 0;
        if (vkAcquireNextImageKHR(g_device, g_swapchain, std::numeric_limits<std::uint64_t>::max(), VK_NULL_HANDLE, VK_NULL_HANDLE, &idx)
            != VK_SUCCESS)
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
    }
    vkDestroyCommandPool(g_device, pool, nullptr);
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    std::uint32_t w = 1920, h = 1080;
    int autoExitSec = 0;
    // 也可用命令行: vk_smoke 2880 1800 5（第三个参数=自动退出秒数，0=关窗退出）
    if (__argc >= 3) {
        w = (std::uint32_t)std::atoi(__argv[1]);
        h = (std::uint32_t)std::atoi(__argv[2]);
    }
    if (__argc >= 4) autoExitSec = std::atoi(__argv[3]);

    memSnapshot("① 纯窗口前（进程基线）");
    if (!createInstance()) return 1;
    memSnapshot("② Vulkan instance 创建后");
    HWND hwnd = nullptr;
    if (!createWindowAndSurface(hwnd, w, h)) return 1;
    memSnapshot("③ 窗口+surface 创建后");
    if (!createDeviceAndSwapchain(hwnd, w, h)) return 1;
    memSnapshot("④ device+swapchain 创建后");
    reportBudget(g_gpu);
    presentAFewFrames();
    Sleep(1000);    // 让驱动回收临时分配、页稳定后再取终值
    memSnapshot("⑤ 3 帧空提交+稳定 1s 后");

    std::printf(">>> ready %ux%u: 空转中. 任务管理器对照 / 关闭窗口退出.\n", w, h);

    MSG msg;
    auto start = GetTickCount64();
    // PeekMessage 轮询（GetMessage 无消息时阻塞，自动退出计时轮不到）
    for (;;) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return (int)msg.wParam;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (autoExitSec > 0 && GetTickCount64() - start > (std::uint64_t)autoExitSec * 1000) {
            std::printf(">>> auto-exit after %ds\n", autoExitSec);
            return 0;
        }
        Sleep(1);    // 空转, 模拟空闲帧循环
    }
}

// 2. 编译（llvm-mingw，需 Vulkan SDK 环境变量 VULKAN_SDK）
// clang++ vk_smoke.cpp -O2 -std=c++17 -o vk_smoke.exe -I"%VULKAN_SDK%\Include" -L"%VULKAN_SDK%\Lib" -lvulkan-1 -luser32
// -lgdi32 -lpsapi -static
// 3. 运行 + 读数（现在程序自报每阶段快照，无需任务管理器）
// vk_smoke.exe 1920 1200 4    # 与 example 默认窗同尺寸，4s 自动退出
// vk_smoke.exe 2880 1800 4    # 2K 全屏

// 实测 2026-11-29（Intel Arc 140V 核显——iGPU 显存计入进程内存；独显场景
// 下述 device+swapchain 增量不进任务管理器）：
//   ① 进程基线 6.1M ② instance +21.0M（loader/ICD 地板）
//   ④ device+swapchain(3 图) +29.9M@1920×1200 / +32.6M@2880×1800
//   ⑤ 稳定后 ≈57.4M 工作集 / 51.2M 提交——裸 Vulkan 地板与分辨率基本无关
// 对照 example.exe（同尺寸，去持久画布后）任务管理器 ≈71.8M：
//   57.4M 裸 Vulkan + ~9.2M stencil(D24S8) + ~1M glyph 首页 + ~4M 应用
//   （QuickJS/字体/树/管线/descPool）——账目闭合。持久画布删除前此处
//   还应再加一份画布 RGBA（1920×1200 即 9.2M）。
// 历史数据（画布仍在时，已过期留档）：1K 全家桶 62M / 2K 93M，
//   其中驱动地板旧测 41.0M（无 memory_budget，旧 loader）。