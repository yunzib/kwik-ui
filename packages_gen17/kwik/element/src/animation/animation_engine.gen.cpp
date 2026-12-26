
#include "kwik/element/animation/animation_engine.h"

#include "kwik/element/animation/animator.h"
#include "kwik/element/animation/easing.h"
#include "kwik/core/types.h"
#include "kwik/core/log.h"
#include "kwik/core/prop_meta.h"
#include "kwik/element/view.h"

#include "kwik/std_umbrella.h"

#include "kwik/compat.h"    // kwik::erase_if（须在 import std 之后）

// ═══════════════════════════════════════════════════════════════════════════
// 内部工具
// ═══════════════════════════════════════════════════════════════════════════

namespace {

// 布局属性判定统一走 PropMeta::flags（原 kLayoutProps 集合已并入 meta 条目，
// 双源消除；行为锁见 test/unit/core_tests.cpp 布局属性行为锁）

// 获取当前时间戳（秒）
double nowSec() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

/// 标记动画为已结束
void finish(ActiveAnimation &anim) {
    anim.state = ActiveAnimation::Finished;
}

void stopAnim(ActiveAnimation &anim, bool writeFinal) {
    if (anim.state == ActiveAnimation::Finished) return;
    if (writeFinal && anim.target_) {
        auto* v = static_cast<View*>(anim.target_);
        if (v) {
            TypedProp finalValue = anim.isReversing
                ? anim.keyframes[0].value : anim.keyframes.back().value;
            v->applyAnimationFrame(anim.prop, finalValue);
        }
    }
    anim.state = ActiveAnimation::Finished;
    if (anim.onComplete) { anim.onComplete(AnimationResult{/*completed*/ false}); }
}

/// 通知组完成（如果组内所有动画都已完成）
void notifyGroupComplete(AnimationEngine &engine, std::uint64_t groupId,
                         std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> &groups,
                         std::unordered_map<std::uint64_t, AnimationCallback> &callbacks,
                         const std::vector<std::unique_ptr<ActiveAnimation>> &anims) {
    auto git = groups.find(groupId);
    if (git == groups.end()) return;

    // 检查组内是否还有活跃动画
    for (auto id : git->second) {
        auto it = std::find_if(anims.begin(), anims.end(),
                               [id](auto &a) { return a->id == id && a->state != ActiveAnimation::Finished; });
        if (it != anims.end()) return;    // 还有未完成的
    }

    // 所有完成 → 先摘除组条目与回调，最后触发回调。原版只清 callbacks，
    // groups_ 条目永久残留 = 每次 startMulti 泄漏一个 map 节点 + vector；
    // 且"先触发回调再 erase"在回调内 startMulti（带 onComplete）重入时，
    // 插入会使 erase 所持迭代器因 rehash 失效（UB）——摘除提前、回调殿后。
    // 组条目擦除对外零行为差：完成后成员动画本就被 erase_if 删除，组操作
    // （pause/seek/stop 等）对陈旧条目本就是 findAnim 落空的 no-op
    groups.erase(git);
    AnimationCallback cb;
    if (auto cit = callbacks.find(groupId); cit != callbacks.end()) {
        cb = std::move(cit->second);
        callbacks.erase(cit);
    }
    if (cb) { cb(AnimationResult{/*completed*/ true}); }
}

}    // anonymous namespace

bool animationPropAffectsLayout(PropId prop) { return getPropMeta(prop).flags & PropFlags::Layout; }    // 外部链接:导出符号(见 .cppm 声明)

// ═══════════════════════════════════════════════════════════════════════════
// AnimationHandle
// ═══════════════════════════════════════════════════════════════════════════

// Handle/Group 已纯 token 化（S2-2 单向依赖修正）：不持引擎引用、无方法。
// 单动画操作直接用 engine.pause(id)/stop(id)/...（Engine 本有），组操作见下。

// ═══════════════════════════════════════════════════════════════════════════
// AnimationGroup
// ═══════════════════════════════════════════════════════════════════════════

// ── 组操作（原 AnimationGroup 方法平移为 Engine 成员，token.id 入参）──

void AnimationEngine::pauseGroup(std::uint64_t groupId) {
    auto git = groups_.find(groupId);
    if (git == groups_.end()) return;
    for (auto id : git->second) pause(id);
}
void AnimationEngine::resumeGroup(std::uint64_t groupId) {
    auto git = groups_.find(groupId);
    if (git == groups_.end()) return;
    for (auto id : git->second) resume(id);
}
void AnimationEngine::seekGroup(std::uint64_t groupId, float p) {
    auto git = groups_.find(groupId);
    if (git == groups_.end()) return;
    for (auto id : git->second) seek(id, p);
}
void AnimationEngine::setDirectionGroup(std::uint64_t groupId, AnimDirection dir) {
    auto git = groups_.find(groupId);
    if (git == groups_.end()) return;
    for (auto id : git->second) setDirection(id, dir);
}
bool AnimationEngine::groupRunning(std::uint64_t groupId) const {
    auto git = groups_.find(groupId);
    if (git == groups_.end()) return false;
    for (auto id : git->second) {
        if (isActive(id)) return true;
    }
    return false;
}
float AnimationEngine::groupProgress(std::uint64_t groupId) {
    auto git = groups_.find(groupId);
    if (git == groups_.end() || git->second.empty()) return 0.0f;
    auto it = findAnim(git->second[0]);
    if (it != end()) return (*it)->progress();
    return 0.0f;
}

// ═══════════════════════════════════════════════════════════════════════════
// AnimationEngine — 启动
// ═══════════════════════════════════════════════════════════════════════════
AnimationHandle AnimationEngine::start(const std::string& viewId, const AnimationDesc& desc, void* root) {
    void *target = root ? static_cast<void*>(static_cast<View*>(root)->findById(viewId)) : nullptr;
    return startResolved(viewId, desc, target);
}

AnimationHandle AnimationEngine::startResolved(const std::string& viewId, const AnimationDesc& desc, void* target) {
    // 若该 viewId + 属性上已有动画 → 先停止旧动画
    for (auto& a : animations_) {
        if (a->viewId == viewId && a->prop == desc.prop && a->state != ActiveAnimation::Finished) {
            a->state = ActiveAnimation::Finished;
        }
    }

    auto anim = std::make_unique<ActiveAnimation>();
    anim->id = nextId_++;
    anim->viewId = viewId;
    anim->prop = desc.prop;
    anim->delay = desc.delay;
    anim->duration = desc.duration;
    anim->easing = desc.easing;
    anim->reverseEasing = desc.reverseEasing;
    anim->loopCount = desc.loopCount;
    anim->direction = desc.direction;

    if (desc.keyframes.size() > 2) {
        anim->keyframes = desc.keyframes;
    } else {
        anim->keyframes.push_back({0.0f, desc.from});
        anim->keyframes.push_back({1.0f, desc.to});
    }

    if (desc.direction == AnimDirection::Reverse) { anim->isReversing = true; }

    anim->startTime = nowSec();
    anim->state = ActiveAnimation::Pending;
    anim->currentLoop = 0;

    if (anim->delay <= 0.0) { anim->state = ActiveAnimation::Running; }

    // 目标已由调用方解析（start 单条 / startMulti 按 viewId 批量缓存）
    anim->target_ = static_cast<View*>(target);

    std::uint64_t id = anim->id;
    animations_.push_back(std::move(anim));

    Log::debug("[AnimationEngine] start id={} prop={}", id, propName(desc.prop));
    return AnimationHandle{.id = id};
}

AnimationGroup AnimationEngine::startMulti(const std::vector<AnimationDesc> &descs, AnimationCallback onComplete, void* root) {
    std::uint64_t groupId = nextId_++;    // 组 ID 与动画 ID 共享同一个计数器
    std::vector<std::uint64_t> animIds;

    // 同批按 viewId 缓存一次 findById：N 条动画 / 多属性同目标时不再 N 次全树扫
    std::unordered_map<std::string, void *> targetCache;
    for (auto &desc : descs) {
        void *target = nullptr;
        if (root) {
            auto [it, inserted] = targetCache.try_emplace(desc.viewId, nullptr);
            if (inserted) it->second = static_cast<View*>(root)->findById(desc.viewId);
            target = it->second;
        }
        auto handle = startResolved(desc.viewId, desc, target);
        animIds.push_back(handle.id);

        // 将动画绑定到组
        animToGroup_[handle.id] = groupId;

        // 每个动画完成时检查整组是否完成
        auto *animPtr = findAnim(handle.id)->get();
        animPtr->onComplete = [this, groupId](const AnimationResult &) {
            notifyGroupComplete(*this, groupId, groups_, groupCallbacks_, animations_);
        };
    }

    groups_[groupId] = std::move(animIds);
    if (onComplete) { groupCallbacks_[groupId] = std::move(onComplete); }

    Log::debug("[AnimationEngine] startMulti groupId={} count={}", groupId, descs.size());
    return AnimationGroup{.id = groupId};
}

// ═══════════════════════════════════════════════════════════════════════════
// AnimationEngine — 控制
// ═══════════════════════════════════════════════════════════════════════════

void AnimationEngine::pause(std::uint64_t id) {
    auto it = findAnim(id);
    if (it != animations_.end()) { (*it)->pause(); }
}

void AnimationEngine::resume(std::uint64_t id) {
    auto it = findAnim(id);
    if (it != animations_.end()) { (*it)->resume(); }
}

void AnimationEngine::stop(std::uint64_t id, bool writeFinal) {
    auto it = findAnim(id);
    if (it != animations_.end()) { stopAnim(**it, writeFinal); }
}

void AnimationEngine::seek(std::uint64_t id, float progress) {
    auto it = findAnim(id);
    if (it != animations_.end()) { (*it)->seek(progress); }
}

void AnimationEngine::setDirection(std::uint64_t id, AnimDirection dir) {
    auto it = findAnim(id);
    if (it != animations_.end()) { (*it)->setDirection(dir); }
}

// ═══════════════════════════════════════════════════════════════════════════
// AnimationEngine — 批量停止
// ═══════════════════════════════════════════════════════════════════════════
void AnimationEngine::stopAllGroup(std::uint64_t groupId) {
    auto git = groups_.find(groupId);
    if (git == groups_.end()) return;
    for (auto id : git->second) { stop(id, true); }
}

void AnimationEngine::stopAll() {
    for (auto& a : animations_) {
        if (a->state != ActiveAnimation::Finished) { stopAnim(*a, true); }
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// AnimationEngine — 按 View 停止
// ═══════════════════════════════════════════════════════════════════════════

void AnimationEngine::stopByView(const std::string& viewId) {
    for (auto& a : animations_) {
        if (a->viewId == viewId && a->state != ActiveAnimation::Finished)
            stopAnim(*a, false);    // JS stop() = 停在原地（不写期末值，往复动画不瞬跳端点）
    }
}

void AnimationEngine::stopByTarget(const void* target) {
    for (auto& a : animations_) {
        if (a->target_ == target && a->state != ActiveAnimation::Finished)
            stopAnim(*a, false);    // 目标将析构：不写期末值（writeFinal 经 target 写属性即悬垂写）
    }
}

void AnimationEngine::stopByViewAndProp(const std::string& viewId, PropId prop) {
    for (auto& a : animations_) {
        if (a->viewId == viewId && a->prop == prop && a->state != ActiveAnimation::Finished)
            stopAnim(*a, false);    // 同上：停在当前插值位置
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// AnimationEngine — 查询
// ═══════════════════════════════════════════════════════════════════════════

bool AnimationEngine::hasActiveAnimation(const std::string& viewId) const {
    for (auto& a : animations_) {
        if (a->viewId == viewId && a->state != ActiveAnimation::Finished)
            return true;
    }
    return false;
}

bool AnimationEngine::hasActiveAnimation(const std::string& viewId, PropId prop) const {
    for (auto& a : animations_) {
        if (a->viewId == viewId && a->prop == prop && a->state != ActiveAnimation::Finished)
            return true;
    }
    return false;
}

// ═══════════════════════════════════════════════════════════════════════════
// AnimationEngine — 查询
// ═══════════════════════════════════════════════════════════════════════════

bool AnimationEngine::isActive(std::uint64_t id) const {
    auto it = std::find_if(animations_.begin(), animations_.end(),
                           [id](auto &a) { return a->id == id && a->state != ActiveAnimation::Finished; });
    return it != animations_.end();
}

bool AnimationEngine::hasLayoutAnimation() const {
    for (auto &a : animations_) {
        if (a->state != ActiveAnimation::Finished && (getPropMeta(a->prop).flags & PropFlags::Layout)) return true;
    }
    return false;
}

std::int64_t AnimationEngine::nextDelayMs(double realtimeSec) const {
    std::int64_t best = -1;
    for (const auto &a : animations_) {
        if (a->state == ActiveAnimation::Running) return 0;    // 需要下一帧推进
        if (a->state != ActiveAnimation::Pending) continue;    // Paused/Finished 不唤醒
        const double remain = a->startTime + a->pauseOffset + a->delay - realtimeSec;
        const std::int64_t ms =
            remain <= 0.0 ? 0 : static_cast<std::int64_t>(std::ceil(remain * 1000.0));
        if (best < 0 || ms < best) best = ms;
    }
    return best;
}



// ═══════════════════════════════════════════════════════════════════════════
// AnimationEngine — 驱动
// ═══════════════════════════════════════════════════════════════════════════
void AnimationEngine::update(double realtimeSec, void* root) {
    // ——— Phase 1: Pending → Running 切换 ———
    for (auto &a : animations_) {
        if (a->state == ActiveAnimation::Pending) {
            // 不重置 startTime：tick 仍从 startTime 计算 elapsed 并扣除 delay，
            // 重置会把 delay 重复计算一次（延迟动画多等一个 delay）
            const double elapsed = realtimeSec - a->startTime - a->pauseOffset;
            if (elapsed >= a->delay) { a->state = ActiveAnimation::Running; }
        }
    }

    // ——— Phase 2: 驱动 Running 状态的动画 ———
    bool hadLayoutChange = false;
    for (auto &a : animations_) {
        if (a->state == ActiveAnimation::Running) {
            bool changed = a->tick(realtimeSec);
            if (changed && (getPropMeta(a->prop).flags & PropFlags::Layout)) { hadLayoutChange = true; }
        }
    }

    // ——— Phase 3: 清除 Finished 动画 ———
    // 需要推迟清除，因为 tick 中可能触发 onComplete 回调，
    // 回调中可能启动新动画 → 叠代器失效风险。
    // 清理逻辑移到末尾执行。
    kwik::erase_if(animations_, [this](auto &a) {
        if (a->state == ActiveAnimation::Finished) {
            // 从组中移除
            auto it = animToGroup_.find(a->id);
            if (it != animToGroup_.end()) {
                std::uint64_t gid = it->second;
                notifyGroupComplete(*this, gid, groups_, groupCallbacks_, animations_);
                animToGroup_.erase(it);
            }
            Log::debug("[AnimationEngine] finished id={}", a->id);
            return true;    // 删除
        }
        return false;
    });
}
