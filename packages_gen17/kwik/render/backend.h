#ifndef KWIK_RENDER_BACKEND_H
#define KWIK_RENDER_BACKEND_H

#include "kwik/core/types.h"
#include "kwik/render/command.h"
#include "kwik/render/video_stream.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/platform/window.h"
#include "kwik/core/path.h"

#include "kwik/std_umbrella.h"

/**
 * @brief 渲染后端类型枚举
 */
enum class BackendType {
    Software,    // CPU软件渲染（占位，未实现）
    Vulkan,      // Vulkan 图形 API（主线默认）
    OpenGL,      // 桌面 OpenGL 3.3 Core（Win32 WGL / Linux EGL-OpenGL）
    OpenGLES,    // OpenGL ES 3.0（Linux 嵌入式 EGL/GLES）
    Metal        // Metal 图形 API (macOS/iOS，占位)
};

/**
 * @brief 构建期默认渲染后端（确定的具体后端）
 *
 * 多后端同构建时默认 Vulkan；仅编译一个后端时返回该后端；不做运行时探测/回退。
 * 显式指定后端：RunConfig.backend / RenderThreadConfig.backendType / KWIK_RENDER_BACKEND。
 */
BackendType defaultBackendType();

/**
 * @brief 渲染后端抽象基类
 *
 * 定义不同图形API后端的统一接口，支持运行时切换
 */
class RenderBackend {
public:
    virtual ~RenderBackend() = default;

    /** @brief 初始化渲染后端
     *  @param nativeHandle 原生窗口句柄
     *  @param enable3D 本窗口是否使用 3D mesh（114 静态声明）：false（默认）
     *         = 不建全屏 depth 附件、无 depth 变体帧缓冲，drawMesh 为
     *         no-op（省 4.6M @1920×1200）；true = 建 depth 全链。启动定死
     *  @param width  客户区物理宽（swapchain 初始 extent；0 = 后端自行探测）
     *  @param height 客户区物理高（Wayland currentExtent 未定义时的必要输入）
     */
    virtual bool initialize(void *nativeHandle, bool enable3D = false, int width = 0, int height = 0) = 0;
    virtual void shutdown() = 0;
    virtual bool resize(int width, int height) = 0;

    /** @brief 释放图形 surface（移动端切后台/挂起；设备/管线/纹理保留）
     *
     * 与 shutdown 不同：只销毁 surface 绑定的 swapchain/帧缓冲/VkSurface，
     * 保留下层 instance/device/队列/管线/纹理。默认空实现——桌面平台
     * 不产生 surface 失效事件。 */
    virtual void releaseSurface() {}

    /** @brief 用新原生窗口重建 surface（回前台/窗口重建）
     *  @param nativeHandle 新原生窗口句柄（ANativeWindow* / OHNativeWindow*）
     *  @return 成功=true（调用方恢复渲染）
     *
     * 由 releaseSurface 之后的同一渲染线程调用；默认返回 false（不支持） */
    virtual bool rebindSurface(void *nativeHandle, int width, int height) {
        (void)nativeHandle;
        (void)width;
        (void)height;
        return false;
    }

    /**
     * @brief 开始一帧渲染（直渲 swapchain，无持久画布）
     *
     * 后端内部结转 per-image 伤害账本并计算本帧可画域
     * U = 本帧伤害 ∪ 该 image 历史脏区（陈旧区必须实际重绘，不只是框住），
     * renderArea/scissor = U 物理域；回放剔除须用 U 逻辑域（经出口返回）。
     * @param dirtyRectPhysical 本帧伤害（物理像素，玻璃扩带后）
     * @param dirtyRectLogical 本帧伤害（逻辑坐标，与清单 bounds 同系）
     * @param outDrawablePhysical [out] 可画域 U 物理域
     * @param outDrawableLogical [out] 可画域 U 逻辑域（回放剔除带）
     */
    virtual bool beginFrame(const Rect &dirtyRectPhysical, const Rect &dirtyRectLogical,
                            Rect &outDrawablePhysical, Rect &outDrawableLogical) = 0;

    /** @brief 结束一帧渲染 */
    virtual void endFrame() = 0;

    /** @brief 呈现当前帧到窗口 */
    virtual bool present() = 0;

    virtual void drawGlyph(const DrawGlyphCmd &cmd) = 0;    // cmd 内含 Transform2D t

    /** @brief 清空画布 */
    virtual void clear(const Color &color) = 0;

    /**
     * @brief 填充矩形
     * @param rect 矩形区域（逻辑坐标）
     * @param color 填充颜色
     * @param mode  混合模式（SrcOver / SrcCopy）
     * @param t     2D 变换矩阵（GPU 端变换）
     */
    virtual void fillRect(const Rect &rect, const Color &color, BlendMode mode, const Transform2D &t) = 0;

    /** @brief 填充圆角矩形（逻辑坐标 + 矩阵） */
    virtual void fillRoundedRect(const Rect &rect, float radius, const Color &color, const Gradient &gradient,
                                 const Transform2D &t) = 0;

    /** @brief 线段胶囊描边（cmd 内含矩阵） */
    virtual void drawSegment(const DrawSegmentCmd &cmd) = 0;

    /** @brief 描边圆角矩形（逻辑坐标 + 矩阵） */
    virtual void strokeRoundedRect(const Rect &rect, float radius, const Color &color, float strokeWidth,
                                   const Transform2D &t) = 0;

    /** @brief 绘制阴影（逻辑坐标 + 矩阵） */
    virtual void drawShadow(const Rect &rect, float radius, const Shadow &shadow, const Transform2D &t) = 0;

    /** @brief 绘制图像（cmd 内含矩阵） */
    virtual void drawImage(const DrawImageCmd &cmd) = 0;

    /**
     * @brief 绘制 AA 三角形列表（可附加 Sweep 渐变）
     * @param sweep 非空时启用扫描渐变（color0=cmd.color 起点色，color1=终点色）
     */
    virtual void fillTriangles(const FillTrianglesCmd &cmd, const AAVertex *vertices,
                               const SweepGrad *sweep = nullptr) = 0;

    /**
     * @brief 绘制 SDF 圆环（梯度弧带 + 圆/平头端帽，quad 由后端内部生成）
     * @param cmd 圆环参数（本地逻辑坐标，渐变/端帽语义同 SweepGradient）
     */
    virtual void fillRing(const FillRingCmd &cmd) = 0;

    /** @brief 绘制 3D 网格（对象空间 MVP，无 2D 矩阵） */
    virtual void drawMesh(const DrawMeshCmd &cmd, const Vertex3D *vertices) = 0;

    /**
     * @brief 液态玻璃 backdrop 特效（多 pass effect 的语义接口，§四）
     *
     * 对 captureBox 内【已绘制内容】整体施加高斯模糊（σ = radius × scale 屏幕像素），
     * 连同可选折射/高光按 rect + cornerRadius 圆角合成回画布。
     * 契约：按命令流顺序生效——此前绘制的内容参与捕获，此后绘制叠加其上；
     * 实现手段（GPU 中断渲染 pass 离屏模糊 / CPU 直读画布卷积）由后端自决，
     * 对上层不可见。半径换算、伤害带扩展等录制期语义见 BackdropBlurCmd。
     */
    virtual void backdropBlur(const BackdropBlurCmd &cmd) = 0;

    /**
     * @brief 结构变化通知（§四 effect 抽象收口）：UI 树结构重建后由渲染线程调用，
     *        后端应丢弃任何跨帧/基于内容指纹的缓存（其后所有命令按新内容处理）。
     *        默认无操作——无跨帧缓存的后端无需实现。
     */
    virtual void invalidateCaches() {}

    /**
     * @brief 绑定本后端所属窗口的文本域（语义化解绑/绑定入口）
     *
     * 渲染线程在后端初始化成功后显式调用；字形图集上传只消费该域的上传队列，
     * 不依赖 UI 线程的线程局部作用域。默认无操作（无字形管线的后端无需实现）。
     */
    virtual void bindTextDomain(TextRenderPipeline *pipeline) { (void)pipeline; }

    /** @brief 解绑文本域（渲染线程停机/后端销毁前显式调用；只清理自身域绑定） */
    virtual void unbindTextDomain() {}

    /**
     * @brief 创建图像纹理（资源通道）：id 同步返回、可立即用于绘制引用；
     *         实际 GPU 上传由后端在渲染线程帧首批量执行（同帧录制同帧可用，
     *         未就绪 id 的绘制命令当帧跳过）。调用返回不代表上传完成
     */
    virtual std::uint32_t createImageTexture(const std::uint8_t *rgba, std::uint32_t width, std::uint32_t height) = 0;
    /**
     * @brief 销毁图像纹理（资源通道）：id 即失效（后续绘制不再命中）；
     *         实际释放由后端延迟到在飞帧引用全部结束后，调用方线程不阻塞
     */
    virtual void destroyImageTexture(std::uint32_t id) = 0;

    /**
     * @brief 创建流纹理（资源通道，V1 推流）：绑定一路 VideoStream 持续取最新帧
     *        上传 GPU；id 同步返回、可立即用于绘制引用（首帧上传后可见）。
     *        后端按流共享 GPU 资源并引用计数，销毁同 destroyImageTexture
     *        （同流多显示端各自持 id，计数归零才真释放）。
     *        默认返回 0 = 本后端不支持流纹理（调用方按无纹理占位处理）。
     */
    virtual std::uint32_t createStreamTexture(std::shared_ptr<VideoStream> stream) {
        (void)stream;
        return 0;
    }

    /**
     * @brief 触碰流纹理（UI 线程录制该 id 的绘制命令时调用）：标记"本帧将
     *        绘制"，后端帧首据此决定是否上传新帧——不可见（未录制）的显示端
     *        不触碰、不上传。默认无操作。
     */
    virtual void touchStreamTexture(std::uint32_t id) { (void)id; }

    /**
     * @brief 图像纹理异步上传回执状态（UI 线程查询用，资源通道）
     */
    enum class TextureUploadStatus {
        Pending,    ///< 在途（已入队，渲染线程尚未处理或无回执）
        Landed,     ///< 已落地（纹理已可绘制，源像素可释放）
        Failed,     ///< 上传失败（id 作废，需调用方复用源像素重新入队）
    };

    /**
     * @brief 查询某 id 的异步上传结果（UI 线程轮询，资源通道回执）
     *
     * 命中即摘除：同一 id 的终态回执只被领取一次，重复查询退化为 Pending
     * （调用方应自己记住终态）。默认 Landed——同步创建的后端没有异步回执
     * 通道，createImageTexture 返回非零即已上传完成。
     */
    virtual TextureUploadStatus imageTextureResult(std::uint32_t id) {
        (void)id;
        return TextureUploadStatus::Landed;
    }

    /**
     * @brief 推入圆角矩形裁剪（局部坐标 + 矩阵，stencil 掩码旋转裁剪；clipRect 为物理 AABB 供 scissor）
     */
    virtual void pushClipRoundedRect(const Rect &rect, float radius, const Transform2D &t, const Rect &clipRect) = 0;

    /**
     * @brief 弹出最近一次 clip（PopClipCmd 回放时调用）
     */
    virtual void popState() = 0;

    virtual BackendType getType() const = 0;
    virtual int getWidth() const = 0;
    virtual int getHeight() const = 0;
};
#endif // KWIK_RENDER_BACKEND_H
