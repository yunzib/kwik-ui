#ifndef KWIK_RENDER_COMMAND_QUEUE_H
#define KWIK_RENDER_COMMAND_QUEUE_H

#include "kwik/core/types.h"
#include "kwik/render/command_buffer.h"

#include "kwik/std_umbrella.h"

// ── WaitAtomic — 带等待/唤醒的原子（cxx26 = std::atomic 原样）──
// cxx17 无 atomic::wait/notify（C++20 设施）：atomic+mutex+cv 组合等价，
// wait 谓词在锁内复查（missed-wakeup 安全：store 持锁后 notify，等待方
// 谓词复查必然见到新值）。仅本队列的等待字（releaseIdx_/wakeSeq_）使用；
// 其余 std::atomic（纯 load/store/fetch）不动。
#if __cplusplus >= 202002L
template <typename T>
using WaitAtomic = std::atomic<T>;
#else
template <typename T>
class WaitAtomic {
public:
    WaitAtomic() = default;
    explicit WaitAtomic(T v) : v_(v) {}

    T load(std::memory_order o = std::memory_order_seq_cst) const { return v_.load(o); }
    void store(T v, std::memory_order o = std::memory_order_seq_cst) {
        {
            std::lock_guard<std::mutex> l(m_);
            v_.store(v, o);
        }
        cv_.notify_all();
    }
    T fetch_add(T d, std::memory_order o = std::memory_order_seq_cst) {
        T old;
        {
            std::lock_guard<std::mutex> l(m_);
            old = v_.fetch_add(d, o);
        }
        cv_.notify_all();
        return old;
    }
    void wait(T old, std::memory_order o = std::memory_order_seq_cst) {
        std::unique_lock<std::mutex> l(m_);
        cv_.wait(l, [&] { return v_.load(o) != old; });
    }
    void notify_one() { cv_.notify_one(); }
    void notify_all() { cv_.notify_all(); }

private:
    std::atomic<T> v_{};
    mutable std::mutex m_;
    std::condition_variable cv_;
};
#endif

/**
 * @brief 帧提交元数据
 *
 * ring buffer 传递此结构，层树通过 shared_ptr 传递。
 */
struct FrameSubmit {
    std::uint64_t frameId = 0;             /**< 单调递增帧序号 */
    /**< 保留式清单根（每帧必填，渲染线程唯一回放源；生命周期由槽位 shared_ptr 托底） */
    std::shared_ptr<const DisplayList> displayList;
    Rect dirtyRect = {};              /**< 脏区（物理像素坐标，后端 scissor 用） */
    Rect dirtyRectLogical = {};       /**< 脏区（逻辑坐标，清单回放剔除用，与清单 bounds 同系） */
    bool structuralChange = false;    /**< true=结构变化，渲染线程需重置 GPU 状态 */
    bool needsResize = false;
    int resizeWidth = 0;
    int resizeHeight = 0;
};

/**
 * @brief 三缓冲层树队列
 *
 * 继承原三缓冲机制，将 CommandArena 替换为 Layer 树。
 * 每个槽位持有独立的层树根。
 */
class CommandQueue {
public:
    CommandQueue();
    ~CommandQueue();

    CommandQueue(const CommandQueue &) = delete;
    CommandQueue &operator=(const CommandQueue &) = delete;

    // ── 主线程接口 ──

    /**
     * @brief 获取当前可写入的帧元数据槽位
     *
     * 内部先 waitWritable() 等槽位脱离在途状态（背压前移），
     * 再返回槽位引用。渲染数据为保留式清单快照，槽位仅持
     * shared_ptr 引用——槽释放即快照回收，无命令流预分配。
     */
    FrameSubmit &currentFrame();

    /**
     * @brief 提交当前帧
     *
     * 阻塞直到 writeIdx - releaseIdx < 3。
     * 提交后 writeIdx 前进，下一帧写入新槽位。
     */
    bool submit();

    // ── 渲染线程接口 ──

    /**
     * @brief 获取下一帧的帧元数据
     * @param block 是否阻塞等待
     * @return 成功获取返回 true
     */
    bool acquire(bool block = true);

    /** @brief 获取当前待处理帧的元数据 */
    const FrameSubmit &pendingFrame() const;

    /**
     * @brief 渲染线程：已完成该帧数据的读取
     */
    void releaseRead();

    /**
     * @brief 渲染线程：GPU 已完成该帧的处理
     */
    void releaseGPU();

    /** @brief 当前已提交但尚未被渲染线程释放的帧数（0..kMaxInFlight） */
    std::size_t depth() const {
        const std::size_t w = writeIdx_.load(std::memory_order_acquire);
        const std::size_t r = releaseIdx_.load(std::memory_order_acquire);
        return w >= r ? w - r : 0;
    }

    /** @brief 唤醒阻塞的线程 */
    void wake();

    /** @brief 渲染线程重启前复位队列（清除停止/中断标志与读写游标）
     *
     * 仅在渲染线程已完全停止、无并发提交/消费时调用；避免错误退出后
     * stopping_ 残留导致再次启动的渲染线程无法消费新帧。 */
    void reset();

    /** @brief 唤醒阻塞的 acquire()，但不停止队列、不产生帧
     *
     * 用于 surface 挂起/重建等线程级请求：渲染线程须立即回到主循环处理
     * 请求，但队列随后仍可正常提交（与 wake() 的停止语义区分）。
     * acquire() 被中断时返回 false，调用方回到循环顶部处理挂起/重建。 */
    void interrupt();

private:
    static constexpr std::size_t kMaxInFlight = 3;    // 3缓冲：录制/解析/GPU 各一槽

    FrameSubmit frames_[kMaxInFlight]; /**< 帧元数据槽位 */

    std::atomic<std::size_t> writeIdx_{0};   /**< 主线程独占递增 */
    std::atomic<std::size_t> readIdx_{0};    /**< 渲染线程独占递增 */
    WaitAtomic<std::size_t> releaseIdx_{0};  /**< 渲染线程独占递增（槽位释放进度，不作等待字） */

    /**
     * @brief 唤醒序号 — submit()/releaseGPU()/interrupt()/wake() 递增并 notify
     *
     * 不能直接用 writeIdx_/releaseIdx_ 当等待字：stop() 只置 stopping_ 而不
     * 产生帧也不释放槽位，若 notify 落在“检查 stopping_/槽位”与 wait 之间，
     * 等待字未变会永久丢唤醒（Windows WaitOnAddress 上曾命中）。独立序号
     * 同时服务 acquire(true) 与写端背压等待（waitWritable/submit）：停止、
     * 提交、槽位释放都会推进等待字，醒来后重新检查条件。
     */
    WaitAtomic<std::uint64_t> wakeSeq_{0};   /**< 统一唤醒序号（等待字：cxx26 atomic / cxx17 CV 组合） */
    std::atomic<bool> interrupted_{false};   /**< acquire 中断请求（surface 挂起/重建） */

    std::size_t pendingIdx_ = 0;
    std::atomic<bool> stopping_{false};

    /**
     * @brief 等待当前写槽可安全写入（背压前移的核心）
     *
     * 背景：原设计背压在 submit() 内，但 currentFrame() 在 submit() 之前
     * 就返回槽位引用并开始写入——当主线程领先 3 帧时，写入的正是渲染
     * 线程尚未释放的在途帧（resize 标志被抹掉、快照引用被覆盖
     * → 拉伸/闪退）。因此必须在【取槽】时先等待槽位释放。
     *
     * @return true=槽位可写；false=队列正在停止（调用方直接放弃本帧）
     */
    bool waitWritable();
};
#endif // KWIK_RENDER_COMMAND_QUEUE_H
