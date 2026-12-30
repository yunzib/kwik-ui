#ifndef KWIK_ELEMENT_ANIMATION_ANIMATION_ENGINE_H
#define KWIK_ELEMENT_ANIMATION_ANIMATION_ENGINE_H

#include "kwik/element/animation/animator.h"
#include "kwik/element/animation/easing.h"
#include "kwik/core/types.h"

#include "kwik/std_umbrella.h"

// ═══════════════════════════════════════════════════════════════════════════
// AnimationHandle — 单属性动画控制句柄
// ═══════════════════════════════════════════════════════════════════════════

/** @brief 该属性动画是否会触发布局重排（查 PropMeta::flags 的 Layout 标志）
 *
 *  原 kLayoutProps 独立集合已并入 PropMeta（双源消除）；单测改为
 *  布局属性行为锁（钉死 10 个属性名），见 test/unit/core_tests.cpp */
bool animationPropAffectsLayout(PropId prop);

/**
 * @brief 单属性动画句柄 — 纯 token（单向依赖：零依赖值类型）
 *
 *  由 AnimationEngine::start() 返回。仅持有动画 ID，不持引擎引用、
 *  不提供方法——一切操作在 AnimationEngine 上（engine.pause(h.id)）。
 *  轻量值类型（8 字节），可自由拷贝。同 std::thread::id 模式。
 */
struct AnimationHandle {
    std::uint64_t id = 0;
};

// ═══════════════════════════════════════════════════════════════════════════
// AnimationGroup — 多属性动画组句柄（纯 token）
// ═══════════════════════════════════════════════════════════════════════════

/**
 * @brief 多属性动画组句柄 — 纯 token（单向依赖：零依赖值类型）
 *
 *  由 AnimationEngine::startMulti() 返回。仅持有组 ID，
 *  组操作（暂停/恢复/停止/跳转）经 AnimationEngine 的 *Group 方法。
 */
struct AnimationGroup {
    std::uint64_t id = 0;
};

// ═══════════════════════════════════════════════════════════════════════════
// AnimationEngine — 全局动画管理器（对标 LVGL 的 lv_anim 系统）
// ═══════════════════════════════════════════════════════════════════════════

/**
 * @brief 全局单例动画引擎
 *
 *  职责：
 *    1. 持有所有活跃动画（std::vector<unique_ptr<ActiveAnimation>>）
 *    2. 每帧 update() 驱动 tick
 *    3. 管理动画生命周期（启动 / 停止 / 清理 Finished）
 *    4. 维护动画组（group → animIds 映射）
 *    5. 提供查询接口（isActive / hasLayoutAnimation）
 *
 *  线程安全：无。所有方法必须在主线程调用。
 *
 *  对标 LVGL：
 *    start()        ≈ lv_anim_start()
 *    stopAllTarget() ≈ lv_anim_del(obj, NULL)
 *    update()       ≈ lv_anim_handler()（LVGL 内部定时器驱动）
 */
class AnimationEngine {
public:
    // 多呈现（S2-2）：每棵 UI 树一份（KwikRuntime 成员 animations_），
    // 组件/bridge 经根节点服务槽 kSvcAnimEngine 上行获取
    AnimationEngine() = default;

    // ────────── 启动 ──────────

    /**
     * @brief 启动单属性动画
     *
     * 对标 LVGL 的 lv_anim_start()：拷贝 desc 中数据到堆分配的
     * ActiveAnimation，返回控制句柄。
     *
     * @param viewId 目标控件 ID
     * @param desc   动画描述（from / to / keyframes / duration / easing 等）
     * @param root   视图树根节点（用于解析 target_，可空）
     * @return AnimationHandle — 可用于暂停/恢复/停止/查询
     *
     * 若 desc.prop 上已有活跃动画 → 先 stop 旧动画再启动新的（自动打断）
     */
    AnimationHandle start(const std::string& viewId, const AnimationDesc& desc, void* root = nullptr);

    /**
     * @brief 启动 Batch 动画并返回组句柄
     *
     *  所有 descs 中的动画同步启动（共享 startTime = now）。
     *
     * @param descs      动画描述列表
     * @param onComplete 全部完成时的回调（所有动画 Finished）
     * @param root       视图树根节点（用于解析 target_，可空）
     * @return AnimationGroup — 可用于整组控制
     */
    AnimationGroup startMulti(const std::vector<AnimationDesc> &descs, AnimationCallback onComplete = {}, void* root = nullptr);

    // ────────── 控制 ──────────

    void pause(std::uint64_t id);
    void resume(std::uint64_t id);
    void stop(std::uint64_t id, bool complete = true);
    void seek(std::uint64_t id, float progress);
    void setDirection(std::uint64_t id, AnimDirection dir);

    // ────────── 批量停止 ──────────

    /**
     * @brief 停止指定组内所有动画
     */
    void stopAllGroup(std::uint64_t groupId);

    // ────────── 组操作（AnimationGroup token 的方法面，纯转发）──────────

    /** @brief 暂停整组（组内所有动画） */
    void pauseGroup(std::uint64_t groupId);
    /** @brief 恢复整组（从各自暂停进度继续） */
    void resumeGroup(std::uint64_t groupId);
    /** @brief 整组跳转到指定进度 */
    void seekGroup(std::uint64_t groupId, float progress);
    /** @brief 整组改变播放方向 */
    void setDirectionGroup(std::uint64_t groupId, AnimDirection dir);
    /** @brief 组内是否有活跃动画 */
    bool groupRunning(std::uint64_t groupId) const;
    /** @brief 组进度（组内首动画，粗略估计） */
    float groupProgress(std::uint64_t groupId);

    /**
     * @brief 停止所有动画（rebuildTree 前调用）
     */
    void stopAll();

    /**
     * @brief 停止指定 View 的所有动画
     * @param viewId 目标控件 ID
     */
    void stopByView(const std::string& viewId);

    /**
     * @brief 按目标指针停止动画（~View 反注册用）
     * @param target ActiveAnimation::target_ 缓存的 View 指针
     *
     * 与 stopByView 的 viewId 匹配不同：id 可能为空/中途变更，指针匹配
     * 精确。目标即将析构，不写期末值（writeFinal 会经 target 写属性），
     * onComplete 照常以 completed=false 触发（Promise 不悬挂）。
     */
    void stopByTarget(const void* target);

    /**
     * @brief 停止指定 View 指定属性的动画
     * @param viewId 目标控件 ID
     * @param prop   目标属性
     */
    void stopByViewAndProp(const std::string& viewId, PropId prop);

    // ────────── 查询 ──────────

    /**
     * @brief 查询指定动画是否活跃
     */
    bool isActive(std::uint64_t id) const;

    /**
     * @brief 是否有布局属性（width/height/padding/margin）在动画中
     *
     * 主循环中每帧检测 → 触发 relayoutTree()
     */
    bool hasLayoutAnimation() const;

    /**
     * @brief 查询指定 View 是否有活跃动画
     * @param viewId 目标控件 ID
     * @return true 有活跃动画
     */
    bool hasActiveAnimation(const std::string& viewId) const;

    /**
     * @brief 查询指定 View 指定属性是否有活跃动画
     * @param viewId 目标控件 ID
     * @param prop   目标属性
     * @return true 有活跃动画
     */
    bool hasActiveAnimation(const std::string& viewId, PropId prop) const;

    /**
     * @brief 距下次需要推进动画的毫秒数（主循环 idle 阻塞用）
     * @return 0=有 Running 动画需立即出帧；>0=Pending 动画距 delay 到期；
     *         -1=无活跃动画（Paused/Finished 不产生唤醒）
     */
    std::int64_t nextDelayMs(double realtimeSec) const;

    // ────────── 驱动 ──────────

    /**
     * @brief 每帧推进所有活跃动画（由 Application::run 主循环调用）
     * @param realtimeSec steady_clock::now() 的秒数
     */
    void update(double realtimeSec, void* root);

    /**
     * @brief 查找指定 ID 的动画（供句柄类使用）
     */
    auto findAnim(std::uint64_t id) {
        return std::find_if(animations_.begin(), animations_.end(), [id](auto &a) { return a->id == id; });
    }
    auto begin() { return animations_.begin(); }
    auto end() { return animations_.end(); }

private:
    /** @brief 启动动画（目标已解析为 View*，void* 保持引擎对 element 零依赖）：
     *  start 与 startMulti 共用；后者按 viewId 批量缓存一次 findById */
    AnimationHandle startResolved(const std::string& viewId, const AnimationDesc& desc, void* target);

    std::vector<std::unique_ptr<ActiveAnimation>> animations_;
    std::uint64_t nextId_ = 1;

    // groupId → { animId... }
    std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> groups_;
    // groupId → 完成回调
    std::unordered_map<std::uint64_t, AnimationCallback> groupCallbacks_;
    // groupId → 是否全部成员自然完成（任一被 stop/打断即 false）
    std::unordered_map<std::uint64_t, bool> groupAllCompleted_;
    // animId → groupId（反向索引，O(1) 查找组）
    std::unordered_map<std::uint64_t, std::uint64_t> animToGroup_;
};
#endif // KWIK_ELEMENT_ANIMATION_ANIMATION_ENGINE_H
