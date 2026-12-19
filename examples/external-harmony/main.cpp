// 鸿蒙应用入口——napi 薄壳：XComponent(surface) 回调 → PlatformWindowHarmony，
// 框架运行时跑在独立原生线程（ArkUI 线程只做回调入队 + eventfd 唤醒）。
// JS 入口见 js/main.js（kwik_js 编译嵌入，Application 从字节码注册表加载）。
//
// 与 Android 壳的对应关系：
//   android_main（glue 主线程）      ↔ 本文件 frameworkMain（std::thread）
//   ANativeWindow_fromSurface        ↔ OnSurfaceCreated 下发的 OHNativeWindow*
//   AKeyEvent BACK → WindowBack      ↔ ArkTS onBackPress → entry.back()
//   ANativeActivity_finish           ↔ 未消费返回 → ArkTS terminateSelf
// 构建：见本目录 CMakeLists.txt 头注释（hmos.toolchain.cmake + cxx17 快照）。
#include <ace/xcomponent/native_interface_xcomponent.h>
#include <ace/xcomponent/native_xcomponent_key_event.h>
#include <napi/native_api.h>

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <thread>

#include "kwik/app/application.h"
#include "kwik/core/log.h"
#include "kwik/platform/window_harmony.h"

namespace {

PlatformWindowHarmony *g_window = nullptr;      // Init 首次构造，进程生命周期
napi_threadsafe_function g_backTsfn = nullptr;  // 根级返回未消费 → ArkTS 侧退出
std::once_flag g_startOnce;

// ============================================================================
// 框架主线程：等 surface + 密度就绪 → 建 Runtime → run()
// ============================================================================
void frameworkMain() {
    Log::info("[harmony] framework thread enter");
    PlatformWindowHarmony &window = *g_window;
    window.Create("kwik-harmony", 0, 0);

    // XComponent surface 异步下发；WaitEvents 阻塞在 eventfd（surface/密度
    // 任一到达即唤醒），事件留给后续 PollEvents 统一派发
    while (!window.isReady()) {
        window.WaitEvents();
        window.PollEvents();
    }

    Application app;
    app.createRuntime(window, {
        .enableHotReload = false,           // 嵌入态：JS 走字节码注册表
        .fontDirs = {"/system/fonts"}       // 系统字体目录（HarmonyOS Sans）
    });
    {
        int dw = 0, dh = 0, pw = 0, ph = 0;
        window.GetSize(&dw, &dh);
        window.GetPhysicalSize(&pw, &ph);
        Log::info("[demo] GetSize={}x{} physical={}x{} dpiScale={:.3f}",
                  dw, dh, pw, ph, window.GetDpiScale());
    }
    app.run();
    Log::info("[harmony] framework thread exit");
}

void startFramework() {
    std::call_once(g_startOnce, []() {
        try {
            std::thread thread(&frameworkMain);
            thread.detach();    // 进程生命周期；WindowClose 后 run() 返回、线程自然退出
        } catch (...) {
            Log::error("[harmony] framework thread 创建失败");
        }
    });
}

// ============================================================================
// napi 导出（Index.ets：entry.setDensity / entry.back / entry.setBackUnconsumedCallback）
// ============================================================================
napi_value SetDensity(napi_env env, napi_callback_info info) {
    std::size_t argc = 1;
    napi_value arg = nullptr;
    napi_get_cb_info(env, info, &argc, &arg, nullptr, nullptr);
    double dpi = 160.0;
    if (arg == nullptr || napi_get_value_double(env, arg, &dpi) != napi_ok || dpi <= 0) {
        return nullptr;
    }
    if (g_window) g_window->setDensity(static_cast<float>(dpi));
    Log::info("[harmony] setDensity dpi={:.0f} scale={:.3f}", dpi, dpi / 160.0);
    return nullptr;
}

// insets（安全区四边 + 键盘高度，逻辑像素 vp；ArkTS 侧按密度换算后下传）
napi_value SetInsets(napi_env env, napi_callback_info info) {
    std::size_t argc = 5;
    napi_value args[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    double v[5] = {0, 0, 0, 0, 0};
    for (std::size_t i = 0; i < 5 && i < argc; ++i) {
        if (args[i] == nullptr || napi_get_value_double(env, args[i], &v[i]) != napi_ok) v[i] = 0;
    }
    if (g_window) {
        g_window->setInsets(static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2]),
                            static_cast<float>(v[3]), static_cast<float>(v[4]));
    }
    return nullptr;
}

// 同步返回 true：把系统返回键完全交给框架（树逐级消费；根级未消费 →
// EventRouter → CloseWindow → setBackUnconsumedCallback 的 ArkTS 回调退出应用）
napi_value Back(napi_env env, napi_callback_info /*info*/) {
    if (g_window) g_window->onBack();
    napi_value ret = nullptr;
    napi_get_boolean(env, true, &ret);
    return ret;
}

void CallBackUnconsumed(napi_env env, napi_value jsCb, void * /*context*/, void * /*data*/) {
    if (env == nullptr || jsCb == nullptr) return;
    napi_value undef = nullptr;
    napi_get_undefined(env, &undef);
    napi_value result = nullptr;
    napi_call_function(env, undef, jsCb, 0, nullptr, &result);
}

napi_value SetBackUnconsumed(napi_env env, napi_callback_info info) {
    std::size_t argc = 1;
    napi_value cb = nullptr;
    napi_get_cb_info(env, info, &argc, &cb, nullptr, nullptr);
    napi_valuetype type = napi_undefined;
    if (cb == nullptr || napi_typeof(env, cb, &type) != napi_ok || type != napi_function) {
        Log::error("[harmony] setBackUnconsumedCallback 需要函数入参");
        return nullptr;
    }
    if (g_backTsfn != nullptr) {
        napi_release_threadsafe_function(g_backTsfn, napi_tsfn_release);
        g_backTsfn = nullptr;
    }
    napi_value name = nullptr;
    napi_create_string_utf8(env, "kwikBackUnconsumed", NAPI_AUTO_LENGTH, &name);
    napi_create_threadsafe_function(env, cb, nullptr, name, 0, 1, nullptr, nullptr, nullptr,
                                    CallBackUnconsumed, &g_backTsfn);
    return nullptr;
}

// ============================================================================
// XComponent 回调（ArkUI 线程）→ PlatformWindowHarmony（只入队）
// ============================================================================
void OnSurfaceCreatedCB(OH_NativeXComponent *component, void *window) {
    std::uint64_t width = 0, height = 0;
    OH_NativeXComponent_GetXComponentSize(component, window, &width, &height);
    if (!g_window) return;
    g_window->attach(component);
    g_window->onSurfaceCreated(window, static_cast<int>(width), static_cast<int>(height));
}

void OnSurfaceChangedCB(OH_NativeXComponent *component, void *window) {
    std::uint64_t width = 0, height = 0;
    OH_NativeXComponent_GetXComponentSize(component, window, &width, &height);
    if (g_window) g_window->onSurfaceChanged(static_cast<int>(width), static_cast<int>(height));
}

void OnSurfaceDestroyedCB(OH_NativeXComponent * /*component*/, void * /*window*/) {
    if (g_window) g_window->onSurfaceDestroyed();
}

// 触摸类型枚举 → PlatformWindowHarmony::onTouch action（0=Down 1=Up 2=Move 3=Cancel）
int TouchActionOf(OH_NativeXComponent_TouchEventType type) {
    switch (type) {
    case OH_NATIVEXCOMPONENT_DOWN:   return 0;
    case OH_NATIVEXCOMPONENT_UP:     return 1;
    case OH_NATIVEXCOMPONENT_MOVE:   return 2;
    case OH_NATIVEXCOMPONENT_CANCEL: return 3;
    default: return -1;
    }
}

void DispatchTouchEventCB(OH_NativeXComponent *component, void *window) {
    if (!g_window) return;
    OH_NativeXComponent_TouchEvent event{};
    if (OH_NativeXComponent_GetTouchEvent(component, window, &event) != OH_NATIVEXCOMPONENT_RESULT_SUCCESS) {
        return;
    }
    // 系统取消整个手势：强制对全部触点发 Cancel（不依赖单点 type 字段）
    if (event.type == OH_NATIVEXCOMPONENT_CANCEL) {
        if (event.numPoints > 0) {
            for (std::uint32_t i = 0; i < event.numPoints && i < OH_NATIVE_XCOMPONENT_MAX_TOUCH_POINTS_NUMBER; ++i) {
                const OH_NativeXComponent_TouchPoint &tp = event.touchPoints[i];
                g_window->onTouch(3, tp.x, tp.y, static_cast<std::uint32_t>(tp.id), tp.force);
            }
        } else {
            g_window->onTouch(3, event.x, event.y, static_cast<std::uint32_t>(event.id), event.force);
        }
        return;
    }
    // 多点触控：逐触点按其事件类型转发（各自 id → RawEvent.pointerId，支撑 Pinch/Rotate）
    const int fallbackAction = TouchActionOf(event.type);
    bool forwarded = false;
    for (std::uint32_t i = 0; i < event.numPoints && i < OH_NATIVE_XCOMPONENT_MAX_TOUCH_POINTS_NUMBER; ++i) {
        const OH_NativeXComponent_TouchPoint &tp = event.touchPoints[i];
        int action = TouchActionOf(tp.type);
        if (action < 0) action = fallbackAction;
        if (action < 0) continue;
        // tp.x/y 为 XComponent 内物理 px（与框架 RawEvent 口径一致）
        g_window->onTouch(action, tp.x, tp.y, static_cast<std::uint32_t>(tp.id), tp.force);
        forwarded = true;
    }
    if (!forwarded) {
        if (fallbackAction < 0) return;
        g_window->onTouch(fallbackAction, event.x, event.y, static_cast<std::uint32_t>(event.id), event.force);
    }
}

// 硬件键盘：XComponent KeyEvent → PlatformWindowHarmony::onKey（语义键码翻译在框架内）
void DispatchKeyEventCB(OH_NativeXComponent *component, void * /*window*/) {
    if (!g_window) return;
    OH_NativeXComponent_KeyEvent *event = nullptr;
    if (OH_NativeXComponent_GetKeyEvent(component, &event) != OH_NATIVEXCOMPONENT_RESULT_SUCCESS || !event) return;
    OH_NativeXComponent_KeyAction action = OH_NATIVEXCOMPONENT_KEY_ACTION_UNKNOWN;
    OH_NativeXComponent_KeyCode code = KEY_UNKNOWN;
    if (OH_NativeXComponent_GetKeyEventAction(event, &action) != OH_NATIVEXCOMPONENT_RESULT_SUCCESS) return;
    if (OH_NativeXComponent_GetKeyEventCode(event, &code) != OH_NATIVEXCOMPONENT_RESULT_SUCCESS) return;
    std::uint64_t mods = 0;
    if (OH_NativeXComponent_GetKeyEventModifierKeyStates(event, &mods) != OH_NATIVEXCOMPONENT_RESULT_SUCCESS) mods = 0;
    // OH 修饰位：bit0=Ctrl bit1=Shift bit2=Alt bit3=Fn（不映射 Meta；仅低三位入框架）
    g_window->onKey(static_cast<int>(action), static_cast<int>(code), static_cast<std::uint32_t>(mods & 0x7u));
}

OH_NativeXComponent_Callback g_xcCallback{};

// XComponent 以 libraryname 加载本模块时，exports 携带 __NATIVE_XCOMPONENT_OBJ__；
// ArkTS import 触发的普通加载没有该属性——两种入口都安全
void registerXComponent(napi_env env, napi_value exports) {
    napi_value instance = nullptr;
    if (napi_get_named_property(env, exports, OH_NATIVE_XCOMPONENT_OBJ, &instance) != napi_ok
        || instance == nullptr) {
        return;
    }
    napi_valuetype type = napi_undefined;
    if (napi_typeof(env, instance, &type) != napi_ok || type == napi_undefined || type == napi_null) {
        return;
    }
    OH_NativeXComponent *component = nullptr;
    if (napi_unwrap(env, instance, reinterpret_cast<void **>(&component)) != napi_ok
        || component == nullptr) {
        return;
    }
    g_xcCallback.OnSurfaceCreated = OnSurfaceCreatedCB;
    g_xcCallback.OnSurfaceChanged = OnSurfaceChangedCB;
    g_xcCallback.OnSurfaceDestroyed = OnSurfaceDestroyedCB;
    g_xcCallback.DispatchTouchEvent = DispatchTouchEventCB;
    int32_t ret = OH_NativeXComponent_RegisterCallback(component, &g_xcCallback);
    // 硬件键盘事件（XComponent 独立回调注册；失败不阻断壳启动）
    int32_t keyRet = OH_NativeXComponent_RegisterKeyEventCallback(component, DispatchKeyEventCB);
    Log::info("[harmony] XComponent 回调注册 ret={} keyRet={}", ret, keyRet);
}

napi_value Init(napi_env env, napi_value exports) {
    if (g_window == nullptr) {
        g_window = new PlatformWindowHarmony();
        g_window->setCloseHandler([]() {
            if (g_backTsfn != nullptr) {
                napi_call_threadsafe_function(g_backTsfn, nullptr, napi_tsfn_nonblocking);
            }
        });
        startFramework();
    }
    napi_property_descriptor desc[] = {
        {"setDensity", nullptr, SetDensity, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"setInsets", nullptr, SetInsets, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"back", nullptr, Back, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"setBackUnconsumedCallback", nullptr, SetBackUnconsumed, nullptr, nullptr, nullptr, napi_default, nullptr},
    };
    napi_define_properties(env, exports, sizeof(desc) / sizeof(desc[0]), desc);
    registerXComponent(env, exports);
    return exports;
}

} // namespace

static napi_module kwikModule = {
    1,           // nm_version
    0,           // nm_flags
    nullptr,     // nm_filename
    Init,        // nm_register_func
    "entry",     // nm_modname（与 XComponent libraryname / Index.ets import 对齐）
    nullptr,     // nm_priv
    {0},         // reserved
};

extern "C" __attribute__((constructor)) void RegisterEntryModule() {
    napi_module_register(&kwikModule);
}
