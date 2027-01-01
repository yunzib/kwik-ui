// ============================================================================
// examples/external-linux-arm-drm-gles/main.cpp — KwiK UI DRM 裸屏 GLES 示例入口
//
// 形态：DRM/KMS 直出（无 Weston），OpenGL ES 3.0 + GBM 离屏渲染，dma-buf 零拷贝
// 交 PlatformWindowDRM::PresentDmabuf 完成 KMS 页翻转；不依赖 Vulkan/PanVK。
// 运行前提：Weston 已停止（/etc/init.d/S49weston stop），程序需 root 或
// video 组权限打开 /dev/dri/card0。
//
// `--kms-probe`：不启动 GLES/UI，直接软件画彩条跑 6 秒——用于验证
// KMS master/mode/页翻转/退出恢复；排查显示链路时先跑它再跑 UI。
//
// 资源定位：JS 与字体按可执行文件所在目录解析（/proc/self/exe），不依赖
// 启动时的 cwd。也可用 argv[1] 覆盖 JS 入口。
// ============================================================================
#include <chrono>
#include <climits>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <unistd.h>    // readlink（/proc/self/exe）

#include "kwik/app/application.h"
#include "kwik/core/log.h"
#include "kwik/platform/window_drm.h"
#include "kwik/render/backend.h"    // BackendType（显式指定 OpenGL ES 3.0）

#if defined(KWIK_DEMO_CRASH_TRACE)
#include <execinfo.h>

namespace {

/// 崩溃回溯（仅调试构建）：把 PC 链打到 stderr，配合 -rdynamic 与主机侧
/// addr2line 定位；嵌入式无 gdb 时的首帧排查手段。
void crashTrace(int sig) {
    void *frames[64];
    const int n = backtrace(frames, 64);
    char head[64];
    const int len = std::snprintf(head, sizeof(head), "\n[demo] caught signal %d\n", sig);
    (void)!::write(STDERR_FILENO, head, (std::size_t)len);
    backtrace_symbols_fd(frames, n, STDERR_FILENO);
    _exit(128 + sig);
}

void installCrashTrace() {
    for (int s : {SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE}) std::signal(s, crashTrace);
}

}    // namespace
#endif

namespace {

/// 可执行文件所在目录（末尾无 '/'）；失败退化为 "."（cwd 相对资源）
std::string exeDir() {
    char buf[PATH_MAX];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return ".";
    buf[n] = '\0';
    std::string path(buf);
    const auto slash = path.find_last_of('/');
    return slash == std::string::npos ? std::string(".") : path.substr(0, slash);
}

/// KMS 探针：软件路径彩条 + 移动方块，验证 KMS 接管与页翻转（不碰 GLES）
int runKmsProbe(PlatformWindowDRM &window) {
    window.Show();
    int w = 0, h = 0;
    window.GetSize(&w, &h);
    std::printf("kms-probe: mode %dx%d dpi %.2f\n", w, h, window.GetDpiScale());

    static const unsigned char bars[8][3] = {
        {255, 255, 255}, {255, 255, 0}, {0, 255, 255}, {0, 255, 0},
        {255, 0, 255},   {255, 0, 0},   {0, 0, 255},   {0, 0, 0},
    };
    const auto start = std::chrono::steady_clock::now();
    int frame = 0;
    while (std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::steady_clock::now() - start)
               .count() < 6) {
        void *pixels = nullptr;
        int stride = 0;
        if (!window.LockBackBuffer(&pixels, &stride)) {
            std::fprintf(stderr, "kms-probe: LockBackBuffer failed\n");
            return 1;
        }
        auto *base = static_cast<unsigned char *>(pixels);
        for (int y = 0; y < h; ++y) {
            unsigned char *row = base + static_cast<std::size_t>(y) * stride;
            for (int x = 0; x < w; ++x) {
                const unsigned char *c = bars[x * 8 / w];
                row[x * 4 + 0] = c[2];
                row[x * 4 + 1] = c[1];
                row[x * 4 + 2] = c[0];
                row[x * 4 + 3] = 0xFF;
            }
        }
        const int bx = (frame * 8) % (w - 80);
        for (int y = h / 2 - 40; y < h / 2 + 40; ++y) {
            unsigned char *row = base + static_cast<std::size_t>(y) * stride;
            std::memset(row + bx * 4, 0xFF, 80 * 4);
        }
        window.UnlockBackBuffer();
        window.Present();
        ++frame;
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    std::printf("kms-probe: presented %d frames\n", frame);
    window.Destroy();
    std::printf("kms-probe: destroyed (CRTC restored)\n");
    return 0;
}

}    // namespace

int main(int argc, char **argv) {
    const std::string base = exeDir();
#if defined(KWIK_DEMO_CRASH_TRACE)
    installCrashTrace();
    std::fprintf(stderr, "[demo] trace installed, base=%s\n", base.c_str());
#endif

    const bool kmsProbe = argc > 1 && std::strcmp(argv[1], "--kms-probe") == 0;

    // ── DRM 窗口：全屏接管面板原生 mode（480×800 只是参考值，实际由 mode 决定）──
    auto window = std::make_unique<PlatformWindowDRM>();
    if (!window->Create("KwiK UI · DRM GLES", 480, 800)) {
        Log::error("DRM 窗口创建失败：Weston 是否已停止？权限（root/video）是否足够？");
        return -1;
    }
    if (kmsProbe) return runKmsProbe(*window);

    window->Show();

    // ── UI 运行时：Debug 档从文件系统加载 JS（enableHotReload 缺省开启）──
    Application app;
    Application::RunConfig cfg;
    cfg.jsPath = argc > 1 ? argv[1] : base + "/ui.js";
    cfg.width = 480;
    cfg.height = 800;
    // GLES 专用 DRM 示例：显式指定 OpenGL ES 3.0（不做自动探测/回退）
    cfg.backend = BackendType::OpenGLES;
    cfg.fontDirs = {base + "/fonts", "/usr/share/fonts/source-han-sans-cn", "/usr/share/fonts"};
    Log::info("[demo] js = {}", cfg.jsPath);
    Log::info("[demo] fonts = {} / 系统字体目录", base + "/fonts");
    Log::info("[demo] backend = OpenGL ES 3.0（显式指定，DRM-GBM）");
    app.createRuntime(*window, cfg);

    return app.run();
}
