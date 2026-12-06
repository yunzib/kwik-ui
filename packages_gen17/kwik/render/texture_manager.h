#ifndef KWIK_RENDER_TEXTURE_MANAGER_H
#define KWIK_RENDER_TEXTURE_MANAGER_H
#include "kwik/render/backend.h"
#include "kwik/render/command.h"
#include "kwik/render/video_stream.h"
#include "kwik/std_umbrella.h"
/**
 * @brief GPU 纹理管理器（单例，按渲染后端分域）
 *
 * 多呈现（清单 §十四）：每棵 UI 树一个 RenderThread/backend，纹理按
 * backend 分域路由——create/destroy 显式携带目标 backend（组件经根节点
 * 服务槽 kSvcRenderBackend 上行获取本树 backend，见 Image::uploadTexture）。
 *
 * 使用流程:
 *   KwikRuntime::init() → instance().registerBackend(rt.backend());
 *   Image::uploadTexture() → instance().createTexture(backend, rgba, w, h);
 *   Image::~Image()      → instance().destroyTexture(backend, id);
 *   KwikRuntime::teardown() → instance().destroyBackend(rt.backend());
 *                           // 只清本树域并摘键（渲染线程已先停止）
 */
class TextureManager {
public:
    static TextureManager &instance() {
        static TextureManager mgr;
        return mgr;
    }
    /**
     * @brief 注册渲染后端域（每棵 UI 树的 KwikRuntime::init 调用；
     *        重复注册同一 backend 幂等）
     */
    void registerBackend(RenderBackend *backend) {
        if (backend) domains_.try_emplace(backend);
    }

    /**
     * @brief 创建图像纹理并上传 RGBA 像素到 GPU（目标 backend 域内记账）
     * @return 非零纹理句柄，0 表示失败
     */
    std::uint32_t createTexture(RenderBackend *backend, const std::uint8_t *rgba, std::uint32_t width, std::uint32_t height) {
        if (!backend || !rgba || width == 0 || height == 0) return 0;
        auto it = domains_.find(backend);
        if (it == domains_.end()) return 0;    // 未注册域（防御）
        std::uint32_t id = backend->createImageTexture(rgba, width, height);
        if (id != 0) {
            it->second.push_back(id);
        }
        return id;
    }

    /**
     * @brief 创建流纹理并绑定视频流（按 backend 域路由转发）
     *
     * id 语义与销毁路径（destroyTexture）和普通纹理一致；域记账同 createTexture。
     * 后端内按 VideoStream* 共享 GPU 资源（同流多显示端各自持 id 引用计数）。
     */
    std::uint32_t createStreamTexture(RenderBackend *backend, std::shared_ptr<VideoStream> stream) {
        if (!backend || !stream) return 0;
        auto it = domains_.find(backend);
        if (it == domains_.end()) return 0;    // 未注册域（防御）
        std::uint32_t id = backend->createStreamTexture(std::move(stream));
        if (id != 0) {
            it->second.push_back(id);
        }
        return id;
    }

    /**
     * @brief 触碰流纹理（录制绘制时调用；后端帧首按触碰决定是否上传新帧）
     */
    void touchStreamTexture(RenderBackend *backend, std::uint32_t id) {
        if (backend && id != 0) backend->touchStreamTexture(id);
    }

    /**
     * @brief 销毁图像纹理（按所属 backend 域路由）
     */
    void destroyTexture(RenderBackend *backend, std::uint32_t id) {
        if (!backend || id == 0) return;
        backend->destroyImageTexture(id);
        if (auto it = domains_.find(backend); it != domains_.end()) {
            auto &ids = it->second;
            ids.erase(std::remove(ids.begin(), ids.end(), id), ids.end());
        }
    }

    /**
     * @brief 查询某 id 的异步上传回执（17 号资源通道；UI 线程轮询 Image 侧调用）
     *
     * 直通转发 backend->imageTextureResult（命中即摘除该 id 回执——
     * 回执单次领取，重复查询返回 Pending，调用方须自持终态）。
     */
    RenderBackend::TextureUploadStatus pollTextureResult(RenderBackend *backend, std::uint32_t id) {
        if (!backend) return RenderBackend::TextureUploadStatus::Pending;    // 后端未知（防御）
        return backend->imageTextureResult(id);
    }

    /**
     * @brief 销毁指定域的全部纹理并摘除该域（每棵 UI 树 teardown 时调用）
     *
     * 只清本树域：原 destroyAll 遍历全部域，多树下会静默销毁他树活跃
     * 纹理（别窗 Image 的 textureId_ 仍非零，绘制 find 落空整页丢图），
     * 且从本树 UI 线程直接触碰他树仍在运行的渲染线程；域键以裸 backend
     * 指针为键，不摘则后关闭的树 teardown 再遍历到悬空键域。
     * @param backend 本树渲染后端。前置：本树渲染线程已 stop（teardown ①
     *                先停线程）——直接销毁无在飞帧引用风险
     */
    void destroyBackend(RenderBackend *backend) {
        if (!backend) return;
        if (auto it = domains_.find(backend); it != domains_.end()) {
            for (std::uint32_t id : it->second) backend->destroyImageTexture(id);
            domains_.erase(it);    // 连键带纹理清场：悬空键域不再可能残留
        }
    }
private:
    TextureManager() = default;
    std::unordered_map<RenderBackend *, std::vector<std::uint32_t>> domains_;    // backend → 活跃纹理 id
};
#endif // KWIK_RENDER_TEXTURE_MANAGER_H
