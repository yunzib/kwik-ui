// PlatformWindowDRM —— KMS 直出（无合成器）
//
// 职责：打开 /dev/dri/cardN → 挑 connected connector + preferred mode →
// 保存原 CRTC → 双 dumb buffer（黑色）SetCrtc 接管 → Present 页翻转。
// GPU 路径不经过 dumb buffer：渲染器导出 dma-buf，经 PresentDmabuf 导入
// 成 FB 后同样走页翻转。Destroy 恢复原 CRTC 并释放全部资源。
//
// 页翻转同步：drmModePageFlip(DRM_MODE_PAGE_FLIP_EVENT) + poll(drm fd) +
// drmHandleEvent，100ms 超时保护；翻页完成前不返回，渲染器可安全复用图像。

#include <drm_fourcc.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <sys/epoll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include <cerrno>
#include <cstring>

#include "input_evdev.h"    // evdev→VK/文本键表（与 Wayland 共用）

#include "kwik/platform/window_drm.h"

#include "kwik/core/log.h"
#include "kwik/event/event.h"
#include "kwik/std_umbrella.h"

namespace {

constexpr int kFlipTimeoutMs = 100;

/** 打开第一块可用的 DRM card（通常是 card0） */
int OpenCard() {
    for (int i = 0; i < 10; ++i) {
        std::string path = "/dev/dri/card" + std::to_string(i);
        int fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
        if (fd >= 0) return fd;
    }
    return -1;
}

/** 连接器上的首选 mode；无 preferred 标记时取第一个 */
const drmModeModeInfo *PickMode(const drmModeConnector *conn) {
    for (int i = 0; i < conn->count_modes; ++i) {
        if (conn->modes[i].type & DRM_MODE_TYPE_PREFERRED) return &conn->modes[i];
    }
    return conn->count_modes > 0 ? &conn->modes[0] : nullptr;
}

/** 与 libdrm 文档一致的 64 位毫秒时钟 */
std::uint64_t NowMs() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

/** EVIOCGBIT 位图测试（bits 为 unsigned long 数组，code 为 EV_KEY/ABS_* 等） */
template <std::size_t N>
bool TestBit(const unsigned long (&bits)[N], int code) {
    const std::size_t idx = static_cast<std::size_t>(code) / (8 * sizeof(unsigned long));
    return idx < N && (bits[idx] & (1UL << (code % (8 * sizeof(unsigned long))))) != 0;
}

}    // namespace

struct PlatformWindowDRM::Impl {
    struct Dumb {
        std::uint32_t fb = 0;
        std::uint32_t handle = 0;
        std::uint32_t stride = 0;
        std::uint64_t size = 0;
        void *map = nullptr;
    };

    int fd = -1;
    std::uint32_t connectorId = 0;
    std::uint32_t crtcId = 0;
    std::uint32_t dpmsProp = 0;
    drmModeModeInfo mode{};
    drmModeCrtc *savedCrtc = nullptr;

    Dumb dumb[2];
    int front = 0;
    int back = 1;
    bool haveFrame = false;    // CRTC 已指向本窗口的某个 FB
    bool flipPending = false;

    // PresentDmabuf 的延迟回收：新帧翻页完成后才释放上一帧的 FB/GEM 句柄
    std::uint32_t pendingFb = 0;
    std::uint32_t pendingHandle = 0;
    // 已提交 pageFlip 但 WaitFlip 超时/出错、尚未确认完成的帧：内核可能稍后
    // 仍将它翻到扫描输出，不能立即 RmFB/关 GEM handle；确认完成（晋升为
    // pending）或 Reset 解除 CRTC 引用后才释放。
    std::uint32_t uncertainFb = 0;
    std::uint32_t uncertainHandle = 0;

    int width = 0;
    int height = 0;

    // ── evdev 输入（无合成器）──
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
    PlatformWindowDRM *owner = nullptr;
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
    bool PickOutput();
    bool SetupDumb();
    void FindDpms();
    bool SetDpms(std::uint32_t value);
    bool PresentFb(std::uint32_t fb, bool *submitted = nullptr);
    bool WaitFlip();
    bool ImportAndPresent(int dmabufFd, std::uint32_t stride, std::uint32_t offset,
                          std::uint64_t modifier);
    void ReleasePending();
    void Reset();

    static void OnFlip(int, unsigned, unsigned, unsigned, void *data) {
        static_cast<Impl *>(data)->flipPending = false;
    }
};

// ================================================================
// evdev 输入 —— 无合成器：直接读 /dev/input/event*
//
// 触摸：单主触点，BTN_TOUCH 或 ABS_MT_TRACKING_ID 定按下/抬起，EV_ABS 更新
// 坐标，SYN_REPORT 成帧后发 Down/Move/Up；原始量程用 EVIOCGABS 映射到屏。
// 键盘：EV_KEY → 共享键表（VK + US 文本），修饰位本地维护。
// 所有 fd 注册进 epoll，主循环 poll 一个 fd 即可（BeginBlockingPoll）。
// ================================================================
bool PlatformWindowDRM::Impl::SetupInput() {
    epollFd = ::epoll_create1(EPOLL_CLOEXEC);
    if (epollFd < 0) {
        Log::warn("PlatformWindowDRM: epoll_create1 失败: {}（输入不可用）", std::strerror(errno));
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
            Log::warn("PlatformWindowDRM: epoll_ctl({}) 失败: {}", path, std::strerror(errno));
            ::close(fd);
            continue;
        }
        Log::info("PlatformWindowDRM: 输入设备 {}（{}，X {}..{}，Y {}..{}）", path,
                  dev.touch ? "touch" : "keyboard", dev.xMin, dev.xMax, dev.yMin, dev.yMax);
        inputs.push_back(dev);
    }

    if (inputs.empty()) {
        Log::info("PlatformWindowDRM: 未发现 evdev 触摸/键盘设备");
    }
    return true;
}

void PlatformWindowDRM::Impl::CloseInput() {
    for (InputDev &d : inputs) {
        if (d.fd >= 0) ::close(d.fd);
    }
    inputs.clear();
    if (epollFd >= 0) {
        ::close(epollFd);
        epollFd = -1;
    }
}

void PlatformWindowDRM::Impl::DrainInput() {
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
        if (n < 8) return;    // 已排空（下一次 epoll_wait 还会再确认一次）
    }
}

void PlatformWindowDRM::Impl::ReadDevice(InputDev &dev) {
    input_event evs[64];
    for (;;) {
        const ssize_t n = ::read(dev.fd, evs, sizeof(evs));
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) return;
            if (errno == EINTR) continue;
            Log::warn("PlatformWindowDRM: 读输入设备失败: {}", std::strerror(errno));
            return;
        }
        if (n == 0) return;
        const std::size_t count = static_cast<std::size_t>(n) / sizeof(input_event);
        for (std::size_t i = 0; i < count; ++i) HandleInputEvent(dev, evs[i]);
    }
}

void PlatformWindowDRM::Impl::HandleInputEvent(InputDev &dev, const input_event &ev) {
    if (dev.keyboard && ev.type == EV_KEY) {
        HandleKeyEvent(ev);
        return;
    }
    if (dev.touch && (ev.type == EV_ABS || ev.type == EV_KEY || ev.type == EV_SYN)) {
        // 内核输入队列丢事件（SYN_DROPPED）：触点状态不可信 → 合成 PointerCancel
        // 收尾在途拖拽/选区，清空按压态等待下一完整触点序列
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

void PlatformWindowDRM::Impl::HandleKeyEvent(const input_event &ev) {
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

    // 文本输入由翻译槽产出（默认 US 表；Ctrl/Alt 组合与 Caps/Shift 折算在槽内处理）
    if (ev.value == 1 && tr.charCode != 0) {
        RawEvent t;
        t.device = RawEvent::Device::Keyboard;
        t.action = RawEvent::Action::TextInput;
        t.charCode = tr.charCode;
        Send(t);
    }
}

void PlatformWindowDRM::Impl::HandleTouchEvent(InputDev &dev, const input_event &ev) {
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
        // 一帧结束：按本帧累积的边沿/位移发事件（与 Wayland wl_touch 同语义）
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

void PlatformWindowDRM::Impl::EmitTouch(InputDev &dev, RawEvent::Action action, float pressure) {
    RawEvent e;
    e.device = RawEvent::Device::Touch;
    e.action = action;
    e.x = MapX(dev);
    e.y = MapY(dev);
    e.pointerId = 1;
    e.button = 1;    // 触摸视为左键（与 Wayland/Android 同口径）
    e.pressure = pressure;
    Send(e);
}

std::uint32_t PlatformWindowDRM::Impl::Mods() const {
    return (kCtrl ? 1u : 0u) | (kShift ? 2u : 0u) | (kAlt ? 4u : 0u) | (kMeta ? 8u : 0u);
}

float PlatformWindowDRM::Impl::MapX(const InputDev &dev) const {
    const int range = dev.xMax - dev.xMin;
    float x = range > 0 ? static_cast<float>(dev.rawX - dev.xMin) * (width - 1) / range
                        : static_cast<float>(dev.rawX);
    return std::clamp(x, 0.0f, static_cast<float>(std::max(0, width - 1)));
}

float PlatformWindowDRM::Impl::MapY(const InputDev &dev) const {
    const int range = dev.yMax - dev.yMin;
    float y = range > 0 ? static_cast<float>(dev.rawY - dev.yMin) * (height - 1) / range
                        : static_cast<float>(dev.rawY);
    return std::clamp(y, 0.0f, static_cast<float>(std::max(0, height - 1)));
}

void PlatformWindowDRM::Impl::Send(const RawEvent &e) {
    if (owner && owner->rawCallback_) owner->rawCallback_(e);
}

bool PlatformWindowDRM::Impl::Open() {
    fd = OpenCard();
    if (fd < 0) {
        Log::error("PlatformWindowDRM: 打不开 /dev/dri/card*: {}", std::strerror(errno));
        return false;
    }
    // Weston 等合成器仍占用时 drmSetMaster 会失败——SetCrtc/PageFlip 随后也会失败，
    // 这里只警告，让后续调用给出具体错误。
    if (drmSetMaster(fd) != 0) {
        Log::warn("PlatformWindowDRM: drmSetMaster 失败: {}（Weston 是否仍在运行？）",
                  std::strerror(errno));
    }
    return true;
}

bool PlatformWindowDRM::Impl::PickOutput() {
    drmModeRes *res = drmModeGetResources(fd);
    if (!res) {
        Log::error("PlatformWindowDRM: drmModeGetResources 失败: {}", std::strerror(errno));
        return false;
    }

    // 优先选已经绑定 encoder（即当前控制台/合成器正在用）的连接器；
    // 没有则退到第一个 connected 且有 mode 的连接器。
    drmModeConnector *chosen = nullptr;
    for (int pass = 0; pass < 2 && !chosen; ++pass) {
        for (int i = 0; i < res->count_connectors && !chosen; ++i) {
            drmModeConnector *conn = drmModeGetConnector(fd, res->connectors[i]);
            if (!conn) continue;
            const bool usable = conn->connection == DRM_MODE_CONNECTED &&
                                conn->count_modes > 0;
            const bool active = conn->encoder_id != 0;
            if (usable && (pass == 1 || active)) {
                chosen = conn;
            } else {
                drmModeFreeConnector(conn);
            }
        }
    }
    if (!chosen) {
        Log::error("PlatformWindowDRM: 没有 connected 且带 mode 的连接器");
        drmModeFreeResources(res);
        return false;
    }

    connectorId = chosen->connector_id;
    const drmModeModeInfo *mode = PickMode(chosen);
    if (!mode) {
        Log::error("PlatformWindowDRM: 连接器 {} 无可用 mode", connectorId);
        drmModeFreeConnector(chosen);
        drmModeFreeResources(res);
        return false;
    }
    this->mode = *mode;
    width = mode->hdisplay;
    height = mode->vdisplay;

    // encoder → CRTC：优先连接器当前绑定的 CRTC，否则取 encoder 可用 CRTC 的第一个
    if (chosen->encoder_id != 0) {
        drmModeEncoder *enc = drmModeGetEncoder(fd, chosen->encoder_id);
        if (enc) {
            if (enc->crtc_id != 0) {
                crtcId = enc->crtc_id;
            } else {
                for (int i = 0; i < res->count_crtcs; ++i) {
                    if (enc->possible_crtcs & (1u << i)) {
                        crtcId = res->crtcs[i];
                        break;
                    }
                }
            }
            drmModeFreeEncoder(enc);
        }
    }
    if (crtcId == 0 && res->count_crtcs > 0) crtcId = res->crtcs[0];

    Log::info("PlatformWindowDRM: connector {} mode {}x{}@{}{} crtc {}",
              connectorId, mode->hdisplay, mode->vdisplay, mode->vrefresh,
              (mode->type & DRM_MODE_TYPE_PREFERRED) ? " preferred" : "", crtcId);

    drmModeFreeConnector(chosen);
    drmModeFreeResources(res);

    if (crtcId == 0) {
        Log::error("PlatformWindowDRM: 没有可用 CRTC");
        return false;
    }
    savedCrtc = drmModeGetCrtc(fd, crtcId);
    return true;
}

bool PlatformWindowDRM::Impl::SetupDumb() {
    for (int i = 0; i < 2; ++i) {
        Dumb &d = dumb[i];
        if (drmModeCreateDumbBuffer(fd, static_cast<std::uint32_t>(width),
                                    static_cast<std::uint32_t>(height), 32, 0, &d.handle,
                                    &d.stride, &d.size) != 0) {
            Log::error("PlatformWindowDRM: create dumb[{}] 失败: {}", i, std::strerror(errno));
            return false;
        }
        if (drmModeAddFB(fd, static_cast<std::uint32_t>(width),
                         static_cast<std::uint32_t>(height), 24, 32, d.stride, d.handle,
                         &d.fb) != 0) {
            Log::error("PlatformWindowDRM: addFB[{}] 失败: {}", i, std::strerror(errno));
            return false;
        }
        std::uint64_t offset = 0;
        if (drmModeMapDumbBuffer(fd, d.handle, &offset) != 0) {
            Log::error("PlatformWindowDRM: map dumb[{}] 失败: {}", i, std::strerror(errno));
            return false;
        }
        d.map = ::mmap(nullptr, d.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, offset);
        if (d.map == MAP_FAILED) {
            d.map = nullptr;
            Log::error("PlatformWindowDRM: mmap dumb[{}] 失败: {}", i, std::strerror(errno));
            return false;
        }
        std::memset(d.map, 0, d.size);    // 接管瞬间先给黑屏，避免残留
    }

    // 立刻 SetCrtc 到黑帧：Create/Show 返回时屏幕已归本窗口
    if (drmModeSetCrtc(fd, crtcId, dumb[front].fb, 0, 0, &connectorId, 1, &mode) != 0) {
        Log::error("PlatformWindowDRM: 初始 SetCrtc 失败: {}（缺 DRM master？）",
                   std::strerror(errno));
        return false;
    }
    haveFrame = true;
    return true;
}

void PlatformWindowDRM::Impl::FindDpms() {
    drmModeConnector *conn = drmModeGetConnector(fd, connectorId);
    if (!conn) return;
    for (int i = 0; i < conn->count_props; ++i) {
        drmModePropertyPtr prop = drmModeGetProperty(fd, conn->props[i]);
        if (prop && std::strcmp(prop->name, "DPMS") == 0) dpmsProp = prop->prop_id;
        if (prop) drmModeFreeProperty(prop);
        if (dpmsProp != 0) break;
    }
    drmModeFreeConnector(conn);
}

bool PlatformWindowDRM::Impl::SetDpms(std::uint32_t value) {
    if (dpmsProp == 0) return false;
    if (drmModeConnectorSetProperty(fd, connectorId, dpmsProp, value) != 0) {
        Log::warn("PlatformWindowDRM: DPMS={} 失败: {}", value, std::strerror(errno));
        return false;
    }
    return true;
}

bool PlatformWindowDRM::Impl::WaitFlip() {
    if (!flipPending) return true;
    const std::uint64_t deadline = NowMs() + kFlipTimeoutMs;
    drmEventContext evctx{};
    evctx.version = 2;
    evctx.page_flip_handler = &Impl::OnFlip;

    while (flipPending) {
        const std::uint64_t now = NowMs();
        if (now >= deadline) {
            // 超时不清 flipPending：事件可能稍后才到，调用方须保留对应 FB，
            // 等待下次确认或 Reset 解除 CRTC 引用后再释放。
            Log::warn("PlatformWindowDRM: 页翻转超时（{}ms），保留挂起状态待确认", kFlipTimeoutMs);
            return false;
        }
        pollfd pfd{fd, POLLIN, 0};
        const int r = ::poll(&pfd, 1, static_cast<int>(deadline - now));
        if (r < 0) {
            if (errno == EINTR) continue;
            Log::warn("PlatformWindowDRM: poll(drm) 失败: {}", std::strerror(errno));
            return false;
        }
        if (r == 0) {
            Log::warn("PlatformWindowDRM: 页翻转超时（{}ms），保留挂起状态待确认", kFlipTimeoutMs);
            return false;
        }
        if (drmHandleEvent(fd, &evctx) != 0) {
            Log::warn("PlatformWindowDRM: drmHandleEvent 失败: {}", std::strerror(errno));
            return false;
        }
    }
    return true;
}

bool PlatformWindowDRM::Impl::PresentFb(std::uint32_t fb, bool *submitted) {
    if (submitted) *submitted = false;
    if (flipPending) {
        // 上一帧仍在飞：先收掉；仍超时/失败则不提交新 flip（避免 EBUSY 与
        // 覆盖待确认的帧），由调用方保留资源稍后重试。
        if (!WaitFlip()) return false;
        // 上一次超时的 flip 现已确认完成：它成为当前扫描输出，旧 pending 可释放
        if (uncertainFb != 0) {
            if (pendingFb != 0) drmModeRmFB(fd, pendingFb);
            if (pendingHandle != 0) drmCloseBufferHandle(fd, pendingHandle);
            pendingFb = uncertainFb;
            pendingHandle = uncertainHandle;
            uncertainFb = 0;
            uncertainHandle = 0;
        }
    }
    flipPending = true;
    if (drmModePageFlip(fd, crtcId, fb, DRM_MODE_PAGE_FLIP_EVENT, this) != 0) {
        flipPending = false;
        Log::warn("PlatformWindowDRM: pageFlip 失败: {}", std::strerror(errno));
        return false;
    }
    if (submitted) *submitted = true;
    return WaitFlip();
}

bool PlatformWindowDRM::Impl::ImportAndPresent(int dmabufFd, std::uint32_t stride,
                                               std::uint32_t offset, std::uint64_t modifier) {
    std::uint32_t handle = 0;
    if (drmPrimeFDToHandle(fd, dmabufFd, &handle) != 0) {
        Log::warn("PlatformWindowDRM: primeFDToHandle 失败: {}", std::strerror(errno));
        return false;
    }
    const std::uint32_t handles[4] = {handle, 0, 0, 0};
    const std::uint32_t pitches[4] = {stride, 0, 0, 0};
    const std::uint32_t offsets[4] = {offset, 0, 0, 0};
    const std::uint64_t modifiers[4] = {modifier, 0, 0, 0};
    std::uint32_t fb = 0;
    // Vulkan 侧是 B8G8R8A8_UNORM（内存序 B,G,R,A）。KMS 按 XRGB8888 扫描：
    // 字节序相同，alpha 被忽略——UI 全不透明，避免 VOP 走 alpha 混合路径。
    constexpr std::uint32_t kScanoutFormat = DRM_FORMAT_XRGB8888;
    int addResult = 0;
    if (modifier == 0) {
        // 线性缓冲无需 modifier 信息：走经典 AddFB2（rockchip 页翻转对此路径
        // 已验证；带 DRM_MODE_FB_MODIFIERS 的 ARGB 组合会被 VOP 拒绝）
        addResult = drmModeAddFB2(fd, static_cast<std::uint32_t>(width),
                                  static_cast<std::uint32_t>(height), kScanoutFormat, handles,
                                  pitches, offsets, &fb, 0);
    } else {
        addResult = drmModeAddFB2WithModifiers(
            fd, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height),
            kScanoutFormat, handles, pitches, offsets, modifiers, &fb, DRM_MODE_FB_MODIFIERS);
    }
    if (addResult != 0) {
        Log::warn("PlatformWindowDRM: addFB2(modifier={:#x}, stride={}, offset={}) 失败: {}",
                  modifier, stride, offset, std::strerror(errno));
        drmCloseBufferHandle(fd, handle);
        return false;
    }
    bool submitted = false;
    if (!PresentFb(fb, &submitted)) {
        if (submitted) {
            // pageFlip 已入队但 WaitFlip 超时/出错：不能立即 RmFB/关 handle，
            // 内核可能稍后仍翻到该 FB；记入待确认槽，确认或 Reset 时再释放。
            if (uncertainFb != 0) {
                // 理论上 PresentFb 在旧 flip 未确认前不会再提交新 flip；防御性清理
                drmModeRmFB(fd, uncertainFb);
                if (uncertainHandle != 0) drmCloseBufferHandle(fd, uncertainHandle);
            }
            uncertainFb = fb;
            uncertainHandle = handle;
        } else {
            // 未提交成功（pageFlip 失败或上一 flip 仍挂起）：安全立即释放
            drmModeRmFB(fd, fb);
            drmCloseBufferHandle(fd, handle);
        }
        return false;
    }
    // 新帧已完成翻转：上一帧的 FB 不再被扫描，可以安全释放
    if (pendingFb != 0) drmModeRmFB(fd, pendingFb);
    if (pendingHandle != 0) drmCloseBufferHandle(fd, pendingHandle);
    pendingFb = fb;
    pendingHandle = handle;
    return true;
}

void PlatformWindowDRM::Impl::ReleasePending() {
    if (pendingFb != 0) {
        drmModeRmFB(fd, pendingFb);
        pendingFb = 0;
    }
    if (pendingHandle != 0) {
        drmCloseBufferHandle(fd, pendingHandle);
        pendingHandle = 0;
    }
    if (uncertainFb != 0) {
        drmModeRmFB(fd, uncertainFb);
        uncertainFb = 0;
    }
    if (uncertainHandle != 0) {
        drmCloseBufferHandle(fd, uncertainHandle);
        uncertainHandle = 0;
    }
}

void PlatformWindowDRM::Impl::Reset() {
    CloseInput();
    if (fd >= 0 && flipPending) {
        // 尽量先收割未完成页翻转事件，避免随后解除 CRTC / 释放 FB 时内核仍引用
        WaitFlip();
    }
    // 先恢复接管前的 CRTC（或关闭本窗口接管的 CRTC）解除扫描输出引用，
    // 再释放 pending/uncertain/dumb FB 与 GEM handle——顺序反了会 RmFB
    // 仍在扫描的帧缓冲。
    bool detached = !haveFrame;
    if (fd >= 0 && crtcId != 0 && haveFrame) {
        bool restored = false;
        if (savedCrtc && savedCrtc->buffer_id != 0 && savedCrtc->mode.clock != 0) {
            if (drmModeSetCrtc(fd, savedCrtc->crtc_id, savedCrtc->buffer_id, savedCrtc->x,
                               savedCrtc->y, &connectorId, 1, &savedCrtc->mode) == 0) {
                restored = true;
            } else {
                Log::warn("PlatformWindowDRM: 恢复原 CRTC 失败: {}", std::strerror(errno));
            }
        }
        if (!restored) {
            // 原 CRTC 本就无 buffer/mode（关闭态）或恢复失败：显式关闭本窗口
            // 接管的 CRTC，不能跳过，否则下面 RmFB 会释放仍在扫描的 FB。
            if (drmModeSetCrtc(fd, crtcId, 0, 0, 0, nullptr, 0, nullptr) == 0) {
                restored = true;
            } else {
                Log::warn("PlatformWindowDRM: 关闭接管 CRTC 失败: {}", std::strerror(errno));
            }
        }
        detached = restored;
    }
    if (savedCrtc) {
        drmModeFreeCrtc(savedCrtc);
        savedCrtc = nullptr;
    }
    if (fd >= 0 && !detached) {
        Log::warn("PlatformWindowDRM: CRTC 未成功解除引用，继续收尾释放（可能产生 EBUSY 告警）");
    }
    if (fd >= 0) ReleasePending();
    for (Dumb &d : dumb) {
        if (d.map) {
            ::munmap(d.map, d.size);
            d.map = nullptr;
        }
        if (d.fb != 0) {
            if (fd >= 0) drmModeRmFB(fd, d.fb);
            d.fb = 0;
        }
        if (d.handle != 0) {
            if (fd >= 0) drmModeDestroyDumbBuffer(fd, d.handle);
            d.handle = 0;
        }
    }
    if (fd >= 0) {
        drmDropMaster(fd);
        ::close(fd);
        fd = -1;
    }
    haveFrame = false;
    flipPending = false;
}

PlatformWindowDRM::PlatformWindowDRM() = default;
PlatformWindowDRM::~PlatformWindowDRM() { Destroy(); }

bool PlatformWindowDRM::Create(const std::string &title, int width, int height) {
    (void)title;
    if (created_) return true;
    impl_ = std::make_unique<Impl>();
    if (!impl_->Open()) {
        impl_.reset();
        return false;
    }
    if (!impl_->PickOutput() || !impl_->SetupDumb()) {
        impl_->Reset();
        impl_.reset();
        return false;
    }
    impl_->FindDpms();
    impl_->owner = this;
    impl_->SetupInput();    // 无输入设备也继续（纯显示可用）
    width_ = impl_->width;
    height_ = impl_->height;
    created_ = true;
    if (width != width_ || height != height_) {
        Log::info("PlatformWindowDRM: 请求 {}x{}，按面板 mode 使用 {}x{}", width, height,
                  width_, height_);
    }
    return true;
}

void PlatformWindowDRM::Destroy() {
    if (impl_) {
        impl_->Reset();
        impl_.reset();
    }
    created_ = false;
    width_ = 0;
    height_ = 0;
}

void PlatformWindowDRM::Show() {
    if (impl_) impl_->SetDpms(DRM_MODE_DPMS_ON);
}

void PlatformWindowDRM::Hide() {
    if (impl_) impl_->SetDpms(DRM_MODE_DPMS_OFF);
}

void PlatformWindowDRM::GetSize(int *width, int *height) const {
    if (width) *width = width_;
    if (height) *height = height_;
}

// 物理像素直出，无缩放策略；引入 per-connector 缩放时此处变更
float PlatformWindowDRM::GetDpiScale() const { return 1.0f; }

int PlatformWindowDRM::GetDeviceFd() const { return impl_ ? impl_->fd : -1; }

void PlatformWindowDRM::GetScreenWorkArea(int *width, int *height) {
    if (width_ > 0 && height_ > 0) {
        if (width) *width = width_;
        if (height) *height = height_;
        return;
    }
    // Create 前探测：借一次 card 打开取面板 mode，不接 master
    int w = 0;
    int h = 0;
    int fd = OpenCard();
    if (fd >= 0) {
        if (drmModeRes *res = drmModeGetResources(fd)) {
            for (int i = 0; i < res->count_connectors && w == 0; ++i) {
                drmModeConnector *conn = drmModeGetConnector(fd, res->connectors[i]);
                if (!conn) continue;
                if (conn->connection == DRM_MODE_CONNECTED) {
                    if (const drmModeModeInfo *m = PickMode(conn)) {
                        w = m->hdisplay;
                        h = m->vdisplay;
                    }
                }
                drmModeFreeConnector(conn);
            }
            drmModeFreeResources(res);
        }
        ::close(fd);
    }
    if (width) *width = w;
    if (height) *height = h;
}

bool PlatformWindowDRM::LockBackBuffer(void **pixels, int *stride) {
    if (!impl_ || !impl_->haveFrame) return false;
    Impl::Dumb &d = impl_->dumb[impl_->back];
    if (!d.map) return false;
    if (pixels) *pixels = d.map;
    if (stride) *stride = static_cast<int>(d.stride);
    return true;
}

void PlatformWindowDRM::UnlockBackBuffer() {}

void PlatformWindowDRM::Present() {
    if (!impl_ || !created_) return;
    Impl &im = *impl_;
    const int b = im.back;
    if (im.PresentFb(im.dumb[b].fb)) {
        im.front = b;
        im.back = 1 - b;
    }
}

bool PlatformWindowDRM::PresentDmabuf(int dmabufFd, std::uint32_t stride, std::uint32_t offset,
                                      std::uint64_t modifier) {
    if (!impl_ || !created_ || dmabufFd < 0) return false;
    return impl_->ImportAndPresent(dmabufFd, stride, offset, modifier);
}

void PlatformWindowDRM::PollEvents() {
    // 只排空 evdev 输入；drm fd 的页翻转事件由 Present 同步等待消费，
    // 主线程不得抢读（否则渲染线程 WaitFlip 会超时）
    if (impl_) impl_->DrainInput();
}

int PlatformWindowDRM::BeginBlockingPoll(bool *readHeld) {
    // 读权语义：epoll fd 由本窗口独占（无渲染线程并发读），标记已持读权，
    // 主循环空闲时可无限期阻塞；FinishBlockingPoll 保持默认 no-op。
    // 不标记会被主循环按 Wayland 协调逻辑钳到 4ms 轮询（实测空闲 3% CPU）。
    if (readHeld) *readHeld = true;
    if (!impl_ || impl_->epollFd < 0 || impl_->inputs.empty()) return -1;
    return impl_->epollFd;    // 输入 fd 聚合：主循环 poll 它即可被触摸/键盘唤醒
}

void PlatformWindowDRM::WaitEvents() {
    if (!impl_ || impl_->epollFd < 0 || impl_->inputs.empty()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
        return;
    }
    pollfd pfd{impl_->epollFd, POLLIN, 0};
    ::poll(&pfd, 1, 16);
    impl_->DrainInput();
}

void PlatformWindowDRM::SetRawEventCallback(RawEventCallback callback) {
    rawCallback_ = std::move(callback);
}

void PlatformWindowDRM::SetDecoration(WindowDecoration decoration) {
    (void)decoration;    // 全屏接管无装饰语义，恒 no-op
}

void PlatformWindowDRM::SetShape(const std::vector<std::pair<int, int>> &polygon) {
    (void)polygon;    // 无合成器，形状窗口不可表达
}

void PlatformWindowDRM::SetShapeMask(const std::uint8_t *maskData, int width, int height) {
    (void)maskData;
    (void)width;
    (void)height;
}

void PlatformWindowDRM::SetResizable(bool resizable) {
    (void)resizable;    // 全屏接管恒可"调整"为当前 mode，无语义
}

PlatformWindowDRM *AsDrmWindow(PlatformWindow *window) {
    // DRM 构建下窗口唯一实现即本类；dynamic_cast 只在初始化期调用一次
    return dynamic_cast<PlatformWindowDRM *>(window);
}
