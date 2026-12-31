#ifndef KWIK_CORE_TIMER_H
#define KWIK_CORE_TIMER_H
// ============================================================================
// 模块: kwik.core.timer
// 轻量通用定时器 — 主线程 setInterval / clear（按运行时归属隔离）
//
// 依赖:
//   CoreTimer::tick()/tickFor(owner) 由 Application 或各运行时每帧调用
//   回调在 tick() 中同步执行，无需锁
//   归属：组件在运行时作用域内创建的定时器归该运行时，teardown 只清本树；
//        作用域外（宿主/进程级）创建的定时器归 nullptr，由 Application 驱动
// ============================================================================

#include "kwik/std_umbrella.h"

#include "kwik/compat.h"    // kwik::erase_if（须在 import std 之后）

class CoreTimer {
public:
    using Id = std::uint32_t;
    using Owner = const void *;    ///< 运行时归属标记（nullptr = 进程级/宿主）

    /// 安排一个重复定时器，每隔 ms 毫秒调用 callback（归属当前作用域）
    /// 返回唯一 Id，用于 clear() 取消
    static Id setInterval(std::uint32_t ms, std::function<void()> callback) {
        return setIntervalFor(currentOwner(), ms, std::move(callback));
    }

    /// 安排一个重复定时器并显式指定归属
    static Id setIntervalFor(Owner owner, std::uint32_t ms, std::function<void()> callback) {
        auto &inst = instance();
        Id id = ++inst.nextId_;
        inst.pending_.push_back({id, ms, clock::now(), std::move(callback), true, owner});
        return id;
    }

    /// 取消定时器（惰性删除，按 Id 跨归属查找）
    static void clear(Id id) {
        if (id == 0) return;
        auto &inst = instance();
        // 先查 pending 队列
        for (auto &e : inst.pending_) {
            if (e.id == id) { e.active = false; return; }
        }
        // 再查 active 队列
        for (auto &e : inst.entries_) {
            if (e.id == id) { e.active = false; return; }
        }
    }

    /// 清除某个归属的全部定时器（运行时 teardown/HMR 清本树，不误伤其他树）
    static void clearOwner(Owner owner) {
        auto &inst = instance();
        kwik::erase_if(inst.pending_, [owner](const Entry &e) { return e.owner == owner; });
        kwik::erase_if(inst.entries_, [owner](const Entry &e) { return e.owner == owner; });
    }

    /// 清空全部定时器（退出时调用）
    static void stopAll() {
        auto &inst = instance();
        inst.pending_.clear();
        inst.entries_.clear();
    }

    /// 当前作用域归属（默认 nullptr）
    static Owner currentOwner() { return currentOwnerSlot(); }

    /// 切换当前作用域归属并返回旧值（嵌套作用域保存/恢复用）
    static Owner swapOwner(Owner owner) {
        Owner prev = currentOwnerSlot();
        currentOwnerSlot() = owner;
        return prev;
    }

    /// 每帧触发当前归属的到期回调
    static void tick() { tickFor(currentOwner()); }

    /// 每帧触发指定归属的到期回调
    static void tickFor(Owner owner) {
        auto &inst = instance();
        auto now = clock::now();

        // ① 将 pending 追加到 active 队列
        if (!inst.pending_.empty()) {
            inst.entries_.insert(inst.entries_.end(),
                                 std::make_move_iterator(inst.pending_.begin()),
                                 std::make_move_iterator(inst.pending_.end()));
            inst.pending_.clear();
        }

        // ② 遍历 active，触发本归属到期项 + 惰性删除
        for (auto &e : inst.entries_) {
            if (!e.active || e.owner != owner) continue;
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - e.lastFire).count();
            if (elapsed >= e.interval) {
                e.lastFire = now;
                e.callback();
            }
        }

        // ③ 清理 inactive（跨归属清理不影响其他归属活跃项）
        kwik::erase_if(inst.entries_, [](const Entry &e) { return !e.active; });
    }

    /**
     * @brief 距最近一个定时器到期的毫秒数（主循环 idle 阻塞用，当前归属）
     * @return 0=已到期需立即 tick；-1=无活跃定时器
     */
    static std::int64_t nextDelayMs() { return nextDelayMsFor(currentOwner()); }

    /// 距指定归属最近一个定时器到期的毫秒数
    static std::int64_t nextDelayMsFor(Owner owner) {
        auto &inst = instance();
        const auto now = clock::now();
        std::int64_t best = -1;
        auto consider = [&](const Entry &e) {
            if (!e.active || e.owner != owner) return;
            const auto due = e.lastFire + std::chrono::milliseconds(e.interval);
            auto d = std::chrono::duration_cast<std::chrono::milliseconds>(due - now).count();
            if (d < 0) d = 0;
            if (best < 0 || d < best) best = d;
        };
        for (const auto &e : inst.pending_) consider(e);
        for (const auto &e : inst.entries_) consider(e);
        return best;
    }

private:
    struct Entry {
        Id id;
        std::uint32_t interval;                 // 毫秒
        std::chrono::steady_clock::time_point lastFire;
        std::function<void()> callback;
        bool active = true;
        Owner owner = nullptr;
    };

    using clock = std::chrono::steady_clock;

    static Owner &currentOwnerSlot() {
        thread_local Owner owner = nullptr;
        return owner;
    }

    static CoreTimer &instance() {
        static CoreTimer inst;
        return inst;
    }

    Id nextId_ = 0;
    std::vector<Entry> entries_;    // 活跃定时器
    std::vector<Entry> pending_;    // 等待追加的新定时器
};
#endif // KWIK_CORE_TIMER_H
