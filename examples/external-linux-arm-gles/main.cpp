// ============================================================================
// examples/external-linux-arm-gles/main.cpp — KwiK UI Linux ARM GLES 3.0 示例入口
//
// 形态：Wayland 客户端（libdecor-0 无边框）+ OpenGL ES 3.0（设备 BSP 的
// vendor libmali / EGL/GLES，RK3566 Mali-G52）；不依赖 Vulkan/PanVK。
// 窗口 480×800 竖屏（设计稿），fullscreen 由 Weston 按实际面板逻辑尺寸下发。
//
// 资源定位：JS 与字体按可执行文件所在目录解析（/proc/self/exe），不依赖
// 启动时的 cwd——部署到设备目录后任意 cwd 启动都能找到 ui.js 与 fonts/。
// 也可用 argv[1] 覆盖 JS 入口（调试其它页面）。
// ============================================================================
#include <climits>
#include <memory>
#include <string>
#include <unistd.h>    // readlink（/proc/self/exe）

#include "kwik/app/application.h"
#include "kwik/core/log.h"
#include "kwik/platform/window.h"
#include "kwik/platform/window_wayland.h"
#include "kwik/render/backend.h"    // BackendType（显式指定 OpenGL ES 3.0）

#if defined(KWIK_DEMO_CRASH_TRACE)
#include <csignal>
#include <cstdio>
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

}    // namespace

int main(int argc, char **argv) {
    const std::string base = exeDir();
#if defined(KWIK_DEMO_CRASH_TRACE)
    installCrashTrace();
    std::fprintf(stderr, "[demo] trace installed, base=%s\n", base.c_str());
#endif

    // ── 平台窗口：无边框（标题栏由 JS 自绘），全屏铺满实际面板 ────────
    //    480×800 只是参考机设计稿；fullscreen 下窗口尺寸由合成器按面板
    //    逻辑尺寸下发，换屏自适应
    auto window = std::make_unique<PlatformWindowWayland>();
    WindowOptions opts;
    opts.decoration = WindowDecoration::Borderless;
    opts.resizable = false;
    opts.fullscreen = true;
#if defined(KWIK_DEMO_CRASH_TRACE)
    std::fprintf(stderr, "[demo] window->Create ...\n");
#endif
    if (!window->Create("KwiK UI · GLES", 480, 800, opts)) {
        Log::error("Wayland 窗口创建失败：检查 WAYLAND_DISPLAY / Weston 会话是否就绪");
        return -1;
    }
#if defined(KWIK_DEMO_CRASH_TRACE)
    std::fprintf(stderr, "[demo] window->Create ok\n");
#endif
    window->Show();
#if defined(KWIK_DEMO_CRASH_TRACE)
    std::fprintf(stderr, "[demo] window->Show ok\n");
#endif

    // ── UI 运行时：Debug 档从文件系统加载 JS（enableHotReload 缺省开启）──
    Application app;
    Application::RunConfig cfg;
    cfg.jsPath = argc > 1 ? argv[1] : base + "/ui.js";
    cfg.width = 480;
    cfg.height = 800;
    // 这是 GLES 专用示例：显式指定 OpenGL ES 3.0（不做自动探测/回退）。
    // 若链接的是 Vulkan-only SDK，启动时会明确报 unsupported backend type。
    cfg.backend = BackendType::OpenGLES;
    // 主字体优先设备系统字体；缺失时回退随示例部署的 NotoSansSC-Regular.ttf
    cfg.fontDirs = {base + "/fonts", "/usr/share/fonts/source-han-sans-cn", "/usr/share/fonts"};
    Log::info("[demo] js = {}", cfg.jsPath);
    Log::info("[demo] fonts = {} / 系统字体目录", base + "/fonts");
    Log::info("[demo] backend = OpenGL ES 3.0（显式指定）");
    app.createRuntime(*window, cfg);

    return app.run();
}
