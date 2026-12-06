#ifndef KWIK_CORE_WAKEUP_H
#define KWIK_CORE_WAKEUP_H
/**
 * @file wakeup.cppm
 * @brief 跨线程唤醒事件（eventfd；Windows/非 Linux 退化为 no-op）
 *
 * 用途：主循环阻塞在 poll() 时，worker 线程 TaskQueue::post 通过 signal()
 * 立即唤醒主线程；eventfd 计数天然合并多次 post，不会丢唤醒。
 */
#include "kwik/std_umbrella.h"

class WakeupEvent {
public:
    WakeupEvent();
    ~WakeupEvent();
    WakeupEvent(const WakeupEvent &) = delete;
    WakeupEvent &operator=(const WakeupEvent &) = delete;

    /** @brief 可 poll 的 fd（Linux eventfd；不可用时 -1） */
    int fd() const { return fd_; }
    /** @brief 线程安全唤醒（多次调用合并；fd 不可用时 no-op） */
    void signal();
    /** @brief 非阻塞读空（主线程 poll 返回后调用） */
    void drain();

private:
    int fd_ = -1;
};
#endif // KWIK_CORE_WAKEUP_H
