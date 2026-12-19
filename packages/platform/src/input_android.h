// packages/platform/src/input_android.h — Android AKEYCODE → KwiK 语义键码翻译
//
// 语义键码数值 = kwik.core.keys::Key（与 Win32 VK 对齐；0 = Unknown）。
// 仅 Android 构建的 window_android.cpp 包含本头（依赖 NDK android/keycodes.h）。
#ifndef KWIK_PLATFORM_INPUT_ANDROID_H
#define KWIK_PLATFORM_INPUT_ANDROID_H

#include <android/input.h>
#include <android/keycodes.h>
#include <cstdint>

namespace kwik_android {

/** @brief Android AKeyEvent metaState → 框架修饰位（bit0=Ctrl bit1=Shift bit2=Alt bit3=Meta） */
inline std::uint32_t modifiersFromAndroidMeta(std::int32_t meta) {
    std::uint32_t mods = 0;
    if (meta & AMETA_CTRL_ON) mods |= 0x01;
    if (meta & AMETA_SHIFT_ON) mods |= 0x02;
    if (meta & AMETA_ALT_ON) mods |= 0x04;
    if (meta & AMETA_META_ON) mods |= 0x08;
    return mods;
}

/** @brief Android AKEYCODE_* → 语义键码（未知返回 0；BACK 由平台壳另行转 WindowBack） */
inline std::uint32_t keyFromAndroid(std::int32_t code) {
    // 连续区段直接算偏移：数字 0-9 / 字母 A-Z / 小键盘 0-9 / F1-F12
    if (code >= AKEYCODE_0 && code <= AKEYCODE_9) {
        return 0x30u + static_cast<std::uint32_t>(code - AKEYCODE_0);
    }
    if (code >= AKEYCODE_A && code <= AKEYCODE_Z) {
        return 0x41u + static_cast<std::uint32_t>(code - AKEYCODE_A);
    }
    if (code >= AKEYCODE_NUMPAD_0 && code <= AKEYCODE_NUMPAD_9) {
        return 0x60u + static_cast<std::uint32_t>(code - AKEYCODE_NUMPAD_0);
    }
    if (code >= AKEYCODE_F1 && code <= AKEYCODE_F12) {
        return 0x70u + static_cast<std::uint32_t>(code - AKEYCODE_F1);
    }
    switch (code) {
    case AKEYCODE_DPAD_UP: return 0x26;
    case AKEYCODE_DPAD_DOWN: return 0x28;
    case AKEYCODE_DPAD_LEFT: return 0x25;
    case AKEYCODE_DPAD_RIGHT: return 0x27;
    case AKEYCODE_DPAD_CENTER:
    case AKEYCODE_ENTER:
    case AKEYCODE_NUMPAD_ENTER: return 0x0D;
    case AKEYCODE_DEL: return 0x08;
    case AKEYCODE_FORWARD_DEL: return 0x2E;
    case AKEYCODE_TAB: return 0x09;
    case AKEYCODE_ESCAPE: return 0x1B;
    case AKEYCODE_SPACE: return 0x20;
    case AKEYCODE_PAGE_UP: return 0x21;
    case AKEYCODE_PAGE_DOWN: return 0x22;
    case AKEYCODE_MOVE_HOME: return 0x24;
    case AKEYCODE_MOVE_END: return 0x23;
    case AKEYCODE_INSERT: return 0x2D;
    case AKEYCODE_SHIFT_LEFT:
    case AKEYCODE_SHIFT_RIGHT: return 0x10;
    case AKEYCODE_CTRL_LEFT:
    case AKEYCODE_CTRL_RIGHT: return 0x11;
    case AKEYCODE_ALT_LEFT:
    case AKEYCODE_ALT_RIGHT: return 0x12;
    case AKEYCODE_META_LEFT: return 0x5B;
    case AKEYCODE_META_RIGHT: return 0x5C;
    case AKEYCODE_CAPS_LOCK: return 0x14;
    case AKEYCODE_SCROLL_LOCK: return 0x91;
    case AKEYCODE_NUM_LOCK: return 0x90;
    case AKEYCODE_COMMA: return 0xBC;
    case AKEYCODE_PERIOD: return 0xBE;
    case AKEYCODE_GRAVE: return 0xC0;
    case AKEYCODE_MINUS: return 0xBD;
    case AKEYCODE_EQUALS: return 0xBB;
    case AKEYCODE_LEFT_BRACKET: return 0xDB;
    case AKEYCODE_RIGHT_BRACKET: return 0xDD;
    case AKEYCODE_BACKSLASH: return 0xDC;
    case AKEYCODE_SEMICOLON: return 0xBA;
    case AKEYCODE_APOSTROPHE: return 0xDE;
    case AKEYCODE_SLASH: return 0xBF;
    case AKEYCODE_NUMPAD_DIVIDE: return 0x6F;
    case AKEYCODE_NUMPAD_MULTIPLY: return 0x6A;
    case AKEYCODE_NUMPAD_SUBTRACT: return 0x6D;
    case AKEYCODE_NUMPAD_ADD: return 0x6B;
    case AKEYCODE_NUMPAD_DOT: return 0x6E;
    default: return 0;
    }
}

}    // namespace kwik_android

#endif    // KWIK_PLATFORM_INPUT_ANDROID_H
