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
#if defined(_WIN32)
#include <Windows.h>
#include <vulkan/vulkan_win32.h>
#elif defined(__linux__)
// 平台 surface 类型只在实现单元使用（vulkan_context.cpp）；接口侧不泄漏
// Wayland/Xlib 头，避免 C 宏（None/Status 等）污染模块导入方
#endif

export module kwik.render.vulkan.context;
import kwik.core.types;

import std;

// ── 字形绘制 Push Constants ──
export struct GlyphPushConstants {
    float posX, posY; float sizeX, sizeY;
    float uvU0, uvV0; float uvU1, uvV1;
    float colorR, colorG, colorB, colorA;
    float viewportW, viewportH;
    float textContrast; float pageIndex;
    float m00, m01, m02;    // ← 矩阵（offset 64）
    float m10, m11, m12;    //    offset 76
    // ── SDF 圆角裁剪（0.2.10，物理屏幕空间；halfW<0 = 无裁剪哨兵）──
    float clipCx, clipCy, clipHalfW, clipHalfH, clipRadius;
    // 总计 108 字节
};
static_assert(sizeof(GlyphPushConstants) == 108, "GlyphPushConstants size mismatch");

// ── 图片绘制 Push Constants ──
export struct ImagePushConstants {
    float posX, posY; float sizeX, sizeY;
    float uvU0, uvV0; float uvU1, uvV1;
    float colorR, colorG, colorB, colorA;
    float viewportW, viewportH;
    float cornerRadius;
    float m00, m01, m02;    // ← 矩阵
    float m10, m11, m12;
    // ── SDF 圆角裁剪（0.2.10，物理屏幕空间；halfW<0 = 无裁剪哨兵）──
    float clipCx, clipCy, clipHalfW, clipHalfH, clipRadius;
    // 总计 104 字节
};
static_assert(sizeof(ImagePushConstants) == 104, "ImagePushConstants size mismatch");

// ── YUV 图像绘制 Push Constants（V1 推流批 2，镜像 shaders/image_yuv.slang）──
// = ImagePushConstants 104B（含 clip 段）+ mode 4B（位表见 image_yuv.slang 文件头）。
// 着色器侧平铺声明（不嵌套结构——std430 会把嵌套结构补齐到 16 倍数致偏移错位）
export struct YuvPushConstants {
    ImagePushConstants base;    // 与 image 管线同布局（offset 0..103）
    std::uint32_t mode;              // offset 104
};
static_assert(sizeof(YuvPushConstants) == 108, "YuvPushConstants size mismatch");

// ── FrameToken: 每帧由 beginFrame 产出，子渲染器通过此对象获取 Vulkan 句柄 ──
export struct FrameToken {
    VkCommandBuffer commandBuffer;
    VkExtent2D extent;
    VkBuffer vertexBuffer;
    VkBuffer indexBuffer;
    // 本帧可画域 U = 本帧伤害 ∪ 当前 SC 图陈旧区 H_i（已取整/兜底）。
    // 直渲 swapchain（无持久画布）后 renderArea/scissor 用物理域 drawable，
    // DisplayList::replay 剔除带用逻辑域 drawableLogical——陈旧区 H_i 必须
    // 实际重绘（在剔除带内），只框 scissor 不画等于没修（闪烁/残留根因）。
    // 伤害账本结转、全量兜底均已在 beginFrame 内闭环
    Rect drawable;
    Rect drawableLogical;
};

// ── DeviceContext: 子渲染器 upload 操作所需的最小设备句柄集 ──
export struct DeviceContext {
    VkDevice device;
    VkPhysicalDevice physicalDevice;
    VkCommandPool commandPool;
    VkQueue queue;
    // 宿主内存导入（VK_EXT_external_memory_host，V1 推流批 3 零拷贝）：
    // 扩展未启用时为空——调用方据此走 memcpy 拷贝路径
    PFN_vkGetMemoryHostPointerPropertiesEXT getHostPointerProps = nullptr;
    VkDeviceSize hostImportAlignment = 0;    // minImportedHostPointerAlignment（地址与尺寸均须满足）
};

export class VulkanContext {
public:
    VulkanContext() = default;
    ~VulkanContext();

    /** @brief 在飞帧上限（三缓冲槽位数）；延迟释放类队列的安全帧距以此为准 */
    static constexpr std::uint32_t kMaxFramesInFlight = 3;

    // ── 生命周期 ──
    /** @brief 初始化 Vulkan（114 depth 静态声明）
     *  @param enable3D 本窗口是否使用 3D mesh 渲染：false（默认）= 不建全屏
     *         depth 附件（省 4.6M @1920×1200）、主 pass 走无 depth 变体；
     *         true = 建 D16 全屏 depth + depth 变体主 pass。启动时定死，
     *         运行中不可切换（渲染 pass 兼容性：两变体管线不可跨用）
     *  @param width/height 客户区物理尺寸：Wayland 的 currentExtent 为
     *         undefined（UINT32_MAX），首次建链必须由窗口侧提供初始 extent；
     *         0 = 沿用内部兜底 800×600（Win32 恒从 caps 取，缺省无影响） */
    bool initialize(void *nativeHandle, bool enable3D = false, int width = 0, int height = 0);
    void shutdown();
    /** @brief 重建 swapchain（force=true 时即使 extent 未变也强制重建，
     *  用于 SUBOPTIMAL/OUT_OF_DATE 等链状态失效的自愈） */
    bool resize(int width, int height, bool force = false);
    /** @brief 释放 surface 绑定资源（切后台/挂起；设备/管线/纹理保留）
     *
     * 保留最后一次有效 swapchain extent，供后续以 0×0 尺寸 rebindSurface 时
     * 作为 Wayland 等 currentExtent undefined 场景的尺寸来源，避免缩成 1×1。 */
    void releaseSurface();
    /** @brief 用新原生窗口重建 surface + swapchain（回前台/窗口重建）
     *
     * width/height > 0 时作为新 swapchain 的目标尺寸（currentExtent undefined
     * 平台必用）；<=0 沿用最近一次有效 extent。 */
    bool rebindSurface(void *nativeHandle, int width, int height);

    // ── 帧控制 ──
    /** @brief 结转伤害账本 + 开帧（无持久画布的增量绘制核心）
     *
     *  内部流程：acquire/fence/清 DS/prePassHook（同旧版）→ 伤害结转 →
     *  主 pass 直渲当前 SC image（framebuffer=当前图，renderArea=scissor=U）。
     *  伤害结转：U = 本帧伤害 ∪ 当前图陈旧区 H_i（该图自上次呈现以来未刷新
     *  区域的并集）；首用（layout UNDEFINED）/justRecreated/U>65% 屏幕三兜底
     *  升级全量。带外像素 = 该图未被动过的区域，旧像素即最新像素，不画即
     *  正确。当前图账本在 present 成功后清零（present 失败重试幂等：H_i
     *  未消费，重试帧重放范围不变）；其余图在本帧并入本帧伤害。
     *  @param frameDamagePhysical 本帧伤害带（物理像素，玻璃不动点扩带后）
     *  @param frameDamageLogical 本帧伤害带（逻辑域，与清单 bounds 同系）
     *  @return FrameToken（drawable=U 物理域，drawableLogical=U 逻辑域） */
    std::optional<FrameToken> beginFrame(const Rect &frameDamagePhysical, const Rect &frameDamageLogical);
    void endFrame();
    bool present();

    /** @brief 帧首预处理钩子（V1 推流）：beginFrame 内、fence 等待与命令缓冲
     *         开始之后、主 render pass 之前回调——录 transfer 类命令的唯一
     *         合法窗口（pass 内不可录 transfer）。置空清除。 */
    void setPrePassHook(std::function<void(VkCommandBuffer)> hook) { prePassHook_ = std::move(hook); }

    // ── [测试专用] golden image 回读 begin ──
    /** @brief 非空时，每个实际渲染帧末把当前 swapchain 图回读并写为 P6 PPM
     *  （RGB24），路径每次覆盖。回读在该帧 submit 后同步等待 fence，仅冒烟/
     *  回归进程开启；空串关闭。仅支持 R8G8B8A8_UNORM swapchain（其余格式
     *  跳过并告警）。生产路径零开销：未设置路径时不录任何命令。 */
    void setCapturePath(std::string path) { capturePath_ = std::move(path); }
    // ── [测试专用] golden image 回读 end ──

    /** @brief 宿主内存导入是否可用（扩展受支持且未被 KWIK_VK_NO_HOST_IMPORT=1 禁用） */
    bool hostImportEnabled() const { return getHostPointerProps_ != nullptr; }
    /** @brief vkGetMemoryHostPointerPropertiesEXT（未启用为空） */
    PFN_vkGetMemoryHostPointerPropertiesEXT hostPointerPropsFn() const { return getHostPointerProps_; }
    /** @brief 导入地址/尺寸对齐要求（未启用为 0） */
    VkDeviceSize hostImportAlignment() const { return hostImportAlignment_; }

    // ── 资源访问（仅子渲染器 setup / upload 时用） ──
    VkDevice device() const;
    VkQueue graphicsQueue() const;
    VkCommandPool commandPool() const;
    VkRenderPass renderPass() const;
    /** @brief 主 pass 变体（114 静态声明）：enable3D = renderPass_（color+depth），
     *  否则 = renderPassPlain_（仅 color）。管线须按各自变体创建（渲染 pass
     *  兼容规则：subpass 附件引用不同即不兼容）：2D 族/backdrop composite 绑
     *  activeRenderPass()；mesh 3D 恒绑 renderPass()（仅 enable3D 时可用） */
    VkRenderPass activeRenderPass() const;
    /** @brief 本窗口是否启用 3D（= 初始化 enable3D；false 时无 depth 附件、
     *  无 depth 变体帧缓冲，mesh 绘制不可用） */
    bool depthEnabled() const { return depthEnabled_; }
    VkPhysicalDevice physicalDevice() const;
    VkPipelineCache pipelineCache() const;    // 管线工厂共用（§四）
    VkBuffer vertexBuffer() const;    // 仅初始化时用
    VkBuffer indexBuffer() const;     // 仅初始化时用

    // ── 工具 ──
    static std::uint32_t findMemoryType(VkPhysicalDevice physDevice, std::uint32_t typeFilter, VkMemoryPropertyFlags props);
    static bool createBuffer(VkDevice device, VkPhysicalDevice physDevice, VkDeviceSize size, VkBufferUsageFlags usage,
                             VkMemoryPropertyFlags props, VkBuffer &buffer, VkDeviceMemory &memory);
    bool copyBuffer(VkBuffer src, VkBuffer dst, VkDeviceSize size);
    static VkShaderModule createShaderModule(VkDevice device, const std::uint8_t *spv, std::size_t size);
    /** @brief 一次性命令缓冲骨架：alloc→begin→record→end→submit→wait→free。
     *         清单 §四样板收口（原 5 处手写：纹理上传/图集过渡/画布初始清屏等）。 */
    static bool runOneOff(VkDevice device, VkCommandPool pool, VkQueue queue,
                          const std::function<void(VkCommandBuffer)> &record);
    // ── 便捷版（使用内部 device/physicalDevice） ──
    bool createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, VkBuffer &buffer,
                      VkDeviceMemory &memory);

    // justRecreated_ 已由 beginFrame 内部消费（全量兜底并入），不再公开

    /** @brief 立即结束当前主 render pass（当前 SC 图自动达 PRESENT_SRC，
     *  随后录 PRESENT→TRANSFER_SRC barrier 合法化捕获拷贝）。液态玻璃帧中途中断用。 */
    void endRenderPass();

    /** @brief 重启主 render pass（TRANSFER_SRC→COLOR_ATTACHMENT barrier + LOAD_OP_LOAD
     *  保留主图+模板 + 复位动态状态）。直渲 swapchain 后主图=当前 SC 图 */
    void beginMainRenderPass();

    /** @brief 当前正在渲染的 SC image（backdrop 捕获源；中断段已 TRANSFER_SRC 合法化） */
    VkImage currentRenderImage() const { return swapchainImages_[currentImageIndex_]; }

    /** @brief 当前帧槽（0..kMaxFramesInFlight-1，present 后轮转；resize 中
     *  waitIdle 后归零）——staging 分槽渲染器据此对齐 fence 等待周期 */
    std::uint32_t frameIndex() const { return frameIndex_; }

private:
#if defined(KWIK_RENDER_DRM)
    // DRM surfaceless：KMS 扫描输出端 + 可导出 dma-buf 的 VkImage 环。
    // 状态全在 .cpp 的 pImpl 里——接口侧不引入 libdrm/平台窗口类型。
    // 裸指针：cxx17 快照头里 unique_ptr<不完整类型> 会在消费 TU 触发析构实例化
    struct DrmImpl;
    DrmImpl *drm_ = nullptr;
#endif
    VkFormat depthStencilFormat_ = VK_FORMAT_D24_UNORM_S8_UINT;    // 遗留未消费（depth 实际选型见 depthFormat_）
    std::function<void(VkCommandBuffer)> prePassHook_;    ///< 帧首预处理（见 setPrePassHook；渲染线程调用）
    PFN_vkGetMemoryHostPointerPropertiesEXT getHostPointerProps_ = nullptr;    ///< 宿主内存导入（未启用为空）
    VkDeviceSize hostImportAlignment_ = 0;                                     ///< 导入对齐要求
    void *nativeHandle_ = nullptr;    ///< 最近一次初始化/重绑的原生窗口句柄（surface lost 自愈用）
    VkInstance vkInstance_ = VK_NULL_HANDLE;
    VkSurfaceKHR vkSurface_ = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT debugMessenger_ = VK_NULL_HANDLE;
    VkPhysicalDevice vkPhysicalDevice_ = VK_NULL_HANDLE;
    VkDevice vkDevice_ = VK_NULL_HANDLE;
    VkQueue vkQueue_ = VK_NULL_HANDLE;
    std::uint32_t queueFamilyIndex_ = 0;
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkFormat swapchainFormat_ = VK_FORMAT_R8G8B8A8_SRGB;
    VkExtent2D swapchainExtent_ = {800, 600};
    std::vector<VkImage> swapchainImages_;
    std::vector<VkImageView> swapchainImageViews_;
    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    VkRenderPass renderPassPlain_ = VK_NULL_HANDLE;    ///< 无 depth 变体（114 depth 惰性；激活前主 pass 用）
    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    VkPipelineCache pipelineCache_ = VK_NULL_HANDLE;    ///< 管线工厂共用（§四；进程内加速派生管线创建）
    std::vector<VkCommandBuffer> commandBuffers_;
    VkBuffer vertexBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory vertexBufferMemory_ = VK_NULL_HANDLE;
    VkBuffer indexBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory indexBufferMemory_ = VK_NULL_HANDLE;
    std::vector<VkSemaphore> imageAvailableSemaphores_;    ///< 按帧槽（submit 等待，fence 保证复用安全）
    std::vector<VkSemaphore> renderFinishedSemaphores_;    ///< 按 swapchain 图像（present 等待；单图一信号量
                                                           ///< 是 spec 要求——present 未完成前不得重用）
    std::vector<VkFence> inFlightFences_;
    std::uint32_t frameIndex_ = 0;
    std::uint32_t currentImageIndex_ = 0;
    // 无持久画布：主 pass 直渲当前 SC image（每张一个 framebuffer，共享 depth view；
    // 0.2.10 SDF 裁剪后附件为 D16 纯 depth，仅 mesh 3D 消费；114 起 enable3D
    // 为 false 的窗口不建 depth——framebuffer 走 plain 变体仅色附件）
    std::vector<VkFramebuffer> scFramebuffers_;
    VkImage canvasDepthImage_ = VK_NULL_HANDLE;
    VkDeviceMemory canvasDepthMemory_ = VK_NULL_HANDLE;
    VkImageView canvasDepthView_ = VK_NULL_HANDLE;
    VkFormat depthFormat_ = VK_FORMAT_D16_UNORM;    ///< 由 createDepthImage 探测确定（D16→D32→D24S8）

    bool justRecreated_ = false;        ///< swapchain 刚重建，首个成功帧需全量重绘（旧图内容全部失效）
    bool depthEnabled_ = false;         ///< 本窗口启用 3D（initialize 入参定死；false = 不建 depth/走 plain pass）
    bool suboptimalPending_ = false;    ///< acquire/present 报告过 SUBOPTIMAL/OUT_OF_DATE，下帧重建 swapchain
                                        ///< （部分驱动尺寸不匹配时只报 SUBOPTIMAL 不报 OUT_OF_DATE，
                                        ///<   若无视会导致画面被驱动拉伸——本次拉伸 bug 的防御位）
    bool surfaceLostPending_ = false;   ///< 报告过 SURFACE_LOST：下帧销毁重建 VkSurface + swapchain 链自愈

    std::vector<Rect> accumulatedDirtyRects_;             // per-SC-image 伤害历史（陈旧区地图 H_i，物理域）
    std::vector<Rect> accumulatedDamageLogical_;          // 同上逻辑域（回放剔除带用，与清单 bounds 同系）
    std::vector<VkImageLayout> swapchainImageLayouts_;    // per-SC-image layout 追踪

    // ── [测试专用] golden image 回读 begin ──
    std::string capturePath_;                    ///< 空 = 关闭；非空 = 每帧末回读写此路径
    bool captureRecorded_ = false;               ///< 本帧命令缓冲已录回读拷贝（present 后落盘）
    VkBuffer captureBuffer_ = VK_NULL_HANDLE;    ///< host-visible 回读缓冲（按需增长，shutdown 释放）
    VkDeviceMemory captureBufferMemory_ = VK_NULL_HANDLE;
    VkDeviceSize captureBufferBytes_ = 0;

    /** @brief endFrame 内录回读命令（PRESENT→TRANSFER_SRC→copy→PRESENT，
     *  布局往返后 present 语义不变；仅 capturePath_ 非空时调用 */
    void recordCapture(VkCommandBuffer cb);
    /** @brief present 后等待本帧完成并把 captureBuffer_ 写为 PPM；返回是否成功 */
    bool writeCapture();
    void destroyCaptureBuffer();
    // ── [测试专用] golden image 回读 end ──

    /** @brief 结转伤害账本并返回本帧可画域 U 双域版本（伤害∪H_i，像素对齐、裁剪到屏内）
     *  其余图并入本帧伤害；当前图不清账（present 成功后清，重试幂等）。
     *  @return first=U 物理域，second=U 逻辑域。由 beginFrame 内调用 */
    std::pair<Rect, Rect> resolveFrameDamage(const Rect &frameDamagePhysical, const Rect &frameDamageLogical);

    bool createInstance(void *nativeHandle);
    void destroyDebugMessenger();
    bool pickPhysicalDevice();
    bool createLogicalDevice();
    bool createDepthImage();
    void destroyCanvas();
    bool createSurface(void *nativeHandle);
    bool createSwapchain(VkSwapchainKHR oldSwapchain = VK_NULL_HANDLE);
#if defined(KWIK_RENDER_DRM)
    /** @brief DRM 扫描输出图像环：linear modifier + 外部 dma-buf，导出 fd/stride/offset */
    bool createDrmImages();
#endif
    void cleanupSwapchain();
    bool createRenderPass();
    bool createScFramebuffers();
    bool createVertexBuffer();
    bool createCommandBuffers();
    bool createSyncObjects();
    /** @brief 按当前 swapchain 图像数（重）建 renderFinished 信号量
     *  present 等待的信号量在呈现完成前不得重用，故必须一图一个、
     *  以 currentImageIndex_ 索引；链重建后图像数可能变化，须同步重建 */
    bool createRenderFinishedSemaphores();
};