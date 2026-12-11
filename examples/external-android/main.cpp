// Android 应用入口——KwikActivity（NativeActivity 子类）窗口壳 + JS 字节码
// 嵌入（Release 形态）。JS 入口见 js/main.js（kwik_js 编译嵌入，Application
// 从字节码注册表加载）；桌面 demo 集（test/example.cpp）不适用手机小屏，
// JS 独立维护。构建与 APK 打包见 docs/Android开发指南.md 与本目录 build_apk.py。
#include <android_native_app_glue.h>

#include <cstdlib>

#include "kwik/platform/window.h"
#include "kwik/platform/window_android.h"
#include "kwik/app/application.h"
#include "kwik/core/log.h"

/// NativeActivity 入口（glue 宏驱动；本线程 = 框架主线程）
void android_main(android_app *app) {
    Log::info("[demo] android_main enter");
    auto window = std::make_unique<PlatformWindowAndroid>();
    window->attach(app);
    window->Create("kwik-android", 0, 0);

    // 等 surface（KwikActivity 的 SurfaceView 经 JNI 下发，或普通
    // NativeActivity 壳的 glue INIT_WINDOW——Vulkan surface 需要
    // ANativeWindow，框架渲染线程在 createRuntime 后建）。
    // isClosing：Activity 在首帧前被销毁/被新实例接管 → 不再建运行时。
    while (!window->isReady() && !window->isClosing()) {
        window->WaitEvents();
        window->PollEvents();
    }
    if (!window->isReady()) {
        Log::info("[demo] surface 未就绪即退出（Activity 销毁/接管）");
        return;
    }

    Application app2;
    app2.createRuntime(*window, {
        .enableHotReload = false,           // 嵌入态：JS 走字节码注册表
        .fontDirs = {"/system/fonts"}       // 系统字体目录（应用可读）
    });
    {
        int dw = 0, dh = 0, waW = 0, waH = 0;
        window->GetSize(&dw, &dh);
        window->GetScreenWorkArea(&waW, &waH);
        Log::info("[demo] GetSize={}x{} workArea={}x{} dpiScale={:.3f}",
                  dw, dh, waW, waH, window->GetDpiScale());
    }
    app2.run();
    Log::info("[demo] android_main exit");
    // 进程级单例（字形图集/FontManager/TextureManager/QuickJS）不适合在
    // 系统缓存的进程里二次初始化：Activity 一旦销毁就结束进程（Qt for
    // Android 在 onDestroy 里 System.exit(0) 同款），下次点击冷启动。
    // 切后台/回桌面不销毁 Activity，surface 走挂起/重建，仍是热恢复。
    if (window->isActivityDestroyed() || !window->isSuperseded()) {
        Log::info("[demo] Activity 销毁 → 进程退出（下次冷启动）");
        std::exit(0);
    }
}
