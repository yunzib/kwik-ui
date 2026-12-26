#ifndef KWIK_ELEMENT_ANIMATION_ANIMATOR_H
#define KWIK_ELEMENT_ANIMATION_ANIMATOR_H

#include "kwik/element/animation/easing.h"
#include "kwik/core/types.h"

#include "kwik/std_umbrella.h"

/**
 * @brief 动画完成回调类型
 *
 *  当动画自然结束或被 stop() 打断时调用。
 *  参数 AnimationResult::completed:
 *    - true  动画自然结束
 *    - false 被 stop() 打断
 */
using AnimationCallback = std::function<void(const AnimationResult &)>;


/**
 * @brief 单属性动画状态机
 *
 *  对标 LVGL 的 lv_anim_t 结构体 + 内部动画引擎。
 *  每个 ActiveAnimation 对应一个 (target, prop) 对，
 *  负责驱动该属性从 from 到 to（或沿关键帧路径）的插值过程。
 *
 *  状态转移:
 *    Pending ──(delay 结束)──→ Running ──(local >= 1.0, loop 结束)──→ Finished
 *      ↑                          │  ↑                                    │
 *      │                          │  └──(local >= 1.0, 继续循环)───────────┘
 *      │                          │
 *      └──(pause后 resume)────────┘
 *      Running ──(pause())──→ Paused ──(resume())──→ Running
 */
struct ActiveAnimation {
    /// 动画唯一标识（由 AnimationEngine 分配）
    std::uint64_t id = 0;

    /// 目标控件 ID（用于 stopByView / hasActiveAnimation 查询）
    std::string viewId;

    /// 属性标识
    PropId prop = kPropInvalid;

    /// ── 关键帧数据 ──
    /// 单段模式: keyframes.size() == 2, keyframes[0] 为 from, keyframes[1] 为 to
    /// 多段模式: keyframes.size() > 2, keyframes[i].t 定义时间位置
    std::vector<Keyframe> keyframes;

    /// 当前正在处理的段索引 [0, keyframes.size() - 2]
    int currentSegment = 0;

    /// ── 时间控制 ──
    double startTime = 0.0;       ///< steady_clock 绝对时间（秒）：时间轴起点
    double pauseOffset = 0.0;     ///< 累计暂停/时间平移量（elapsed = now - startTime - pauseOffset）
    double pauseStartTime = 0.0;  ///< 进入暂停的时刻（Paused 时冻结 elapsed 与进度）
    double delay = 0.0;           ///< 延迟（秒，仅首轮等待）
    double duration = 0.3;        ///< 总时长（秒）

    /// ── 缓动 ──
    EasingConfig easing;             ///< 正向缓动曲线
    EasingConfig reverseEasing{};    ///< 反向缓动曲线（空 = 使用 easing 镜像）

    /// ── 循环 ──
    int loopCount = 1;      ///< 循环次数（0 = 无限）
    int currentLoop = 0;    ///< 已完成循环次数

    /// ── 方向 ──
    AnimDirection direction = AnimDirection::Forward;
    bool isReversing = false;    ///< Alternate 模式下当前是否处于反向段

    /// ── 状态 ──
    enum State : std::uint8_t { Pending, Running, Paused, Finished };
    State state = Pending;

    /// 目标 View 指针（void* 避免模块循环依赖，实现中 static_cast<View*>）
    void* target_ = nullptr;

    /// 动画完成回调（Promise resolve / 链式调用）
    AnimationCallback onComplete;

    // ──────────────────────────────────
    // 方法声明
    // ──────────────────────────────────

    /**
     * @brief 推进动画一帧
     * @param now 当前绝对时间戳（steady_clock 秒）
     * @return true = 本帧值有变化（需要 markDirty）
     *
     * 实现逻辑：
     * 1. 若 state != Running → 跳过（tick 不做任何事，直接返回 false）
     * 2. 计算 elapsed = now - startTime - pauseOffset
     * 3. 若 elapsed < delay → 返回 false（仍在延迟等待期）
     * 4. 计算 local = (elapsed - delay) / duration
     * 5. 根据方向确定使用的 easing 和 from/to 对
     * 6. applyEasing(local, cfg) → easedT
     * 7. lerpProp(from, to, easedT) → 通过 target_ 调用 applyAnimationFrame
     * 8. 若 local >= 1.0 → 处理循环 / 完成逻辑
     */
    bool tick(double now);

    /**
     * @brief 暂停动画（保持当前值，冻结时间；Pending 延迟期同样冻结）
     */
    void pause();

    /**
     * @brief 从暂停恢复（从暂停时的进度继续，不重置时间轴）
     */
    void resume();

    /**
     * @brief 跳转到指定进度并立即写入该进度对应的属性值
     * @param progress [0, 1]，越界自动 clamp；后续 tick 从该位置继续
     *
     *  Finished 状态忽略（不复活已结束动画）；Paused 状态跳转后仍保持
     *  暂停，resume 时从新位置继续。
     */
    void seek(float progress);

    /**
     * @brief 改变播放方向
     * @param dir 新方向
     */
    void setDirection(AnimDirection dir);

    /**
     * @brief 当前进度 [0, 1]
     */
    float progress() const;
};
#endif // KWIK_ELEMENT_ANIMATION_ANIMATOR_H
