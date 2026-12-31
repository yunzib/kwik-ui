#ifndef KWIK_PLATFORM_PLATFORM_H
#define KWIK_PLATFORM_PLATFORM_H
#include "kwik/platform/window.h"

// 按 CMake Platform.cmake 选定的后端重导出实现模块（KWIK_PLATFORM_<backend>
// 编译定义是唯一事实源）。调用方不经过工厂——直接构造具体类型：
//   auto win = std::make_unique<PlatformWindowWin32>();   // Windows
// 平台选择由构建系统在库粒度完成（每平台只编一个后端翻译单元），
// 调用点（main/example）本就是平台特定入口，直接类型比 #ifdef 工厂诚实。
// 注意：window_factory 已删除——其函数体内 import 为非法 C++，且全仓
// 调用点均已是直接构造（零调用死代码）。
#if defined(KWIK_PLATFORM_win32)
#include "kwik/platform/window_win32.h"
#elif defined(KWIK_PLATFORM_wayland)
#include "kwik/platform/window_wayland.h"
#elif defined(KWIK_PLATFORM_x11)
#include "kwik/platform/window_x11.h"
#elif defined(KWIK_PLATFORM_drm)
#include "kwik/platform/window_drm.h"
#elif defined(KWIK_PLATFORM_fbdev)
#include "kwik/platform/window_fbdev.h"
#elif defined(KWIK_PLATFORM_android)
#include "kwik/platform/window_android.h"
#elif defined(KWIK_PLATFORM_harmony)
#include "kwik/platform/window_harmony.h"
#elif defined(KWIK_PLATFORM_cocoa)
#include "kwik/platform/window_cocoa.h"
#elif defined(KWIK_PLATFORM_ios)
#include "kwik/platform/window_ios.h"
#endif
#endif // KWIK_PLATFORM_PLATFORM_H
