// PlatformWindowFBDev —— /dev/fb* 兼容输出（GLES 离屏渲染后拷入 framebuffer）
//
// 职责：打开 /dev/fb0，取当前 mode 并 mmap 整块 framebuffer；GLES 后端经
// PresentPixels 把 GBM/EGL 渲染完成的 32 位帧拷贝写入该映射（单缓冲直扫，
// 无页翻转）。输入与 DRM 裸屏同款：直接读 /dev/input/event*（evdev 触摸/键盘），
// epoll 聚合供主循环阻塞 poll。

#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <sys/epoll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

#include "input_evdev.h"    // evdev→VK/文本键表（与 Wayland/DRM 共用）

#include "kwik/platform/window_fbdev.h"

#include "kwik/core/log.h"
#include "kwik/event/event.h"
#include "kwik/std_umbrella.h"

namespace {

/** EVIOCGBIT 位图测试（bits 为 unsigned long 数组，code 为 EV_KEY/ABS_* 等） */
template <std::size_t N>
bool TestBit(const unsigned long (&bits)[N], int code) {
    const std::size_t idx = static_cast<std::size_t>(code) / (8 * sizeof(unsigned long));
    return idx < N && (bits[idx] & (1UL << (code % (8 * sizeof(unsigned long))))) != 0;
}

}    // namespace

struct PlatformWindowFBDev::Impl {
    int fbFd = -1;
    std::uint8_t *fbMap = nullptr;
    std::size_t mapLen = 0;
    int width = 0;
    int height = 0;
    int stride = 0;    ///< framebuffer 行跨度（字节）
    unsigned bpp = 0;
    unsigned redOffset = 0, greenOffset = 0, blueOffset = 0, alphaOffset = 0;
    unsigned redLen = 0, greenLen = 0, blueLen = 0, alphaLen = 0;

    // ── evdev 输入（无合成器，与 DRM 后端同款）──
    struct InputDev {
        int fd = -1;
        bool touch = false;
        bool keyboard = false;
        bool useMt = false;          ///< 用 ABS_MT_POSITION_*（否则 ABS_X/Y）
        int xMin = 0, xMax = 0;      ///< 触摸 X 原始量程
        int yMin = 0, yMax = 0;
        bool touching = false;
        bool moved = false;          ///< 本 SYN 帧内位置变化
        bool justDown = false;
        bool justUp = false;
        bool downSent = false;
        int rawX = 0;
        int rawY = 0;
    };
    PlatformWindowFBDev *owner = nullptr;
    std::vector<InputDev> inputs;
    int epollFd = -1;                ///< 聚合输入 fd（主循环 poll 用）
    bool kCtrl = false, kShift = false, kAlt = false, kMeta = false, kCaps = false;

    bool SetupInput();
    void CloseInput();
    void DrainInput();
    void ReadDevice(InputDev &dev);
    void HandleInputEvent(InputDev &dev, const input_event &ev);
    void HandleKeyEvent(const input_event &ev);
    void HandleTouchEvent(InputDev &dev, const input_event &ev);
    void EmitTouch(InputDev &dev, RawEvent::Action action, float pressure);
    std::uint32_t Mods() const;
    float MapX(const InputDev &dev) const;
    float MapY(const InputDev &dev) const;
    void Send(const RawEvent &e);

    bool Open();
    void Reset();
};

// ================================================================
// evdev 输入（与 PlatformWindowDRM 同语义）
// ================================================================
bool PlatformWindowFBDev::Impl::SetupInput() {
    epollFd = ::epoll_create1(EPOLL_CLOEXEC);
    if (epollFd < 0) {
        Log::warn("PlatformWindowFBDev: epoll_create1 失败: {}（输入不可用）", std::strerror(errno));
        return false;
    }

    for (int i = 0; i < 32; ++i) {
        const std::string path = "/dev/input/event" + std::to_string(i);
        const int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;

        unsigned long evBits[EV_CNT / (8 * sizeof(unsigned long)) + 1] = {};
        if (::ioctl(fd, EVIOCGBIT(0, sizeof(evBits)), evBits) < 0) {
            ::close(fd);
            continue;
        }
        const bool hasKey = TestBit(evBits, EV_KEY);
        const bool hasAbs = TestBit(evBits, EV_ABS);
        unsigned long keyBits[KEY_CNT / (8 * sizeof(unsigned long)) + 1] = {};
        unsigned long absBits[ABS_CNT / (8 * sizeof(unsigned long)) + 1] = {};
        if (hasKey) ::ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keyBits)), keyBits);
        if (hasAbs) ::ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(absBits)), absBits);

        InputDev dev;
        dev.fd = fd;
        if (hasAbs) {
            dev.touch = (hasKey && TestBit(keyBits, BTN_TOUCH)) ||
                        TestBit(absBits, ABS_MT_POSITION_X);
            dev.useMt = TestBit(absBits, ABS_MT_POSITION_X);
        }
        if (!dev.touch && hasKey) dev.keyboard = TestBit(keyBits, KEY_A);
        if (!dev.touch && !dev.keyboard) {
            ::close(fd);    // 电源键/耳机键等非交互设备
            continue;
        }

        if (dev.touch) {
            input_absinfo ai{};
            const int xCode = dev.useMt ? ABS_MT_POSITION_X : ABS_X;
            const int yCode = dev.useMt ? ABS_MT_POSITION_Y : ABS_Y;
            if (::ioctl(fd, EVIOCGABS(xCode), &ai) == 0) {
                dev.xMin = ai.minimum;
                dev.xMax = ai.maximum;
            }
            if (::ioctl(fd, EVIOCGABS(yCode), &ai) == 0) {
                dev.yMin = ai.minimum;
                dev.yMax = ai.maximum;
            }
            if (dev.xMax <= dev.xMin) {
                dev.xMin = 0;
                dev.xMax = width > 0 ? width - 1 : 0;
            }
            if (dev.yMax <= dev.yMin) {
                dev.yMin = 0;
                dev.yMax = height > 0 ? height - 1 : 0;
            }
        }

        epoll_event ev{};
        ev.events = EPOLLIN;
        ev.data.fd = fd;
        if (::epoll_ctl(epollFd, EPOLL_CTL_ADD, fd, &ev) != 0) {
            Log::warn("PlatformWindowFBDev: epoll_ctl({}) 失败: {}", path, std::strerror(errno));
            ::close(fd);
            continue;
        }
        Log::info("PlatformWindowFBDev: 输入设备 {}（{}，X {}..{}，Y {}..{}）", path,
                  dev.touch ? "touch" : "keyboard", dev.xMin, dev.xMax, dev.yMin, dev.yMax);
        inputs.push_back(dev);
    }

    if (inputs.empty()) {
        Log::info("PlatformWindowFBDev: 未发现 evdev 触摸/键盘设备");
    }
    return true;
}

void PlatformWindowFBDev::Impl::CloseInput() {
    for (InputDev &d : inputs) {
        if (d.fd >= 0) ::close(d.fd);
    }
    inputs.clear();
    if (epollFd >= 0) {
        ::close(epollFd);
        epollFd = -1;
    }
}

void PlatformWindowFBDev::Impl::DrainInput() {
    if (epollFd < 0) return;
    epoll_event evs[8];
    for (;;) {
        const int n = ::epoll_wait(epollFd, evs, 8, 0);
        if (n <= 0) return;
        for (int i = 0; i < n; ++i) {
            for (InputDev &d : inputs) {
                if (d.fd == evs[i].data.fd) {
                    ReadDevice(d);
                    break;
                }
            }
        }
        if (n < 8) return;
    }
}

void PlatformWindowFBDev::Impl::ReadDevice(InputDev &dev) {
    input_event evs[64];
    for (;;) {
        const ssize_t n = ::read(dev.fd, evs, sizeof(evs));
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) return;
            if (errno == EINTR) continue;
            Log::warn("PlatformWindowFBDev: 读输入设备失败: {}", std::strerror(errno));
            return;
        }
        if (n == 0) return;
        const std::size_t count = static_cast<std::size_t>(n) / sizeof(input_event);
        for (std::size_t i = 0; i < count; ++i) HandleInputEvent(dev, evs[i]);
    }
}

void PlatformWindowFBDev::Impl::HandleInputEvent(InputDev &dev, const input_event &ev) {
    if (dev.keyboard && ev.type == EV_KEY) {
        HandleKeyEvent(ev);
        return;
    }
    if (dev.touch && (ev.type == EV_ABS || ev.type == EV_KEY || ev.type == EV_SYN)) {
        if (ev.type == EV_SYN && ev.code == SYN_DROPPED) {
            if (dev.downSent) EmitTouch(dev, RawEvent::Action::Cancel, 0.0f);
            dev.touching = false;
            dev.downSent = false;
            dev.justDown = false;
            dev.justUp = false;
            dev.moved = false;
            return;
        }
        HandleTouchEvent(dev, ev);
    }
}

void PlatformWindowFBDev::Impl::HandleKeyEvent(const input_event &ev) {
    auto setMod = [&ev](bool &mod) {
        if (ev.value == 1) mod = true;
        else if (ev.value == 0) mod = false;
    };
    switch (ev.code) {
    case KEY_LEFTCTRL:
    case KEY_RIGHTCTRL: setMod(kCtrl); break;
    case KEY_LEFTSHIFT:
    case KEY_RIGHTSHIFT: setMod(kShift); break;
    case KEY_LEFTALT:
    case KEY_RIGHTALT: setMod(kAlt); break;
    case KEY_LEFTMETA:
    case KEY_RIGHTMETA: setMod(kMeta); break;
    case KEY_CAPSLOCK:
        if (ev.value == 1) kCaps = !kCaps;
        break;
    default: break;
    }

    const std::uint32_t mods = Mods();
    const auto tr = kwik_evdev::translate(static_cast<std::uint32_t>(ev.code), mods, kCaps);
    RawEvent e;
    e.device = RawEvent::Device::Keyboard;
    e.action = ev.value != 0 ? RawEvent::Action::KeyDown : RawEvent::Action::KeyUp;
    e.keyCode = tr.keyCode;
    e.modifiers = mods;
    if (e.keyCode != 0) Send(e);

    if (ev.value == 1 && tr.charCode != 0) {
        RawEvent t;
        t.device = RawEvent::Device::Keyboard;
        t.action = RawEvent::Action::TextInput;
        t.charCode = tr.charCode;
        Send(t);
    }
}

void PlatformWindowFBDev::Impl::HandleTouchEvent(InputDev &dev, const input_event &ev) {
    if (ev.type == EV_ABS) {
        if (ev.code == (dev.useMt ? ABS_MT_POSITION_X : ABS_X)) {
            dev.rawX = ev.value;
            if (dev.touching && dev.downSent) dev.moved = true;
        } else if (ev.code == (dev.useMt ? ABS_MT_POSITION_Y : ABS_Y)) {
            dev.rawY = ev.value;
            if (dev.touching && dev.downSent) dev.moved = true;
        } else if (ev.code == ABS_MT_TRACKING_ID) {
            if (ev.value >= 0) {
                dev.touching = true;
                dev.justDown = true;
                dev.moved = false;
            } else if (dev.touching) {
                dev.touching = false;
                dev.justUp = true;
            }
        }
    } else if (ev.type == EV_KEY && ev.code == BTN_TOUCH) {
        if (ev.value != 0) {
            dev.touching = true;
            dev.justDown = true;
            dev.moved = false;
        } else if (dev.touching) {
            dev.touching = false;
            dev.justUp = true;
        }
    } else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
        if (dev.justDown) {
            dev.justDown = false;
            dev.downSent = true;
            EmitTouch(dev, RawEvent::Action::Down, 1.0f);
        } else if (dev.justUp) {
            dev.justUp = false;
            dev.downSent = false;
            EmitTouch(dev, RawEvent::Action::Up, 0.0f);
        } else if (dev.touching && dev.moved && dev.downSent) {
            dev.moved = false;
            EmitTouch(dev, RawEvent::Action::Move, 1.0f);
        }
    }
}

void PlatformWindowFBDev::Impl::EmitTouch(InputDev &dev, RawEvent::Action action, float pressure) {
    RawEvent e;
    e.device = RawEvent::Device::Touch;
    e.action = action;
    e.x = MapX(dev);
    e.y = MapY(dev);
    e.pointerId = 1;
    e.button = 1;
    e.pressure = pressure;
    Send(e);
}

std::uint32_t PlatformWindowFBDev::Impl::Mods() const {
    return (kCtrl ? 1u : 0u) | (kShift ? 2u : 0u) | (kAlt ? 4u : 0u) | (kMeta ? 8u : 0u);
}

float PlatformWindowFBDev::Impl::MapX(const InputDev &dev) const {
    const int range = dev.xMax - dev.xMin;
    float x = range > 0 ? static_cast<float>(dev.rawX - dev.xMin) * (width - 1) / range
                        : static_cast<float>(dev.rawX);
    return std::clamp(x, 0.0f, static_cast<float>(std::max(0, width - 1)));
}

float PlatformWindowFBDev::Impl::MapY(const InputDev &dev) const {
    const int range = dev.yMax - dev.yMin;
    float y = range > 0 ? static_cast<float>(dev.rawY - dev.yMin) * (height - 1) / range
                        : static_cast<float>(dev.rawY);
    return std::clamp(y, 0.0f, static_cast<float>(std::max(0, height - 1)));
}

void PlatformWindowFBDev::Impl::Send(const RawEvent &e) {
    if (owner && owner->rawCallback_) owner->rawCallback_(e);
}

// ================================================================
// framebuffer 生命周期
// ================================================================
bool PlatformWindowFBDev::Impl::Open() {
    fbFd = ::open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fbFd < 0) {
        Log::error("PlatformWindowFBDev: 打不开 /dev/fb0: {}（内核是否开启 CONFIG_FB + DRM_FBDEV_EMULATION？）",
                   std::strerror(errno));
        return false;
    }
    struct fb_var_screeninfo var{};
    struct fb_fix_screeninfo fix{};
    if (::ioctl(fbFd, FBIOGET_VSCREENINFO, &var) < 0 || ::ioctl(fbFd, FBIOGET_FSCREENINFO, &fix) < 0) {
        Log::error("PlatformWindowFBDev: FBIOGET_VSCREENINFO/FSCREENINFO 失败: {}", std::strerror(errno));
        ::close(fbFd);
        fbFd = -1;
        return false;
    }
    if (var.bits_per_pixel != 32 || var.red.length != 8 || var.green.length != 8 || var.blue.length != 8) {
        Log::error("PlatformWindowFBDev: 仅支持 32bpp RGBA8888 framebuffer（当前 {}bpp R{}/G{}/B{}）",
                   var.bits_per_pixel, var.red.length, var.green.length, var.blue.length);
        ::close(fbFd);
        fbFd = -1;
        return false;
    }
    width = static_cast<int>(var.xres);
    height = static_cast<int>(var.yres);
    stride = static_cast<int>(fix.line_length);
    bpp = var.bits_per_pixel;
    redOffset = var.red.offset;
    greenOffset = var.green.offset;
    blueOffset = var.blue.offset;
    redLen = var.red.length;
    greenLen = var.green.length;
    blueLen = var.blue.length;
    alphaOffset = var.transp.offset;
    alphaLen = var.transp.length;

    const std::size_t need = static_cast<std::size_t>(std::max(stride, width * 4)) * static_cast<std::size_t>(height);
    mapLen = fix.smem_len > need ? fix.smem_len : need;
    if (mapLen == 0 || stride < width * 4) {
        Log::error("PlatformWindowFBDev: framebuffer 参数无效（stride={} width={} smem_len={}）", stride, width,
                   fix.smem_len);
        ::close(fbFd);
        fbFd = -1;
        return false;
    }
    void *map = ::mmap(nullptr, mapLen, PROT_READ | PROT_WRITE, MAP_SHARED, fbFd, 0);
    if (map == MAP_FAILED) {
        Log::error("PlatformWindowFBDev: mmap /dev/fb0 失败: {}", std::strerror(errno));
        ::close(fbFd);
        fbFd = -1;
        return false;
    }
    fbMap = static_cast<std::uint8_t *>(map);
    Log::info("PlatformWindowFBDev: /dev/fb0 {}x{} bpp={} stride={} rgba={}/{},{}/{},{}/{} id={}", width, height,
              bpp, stride, redLen, redOffset, greenLen, greenOffset, blueLen, blueOffset, fix.id);
    return true;
}

void PlatformWindowFBDev::Impl::Reset() {
    CloseInput();
    if (fbMap) {
        ::munmap(fbMap, mapLen);
        fbMap = nullptr;
    }
    if (fbFd >= 0) {
        ::close(fbFd);
        fbFd = -1;
    }
    mapLen = 0;
    width = 0;
    height = 0;
    stride = 0;
    owner = nullptr;
}

PlatformWindowFBDev::PlatformWindowFBDev() = default;
PlatformWindowFBDev::~PlatformWindowFBDev() { Destroy(); }

bool PlatformWindowFBDev::Create(const std::string &title, int width, int height) {
    (void)title;
    if (created_) return true;
    impl_ = std::make_unique<Impl>();
    if (!impl_->Open()) {
        impl_.reset();
        return false;
    }
    impl_->owner = this;
    impl_->SetupInput();    // 无输入设备也继续（纯显示可用）
    width_ = impl_->width;
    height_ = impl_->height;
    created_ = true;
    if (width != width_ || height != height_) {
        Log::info("PlatformWindowFBDev: 请求 {}x{}，按 framebuffer 使用 {}x{}", width, height, width_, height_);
    }
    return true;
}

void PlatformWindowFBDev::Destroy() {
    if (impl_) {
        impl_->Reset();
        impl_.reset();
    }
    created_ = false;
    width_ = 0;
    height_ = 0;
}

void PlatformWindowFBDev::Show() {}    // 单缓冲直扫：无 BLANK 语义（保持当前扫描输出）
void PlatformWindowFBDev::Hide() {}

void PlatformWindowFBDev::GetSize(int *width, int *height) const {
    if (width) *width = width_;
    if (height) *height = height_;
}

float PlatformWindowFBDev::GetDpiScale() const { return 1.0f; }

void PlatformWindowFBDev::GetScreenWorkArea(int *width, int *height) {
    if (width_ > 0 && height_ > 0) {
        if (width) *width = width_;
        if (height) *height = height_;
        return;
    }
    int w = 0;
    int h = 0;
    const int fd = ::open("/dev/fb0", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        struct fb_var_screeninfo var{};
        if (::ioctl(fd, FBIOGET_VSCREENINFO, &var) == 0) {
            w = static_cast<int>(var.xres);
            h = static_cast<int>(var.yres);
        }
        ::close(fd);
    }
    if (width) *width = w;
    if (height) *height = h;
}

bool PlatformWindowFBDev::LockBackBuffer(void **pixels, int *stride) {
    (void)pixels;
    (void)stride;
    // 设计定案：软件模拟不做——本后端仅 GPU 离屏渲染 + PresentPixels 拷贝
    return false;
}

void PlatformWindowFBDev::UnlockBackBuffer() {}

void PlatformWindowFBDev::Present() {
    // GPU 后端经 PresentPixels 写入 fb 映射；单缓冲直扫无需页翻转
}

bool PlatformWindowFBDev::PresentPixels(const std::uint8_t *pixels, int width, int height, int strideIn) {
    if (!impl_ || !created_ || !impl_->fbMap || !pixels) return false;
    if (width <= 0 || height <= 0 || width != impl_->width || height != impl_->height) return false;
    const std::size_t rowBytes = static_cast<std::size_t>(width) * 4;
    if (strideIn < 0 || static_cast<std::size_t>(strideIn) < rowBytes) return false;
    const std::size_t dstStride = static_cast<std::size_t>(impl_->stride);
    std::uint8_t *dstBase = impl_->fbMap;
    // GBM ARGB8888 内存序 B,G,R,A；fbdev XRGB8888（r16/g8/b0）字节序一致，
    // 直接逐行 memcpy（alpha 被 X 忽略），避免逐像素重排。
    if (impl_->redOffset == 16 && impl_->greenOffset == 8 && impl_->blueOffset == 0 && impl_->alphaLen == 0) {
        for (int y = 0; y < height; ++y) {
            std::memcpy(dstBase + static_cast<std::size_t>(y) * dstStride,
                        pixels + static_cast<std::size_t>(y) * static_cast<std::size_t>(strideIn), rowBytes);
        }
        return true;
    }
    for (int y = 0; y < height; ++y) {
        const std::uint8_t *src = pixels + static_cast<std::size_t>(y) * static_cast<std::size_t>(strideIn);
        auto *dst = reinterpret_cast<std::uint32_t *>(dstBase + static_cast<std::size_t>(y) * dstStride);
        for (int x = 0; x < width; ++x) {
            const std::uint32_t b = src[static_cast<std::size_t>(x) * 4 + 0];
            const std::uint32_t g = src[static_cast<std::size_t>(x) * 4 + 1];
            const std::uint32_t r = src[static_cast<std::size_t>(x) * 4 + 2];
            std::uint32_t v = (r << impl_->redOffset) | (g << impl_->greenOffset) | (b << impl_->blueOffset);
            if (impl_->alphaLen == 8) {
                v |= static_cast<std::uint32_t>(src[static_cast<std::size_t>(x) * 4 + 3]) << impl_->alphaOffset;
            }
            dst[x] = v;
        }
    }
    return true;
}

void PlatformWindowFBDev::PollEvents() {
    if (impl_) impl_->DrainInput();
}

int PlatformWindowFBDev::BeginBlockingPoll(bool *readHeld) {
    if (readHeld) *readHeld = true;
    if (!impl_ || impl_->epollFd < 0 || impl_->inputs.empty()) return -1;
    return impl_->epollFd;
}

void PlatformWindowFBDev::WaitEvents() {
    if (!impl_ || impl_->epollFd < 0 || impl_->inputs.empty()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
        return;
    }
    pollfd pfd{impl_->epollFd, POLLIN, 0};
    ::poll(&pfd, 1, 16);
    impl_->DrainInput();
}

void PlatformWindowFBDev::SetRawEventCallback(RawEventCallback callback) {
    rawCallback_ = std::move(callback);
}

void PlatformWindowFBDev::SetDecoration(WindowDecoration decoration) {
    (void)decoration;    // 全屏接管无装饰语义，恒 no-op
}

void PlatformWindowFBDev::SetShape(const std::vector<std::pair<int, int>> &polygon) {
    (void)polygon;    // 无合成器，形状窗口不可表达
}

void PlatformWindowFBDev::SetShapeMask(const std::uint8_t *maskData, int width, int height) {
    (void)maskData;
    (void)width;
    (void)height;
}

void PlatformWindowFBDev::SetResizable(bool resizable) {
    (void)resizable;    // 全屏接管恒可"调整"为当前 mode，无语义
}

PlatformWindowFBDev *AsFbdevWindow(PlatformWindow *window) {
    // fbdev 构建下窗口唯一实现即本类；dynamic_cast 只在初始化期调用一次
    return dynamic_cast<PlatformWindowFBDev *>(window);
}
