// Android 应用入口——NativeActivity 壳 + JS 字节码嵌入（Release 形态）。
// JS 入口见 js/main.js（kwik_js 编译嵌入，Application 从字节码注册表加载）；
// 桌面 demo 集（test/example.cpp）不适用手机小屏，JS 独立维护。
// 构建与 APK 打包见 docs/Android开发指南.md 与本目录 build_apk.py。
#include <android_native_app_glue.h>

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

    // 等 surface（WaitEvents 阻塞在 glue looper 上，INIT_WINDOW 唤醒——
    // Vulkan surface 需要 ANativeWindow，框架渲染线程在 createRuntime 后建）
    while (!window->isReady()) {
        window->WaitEvents();
        window->PollEvents();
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
}
