

#include "kwik/render/command_queue.h"
#include "kwik/render/command_buffer.h"

#include "kwik/std_umbrella.h"

CommandQueue::CommandQueue() = default;

CommandQueue::~CommandQueue() {
    wake();
}

// ── 主线程接口 ──
FrameSubmit &CommandQueue::currentFrame() {
    waitWritable();    // 先确保该槽已被 GPU 释放，再交给主线程写入
    std::size_t idx = writeIdx_.load(std::memory_order_relaxed) % kMaxInFlight;
    return frames_[idx];
}

bool CommandQueue::submit() {
    std::size_t w = writeIdx_.load(std::memory_order_relaxed);
    std::size_t r;

    // 等待 GPU 释放槽位
    while (true) {
        if (stopping_.load(std::memory_order_acquire)) return false;
        r = releaseIdx_.load(std::memory_order_acquire);
        if (w - r < kMaxInFlight) break;
        releaseIdx_.wait(r, std::memory_order_acquire);
    }

    writeIdx_.store(w + 1, std::memory_order_release);
    // 递增唤醒序号：等待方以该序号为等待字，提交与停止共用同一唤醒通道
    wakeSeq_.fetch_add(1, std::memory_order_release);
    wakeSeq_.notify_one();
    return true;
}

// ── 渲染线程接口 ──

bool CommandQueue::acquire(bool block) {
    std::size_t r = readIdx_.load(std::memory_order_relaxed);
    std::size_t w = writeIdx_.load(std::memory_order_acquire);

    if (!block) {
        if (r == w) return false;
    } else {
        // 等待独立唤醒序号而非 writeIdx_：wake() 不产生帧，若等 writeIdx_
        // 且 notify 落在“检查 stopping_”与 wait 之间，会永久丢失停止唤醒。
        // 序号在进入 wait 前比较——即使 notify 已发生，值变化也会立即返回。
        std::uint64_t seq = wakeSeq_.load(std::memory_order_acquire);
        while (r == w) {
            if (stopping_.load(std::memory_order_acquire)) return false;
            // surface 挂起/重建请求：中断本次等待，让调用方回循环顶部处理
            if (interrupted_.exchange(false, std::memory_order_acq_rel)) return false;
            wakeSeq_.wait(seq, std::memory_order_acquire);
            if (stopping_.load(std::memory_order_acquire)) return false;
            seq = wakeSeq_.load(std::memory_order_acquire);
            w = writeIdx_.load(std::memory_order_acquire);
        }
    }

    pendingIdx_ = r % kMaxInFlight;
    return true;
}

const FrameSubmit &CommandQueue::pendingFrame() const {
    return frames_[pendingIdx_];
}

void CommandQueue::releaseRead() {
    readIdx_.store(readIdx_.load(std::memory_order_relaxed) + 1,
                   std::memory_order_release);
}

void CommandQueue::releaseGPU() {
    releaseIdx_.store(releaseIdx_.load(std::memory_order_relaxed) + 1,
                      std::memory_order_release);
    releaseIdx_.notify_one();
}

void CommandQueue::wake() {
    stopping_.store(true, std::memory_order_release);
    // 同步改变等待字：仅 notify 时若接收方尚未进入 wait，唤醒会丢失
    wakeSeq_.fetch_add(1, std::memory_order_release);
    wakeSeq_.notify_one();
    releaseIdx_.notify_one();
}

void CommandQueue::interrupt() {
    // 只改等待字 + 中断位，不置 stopping_：处理完 surface 请求后队列继续消费
    interrupted_.store(true, std::memory_order_release);
    wakeSeq_.fetch_add(1, std::memory_order_release);
    wakeSeq_.notify_one();
}

/**
 * waitWritable — 阻塞直到 writeIdx 槽位脱离在途状态
 *
 * 条件与 submit() 相同（w - releaseIdx < kMaxInFlight），二者幂等：
 * 此处先等一次，submit() 内的等待随后会直接通过。
 * stopping 时返回 false，避免退出阶段死等。
 */
bool CommandQueue::waitWritable() {
    std::size_t w = writeIdx_.load(std::memory_order_relaxed);
    while (true) {
        if (stopping_.load(std::memory_order_acquire)) return false;
        std::size_t rel = releaseIdx_.load(std::memory_order_acquire);
        if (w - rel < kMaxInFlight) return true;    // 槽位空闲：3 帧窗口内
        releaseIdx_.wait(rel, std::memory_order_acquire);    // 等渲染线程 releaseGPU
    }
}
