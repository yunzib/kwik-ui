/**
 * @file wakeup.cpp
 * @brief WakeupEvent 实现 — Linux eventfd（其余平台 no-op）
 */
module;

#if defined(__linux__)
#include <sys/eventfd.h>
#include <unistd.h>
#include <cerrno>
#include <cstdint>
#endif

module kwik.core.wakeup;

WakeupEvent::WakeupEvent() {
#if defined(__linux__)
    fd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
#endif
}

WakeupEvent::~WakeupEvent() {
#if defined(__linux__)
    if (fd_ >= 0) ::close(fd_);
#endif
}

void WakeupEvent::signal() {
#if defined(__linux__)
    if (fd_ < 0) return;
    std::uint64_t one = 1;
    // EAGAIN 仅在 eventfd 计数饱和（2^64-1）时出现，可安全忽略
    (void)::write(fd_, &one, sizeof(one));
#endif
}

void WakeupEvent::drain() {
#if defined(__linux__)
    if (fd_ < 0) return;
    std::uint64_t value = 0;
    while (::read(fd_, &value, sizeof(value)) > 0) {
    }
#endif
}
