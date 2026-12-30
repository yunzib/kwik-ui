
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
void notifyGroupComplete(std::uint64_t groupId,
                         std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> &groups,
                         std::unordered_map<std::uint64_t, AnimationCallback> &callbacks,
                         std::unordered_map<std::uint64_t, bool> &allCompleted,
                         const std::vector<std::unique_ptr<ActiveAnimation>> &anims) {
    auto git = groups.find(groupId);
    if (git == groups.end()) return;

    // 检查组内是否还有活跃动画
    for (auto id : git->second) {
        auto it = std::find_if(anims.begin(), anims.end(),
                               [id](auto &a) { return a->id == id && a->state != ActiveAnimation::Finished; });
        if (it != anims.end()) return;    // 还有未完成的
    }

    // 所有完成 → 先摘除组条目/回调/完成态，最后触发回调（回调内可重入
    // startMulti 修改 groups_，摘除提前、回调殿后保证迭代器安全）。
    bool completed = true;
    if (auto fit = allCompleted.find(groupId); fit != allCompleted.end()) {
        completed = fit->second;
        allCompleted.erase(fit);
    }
    groups.erase(git);
    AnimationCallback cb;
    if (auto cit = callbacks.find(groupId); cit != callbacks.end()) {
        cb = std::move(cit->second);
        callbacks.erase(cit);
    }
    if (cb) { cb(AnimationResult{completed}); }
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
    // 若该 viewId + 属性上已有动画 → 先按正常 stop 收口旧动画：
    // 触发旧 onComplete(completed=false) 并通知所属组，旧 Promise 不悬挂。
    // 先快照匹配 id 再逐个 stop：回调可能重入 start/stop 修改 animations_
    std::vector<std::uint64_t> conflicts;
    for (auto& a : animations_) {
        if (a->viewId == viewId && a->prop == desc.prop && a->state != ActiveAnimation::Finished) {
            conflicts.push_back(a->id);
        }
    }
    for (auto cid : conflicts) {
        auto it = findAnim(cid);
        if (it != animations_.end()) stopAnim(**it, false);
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
    if (descs.empty()) {
        if (onComplete) onComplete(AnimationResult{/*completed*/ true});
        return AnimationGroup{.id = groupId};
    }
    std::vector<std::uint64_t> animIds;
    groupAllCompleted_[groupId] = true;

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

        // 每个动画完成时标记组结果并检查整组是否完成
        auto *animPtr = findAnim(handle.id)->get();
        animPtr->onComplete = [this, groupId](const AnimationResult &result) {
            if (!result.completed) {
                if (auto it = groupAllCompleted_.find(groupId); it != groupAllCompleted_.end()) it->second = false;
            }
            notifyGroupComplete(groupId, groups_, groupCallbacks_, groupAllCompleted_, animations_);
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
    // 快照组内 id：stop 触发 onComplete→notifyGroupComplete 会擦除 groups_
    // 条目/回调重入修改 map，直接遍历 git->second 是 UAF
    std::vector<std::uint64_t> ids = git->second;
    for (auto id : ids) { stop(id, true); }
}

void AnimationEngine::stopAll() {
    // 快照活跃 id：onComplete 回调可能重入 start/stop 导致 animations_ 扩容失效
    std::vector<std::uint64_t> ids;
    ids.reserve(animations_.size());
    for (auto& a : animations_) {
        if (a->state != ActiveAnimation::Finished) ids.push_back(a->id);
    }
    for (auto id : ids) {
        auto it = findAnim(id);
        if (it != animations_.end()) stopAnim(**it, true);
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// AnimationEngine — 按 View 停止
// ═══════════════════════════════════════════════════════════════════════════

void AnimationEngine::stopByView(const std::string& viewId) {
    std::vector<std::uint64_t> ids;
    for (auto& a : animations_) {
        if (a->viewId == viewId && a->state != ActiveAnimation::Finished) ids.push_back(a->id);
    }
    for (auto id : ids) {
        auto it = findAnim(id);
        if (it != animations_.end()) stopAnim(**it, false);    // 停在原地（不写期末值）
    }
}

void AnimationEngine::stopByTarget(const void* target) {
    std::vector<std::uint64_t> ids;
    for (auto& a : animations_) {
        if (a->target_ == target && a->state != ActiveAnimation::Finished) ids.push_back(a->id);
    }
    for (auto id : ids) {
        auto it = findAnim(id);
        if (it != animations_.end()) stopAnim(**it, false);    // 目标将析构：不写期末值
    }
}

void AnimationEngine::stopByViewAndProp(const std::string& viewId, PropId prop) {
    std::vector<std::uint64_t> ids;
    for (auto& a : animations_) {
        if (a->viewId == viewId && a->prop == prop && a->state != ActiveAnimation::Finished) ids.push_back(a->id);
    }
    for (auto id : ids) {
        auto it = findAnim(id);
        if (it != animations_.end()) stopAnim(**it, false);    // 同上：停在当前插值位置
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
    (void)root;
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
    // 快照 id 逐项现查：tick 的同步 onComplete 回调可能 start() 新动画使
    // animations_ 扩容，直接范围 for 引用旧迭代器/元素即 UAF；回调中
    // stop/start 后的状态以 findAnim 现查为准，新启动动画留待下一帧驱动
    std::vector<std::uint64_t> runningIds;
    runningIds.reserve(animations_.size());
    for (auto &a : animations_) {
        if (a->state == ActiveAnimation::Running) runningIds.push_back(a->id);
    }
    bool hadLayoutChange = false;
    for (auto id : runningIds) {
        auto it = findAnim(id);
        if (it == animations_.end()) continue;
        ActiveAnimation *anim = it->get();
        if (anim->state != ActiveAnimation::Running) continue;
        const bool isLayout = (getPropMeta(anim->prop).flags & PropFlags::Layout) != 0;
        const bool changed = anim->tick(realtimeSec);
        // tick 内回调可能重入修改容器：此后不再触碰 anim 指针/引用
        if (changed && isLayout) { hadLayoutChange = true; }
    }
    (void)hadLayoutChange;

    // ——— Phase 3: 清除 Finished 动画 ———
    // 先从 animations_ 摘除 Finished 并收集待通知组，再在容器之外触发
    // notifyGroupComplete（组回调可能 startMulti 重入扩容 animations_/
    // rehash groups_），避免 erase_if 迭代器失效。
    std::vector<std::uint64_t> finishedGroups;
    kwik::erase_if(animations_, [this, &finishedGroups](auto &a) {
        if (a->state != ActiveAnimation::Finished) return false;
        if (auto it = animToGroup_.find(a->id); it != animToGroup_.end()) {
            finishedGroups.push_back(it->second);
            animToGroup_.erase(it);
        }
        Log::debug("[AnimationEngine] finished id={}", a->id);
        return true;    // 删除
    });
    for (auto gid : finishedGroups) {
        notifyGroupComplete(gid, groups_, groupCallbacks_, groupAllCompleted_, animations_);
    }
}
