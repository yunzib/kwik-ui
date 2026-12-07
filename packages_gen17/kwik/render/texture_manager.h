#ifndef KWIK_RENDER_TEXTURE_MANAGER_H
#define KWIK_RENDER_TEXTURE_MANAGER_H
#include "kwik/render/backend.h"
#include "kwik/render/command.h"
#include "kwik/render/video_stream.h"
#include "kwik/std_umbrella.h"
/**
 * @brief GPU 纹理管理器（单例，按渲染后端分域）
 *
 * 多呈现：每棵 UI 树一个 RenderThread/backend，纹理按 backend 分域路由——
 * create/destroy 显式携带目标 backend（组件经根节点服务槽
 * kSvcRenderBackend 上行获取本树 backend，见 Image::uploadTexture）。
 *
 * 驻留预算：
 *   - create/destroy 按 w×h×4 记账，域内维护总字节与 LRU 时钟（最近一次
 *     录制绘制/创建）；超出 budgetBytes_ 时按 LRU 淘汰最旧、且已落地、
 *     已注册 onEvict 回调的纹理。
 *   - 淘汰只调用 backend->destroyImageTexture（渲染线程 frameNo 延迟释放
 *     通道），此后 owner 回调把组件纹理句柄复位；组件下次绘制重新解码/
 *     上传。未注册回调的纹理（G3D 贴图、流纹理别名）只记账不回收。
 *   - 宽限期（graceMs_）保护近期绘制过的纹理；0 = 不保护（测试用）。
 *
 * 使用流程:
 *   KwikRuntime::init() → instance().registerBackend(rt.backend());
 *   Image::uploadTexture() → instance().createTexture(backend, rgba, w, h, owner);
 *   Image::~Image()      → instance().destroyTexture(backend, id);
 *   KwikRuntime::teardown() → instance().destroyBackend(rt.backend());
 *                           // 只清本树域并摘键（渲染线程已先停止）
 *
 * 线程契约：除 destroyBackend 的“渲染线程已停”前置外，所有方法只在 UI
 * 线程调用；回调亦在 UI 线程同步执行，回调内不得再入本管理器。
 */

/**
 * @brief 纹理淘汰回调（owner 在 UI 线程注册；evict 时同步调用）
 *
 * ctx 为组件裸指针；组件析构必须先 destroyTexture，管理器摘表后不再回调。
 */
struct TextureOwner {
    void *ctx = nullptr;
    void (*onEvict)(void *ctx, std::uint32_t id) = nullptr;
};

class TextureManager {
public:
    /// 默认驻留预算：128 MiB（0 = 不限制）
    static constexpr std::uint64_t kDefaultBudgetBytes = 128ull * 1024 * 1024;
    /// 默认 LRU 宽限期：30s（保护近期录制绘制过的纹理）
    static constexpr std::uint64_t kDefaultEvictionGraceMs = 30000;

    /// 域内驻留快照（测试/内存曲线观测用）
    struct Stats {
        std::size_t textures = 0;       // 记账中的纹理数（含未落地/流别名）
        std::uint64_t bytes = 0;        // 按 w×h×4 记的像素字节（流别名计 0）
        std::uint64_t budgetBytes = 0;  // 当前预算（0 = 不限制）
        std::uint64_t evictions = 0;    // 本域累计淘汰次数
    };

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
     * @param owner 可选淘汰回调；注册后该纹理才可能被预算回收
     * @return 非零纹理句柄，0 表示失败
     */
    std::uint32_t createTexture(RenderBackend *backend, const std::uint8_t *rgba, std::uint32_t width,
                                std::uint32_t height, TextureOwner owner = {}) {
        if (!backend || !rgba || width == 0 || height == 0) return 0;
        auto it = domains_.find(backend);
        if (it == domains_.end()) return 0;    // 未注册域（防御）
        std::uint32_t id = backend->createImageTexture(rgba, width, height);
        if (id == 0) return 0;
        Domain &d = it->second;
        Entry e;
        e.id = id;
        e.width = width;
        e.height = height;
        e.bytes = static_cast<std::uint64_t>(width) * height * kBytesPerPixel;
        e.owner = owner;
        e.useSeq = ++d.nextUseSeq;
        e.lastUse = std::chrono::steady_clock::now();
        e.ready = false;    // 上传回执落地后才可淘汰（避免回收在途纹理）
        d.bytes += e.bytes;
        d.entries.emplace(id, e);
        evictIfOverBudget(backend, d, id);
        return id;
    }

    /**
     * @brief 创建流纹理并绑定视频流（按 backend 域路由转发）
     *
     * id 语义与销毁路径（destroyTexture）和普通纹理一致；域记账同 createTexture。
     * 后端内按 VideoStream* 共享 GPU 资源（同流多显示端各自持 id 引用计数）。
     * 流纹理字节数未知，按 0 记账且不参与淘汰（共享资源由后端引用计数管理）。
     */
    std::uint32_t createStreamTexture(RenderBackend *backend, std::shared_ptr<VideoStream> stream) {
        if (!backend || !stream) return 0;
        auto it = domains_.find(backend);
        if (it == domains_.end()) return 0;    // 未注册域（防御）
        std::uint32_t id = backend->createStreamTexture(std::move(stream));
        if (id != 0) {
            Domain &d = it->second;
            Entry e;
            e.id = id;
            e.owner = {};    // 流资源共享后端管理，不参与 LRU
            e.useSeq = ++d.nextUseSeq;
            e.lastUse = std::chrono::steady_clock::now();
            e.ready = true;
            d.entries.emplace(id, e);
        }
        return id;
    }

    /**
     * @brief 异步上传落地确认（Image 收到 Landed 回执后调用）
     *
     * 落地前纹理不参与淘汰：回执未到就回收会留下无人引用的 GPU 资源。
     */
    void markTextureReady(RenderBackend *backend, std::uint32_t id) {
        auto it = domains_.find(backend);
        if (it == domains_.end()) return;
        Domain &d = it->second;
        auto e = d.entries.find(id);
        if (e == d.entries.end()) return;
        e->second.ready = true;
        evictIfOverBudget(backend, d, id);
    }

    /**
     * @brief 录制绘制时触碰（更新 LRU 时钟；未注册 id 静默忽略）
     *
     * 只在组件 onDraw（清单录制）时调用；宽限期保护近期绘制过的纹理。
     */
    void touchTexture(RenderBackend *backend, std::uint32_t id) {
        auto it = domains_.find(backend);
        if (it == domains_.end()) return;
        Domain &d = it->second;
        auto e = d.entries.find(id);
        if (e == d.entries.end()) return;
        const auto now = std::chrono::steady_clock::now();
        e->second.useSeq = ++d.nextUseSeq;
        e->second.lastUse = now;
        // 绘制活动触发预算收敛（节流 1s）：预加载/轮播在峰值后只重绘不再
        // create 时，也能在宽限期过后淘汰不再绘制的旧纹理。
        if (budgetBytes_ != 0 && d.bytes > budgetBytes_
            && (d.lastEvictCheck.time_since_epoch().count() == 0
                || now - d.lastEvictCheck >= std::chrono::seconds(1))) {
            evictIfOverBudget(backend, d, id);
        }
    }

    /**
     * @brief 触碰流纹理（录制绘制时调用；后端帧首按触碰决定是否上传新帧）
     */
    void touchStreamTexture(RenderBackend *backend, std::uint32_t id) {
        if (backend && id != 0) backend->touchStreamTexture(id);
    }

    /**
     * @brief 丢弃未落地纹理的记账（不调用后端）
     *
     * 上传失败/同步拒收的 id 从未进后端 textures_，无需走延迟释放；
     * 只清域内记账，避免失败重试把记账表撑大。
     */
    void discardTexture(RenderBackend *backend, std::uint32_t id) {
        if (!backend || id == 0) return;
        auto it = domains_.find(backend);
        if (it == domains_.end()) return;
        auto e = it->second.entries.find(id);
        if (e == it->second.entries.end()) return;
        it->second.bytes -= e->second.bytes;
        it->second.entries.erase(e);
    }

    /**
     * @brief 销毁图像/流纹理（按所属 backend 域路由）
     *
     * 只对仍在本域记账表中的 id 立即落账并转交后端延迟释放；域已摘除
     * （teardown 后组件析构）或 id 已被预算淘汰时静默跳过——后者避免对
     * 已交给 frameNo 队列的 id 再入队一次。
     */
    void destroyTexture(RenderBackend *backend, std::uint32_t id) {
        if (!backend || id == 0) return;
        auto it = domains_.find(backend);
        if (it == domains_.end()) return;
        Domain &d = it->second;
        auto e = d.entries.find(id);
        if (e == d.entries.end()) return;
        d.bytes -= e->second.bytes;
        d.entries.erase(e);
        backend->destroyImageTexture(id);
    }

    /**
     * @brief 查询某 id 的异步上传回执（资源通道；UI 线程轮询 Image 侧调用）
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
            for (auto &[id, e] : it->second.entries) backend->destroyImageTexture(id);
            domains_.erase(it);    // 连键带纹理清场：悬空键域不再可能残留
        }
    }

    /// @brief 设置域内驻留预算（字节；0 = 不限制）。全局设置，UI 线程调用。
    void setBudgetBytes(std::uint64_t bytes) { budgetBytes_ = bytes; }
    std::uint64_t budgetBytes() const { return budgetBytes_; }
    /// @brief 设置 LRU 宽限期（ms；0 = 立即淘汰，测试用）
    void setEvictionGraceMs(std::uint64_t ms) { graceMs_ = ms; }
    std::uint64_t evictionGraceMs() const { return graceMs_; }

    /// @brief 域内驻留快照（未注册域返回全零）
    Stats stats(RenderBackend *backend) const {
        Stats s;
        s.budgetBytes = budgetBytes_;
        auto it = domains_.find(backend);
        if (it == domains_.end()) return s;
        s.textures = it->second.entries.size();
        s.bytes = it->second.bytes;
        s.evictions = it->second.evictions;
        return s;
    }

private:
    static constexpr std::uint64_t kBytesPerPixel = 4;    // RGBA8

    struct Entry {
        std::uint32_t id = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint64_t bytes = 0;
        std::uint64_t useSeq = 0;    // LRU 时钟（域内单调递增）
        std::chrono::steady_clock::time_point lastUse{};
        bool ready = false;          // 上传回执落地标记（false = 不参与淘汰）
        TextureOwner owner{};
    };
    struct Domain {
        std::unordered_map<std::uint32_t, Entry> entries;
        std::uint64_t bytes = 0;
        std::uint64_t evictions = 0;
        std::uint64_t nextUseSeq = 0;
        std::chrono::steady_clock::time_point lastEvictCheck{};    // 触屏热点收敛节流
    };

    TextureManager() = default;

    /**
     * @brief 域内超预算时按 LRU 淘汰（protectId 不参与本轮，防刚落地纹理自杀）
     *
     * 只回收“已落地 + 注册了 onEvict”的纹理；无人认领的尾部（G3D/流）
     * 允许域暂时超预算，不误杀。回调内不得再入本管理器。
     */
    void evictIfOverBudget(RenderBackend *backend, Domain &d, std::uint32_t protectId) {
        if (budgetBytes_ == 0) return;
        const auto now = std::chrono::steady_clock::now();
        d.lastEvictCheck = now;
        if (d.bytes <= budgetBytes_) return;
        const auto grace = std::chrono::milliseconds(graceMs_);
        while (d.bytes > budgetBytes_) {
            Entry *victim = nullptr;
            for (auto &[id, e] : d.entries) {
                if (id == protectId || !e.ready || !e.owner.onEvict) continue;
                if (now - e.lastUse < grace) continue;
                if (!victim || e.useSeq < victim->useSeq) victim = &e;
            }
            if (!victim) return;    // 无可回收项：允许暂时超预算
            const std::uint32_t vid = victim->id;
            const TextureOwner owner = victim->owner;
            d.bytes -= victim->bytes;
            d.entries.erase(vid);
            ++d.evictions;
            backend->destroyImageTexture(vid);    // 复用 frameNo 延迟释放通道
            owner.onEvict(owner.ctx, vid);
        }
    }

    std::unordered_map<RenderBackend *, Domain> domains_;    // backend → 域记账
    std::uint64_t budgetBytes_ = kDefaultBudgetBytes;
    std::uint64_t graceMs_ = kDefaultEvictionGraceMs;
};
#endif // KWIK_RENDER_TEXTURE_MANAGER_H
