// packages/platform/src/input_harmony.h — 鸿蒙 XComponent KeyCode → KwiK 语义键码翻译
//
// 语义键码数值 = kwik.core.keys::Key（与 Win32 VK 对齐；0 = Unknown）。
// 使用 OH_NativeXComponent_KeyCode 的数值（native_xcomponent_key_event.h 稳定 ABI），
// 不依赖 SDK 头，桌面骨架/单测构建同样可编译。
#ifndef KWIK_PLATFORM_INPUT_HARMONY_H
#define KWIK_PLATFORM_INPUT_HARMONY_H

#include <cstdint>

namespace kwik_harmony {

inline constexpr std::int32_t kKeyBack = 2;

/** @brief OH_NativeXComponent_KeyCode → 语义键码（未知返回 0） */
inline std::uint32_t keyFromHarmony(std::int32_t code) {
    // 连续区段：数字 2000-2009 / A-Z 2017-2042 / F1-F12 2090-2101 / 小键盘 0-9 2103-2112
    if (code >= 2000 && code <= 2009) return 0x30u + static_cast<std::uint32_t>(code - 2000);
    if (code >= 2017 && code <= 2042) return 0x41u + static_cast<std::uint32_t>(code - 2017);
    if (code >= 2090 && code <= 2101) return 0x70u + static_cast<std::uint32_t>(code - 2090);
    if (code >= 2103 && code <= 2112) return 0x60u + static_cast<std::uint32_t>(code - 2103);
    switch (code) {
    case 1: return 0x24;     // KEY_HOME
    case 2012: return 0x26;  // KEY_DPAD_UP
    case 2013: return 0x28;  // KEY_DPAD_DOWN
    case 2014: return 0x25;  // KEY_DPAD_LEFT
    case 2015: return 0x27;  // KEY_DPAD_RIGHT
    case 2016: return 0x0D;  // KEY_DPAD_CENTER
    case 2043: return 0xBC;  // KEY_COMMA
    case 2044: return 0xBE;  // KEY_PERIOD
    case 2045:               // KEY_ALT_LEFT
    case 2046: return 0x12;  // KEY_ALT_RIGHT
    case 2047:               // KEY_SHIFT_LEFT
    case 2048: return 0x10;  // KEY_SHIFT_RIGHT
    case 2049: return 0x09;  // KEY_TAB
    case 2050: return 0x20;  // KEY_SPACE
    case 2054: return 0x0D;  // KEY_ENTER
    case 2055: return 0x08;  // KEY_DEL（Backspace）
    case 2056: return 0xC0;  // KEY_GRAVE
    case 2057: return 0xBD;  // KEY_MINUS
    case 2058: return 0xBB;  // KEY_EQUALS
    case 2059: return 0xDB;  // KEY_LEFT_BRACKET
    case 2060: return 0xDD;  // KEY_RIGHT_BRACKET
    case 2061: return 0xDC;  // KEY_BACKSLASH
    case 2062: return 0xBA;  // KEY_SEMICOLON
    case 2063: return 0xDE;  // KEY_APOSTROPHE
    case 2064: return 0xBF;  // KEY_SLASH
    case 2067: return 0x5B;  // KEY_MENU（上下文菜单键 → Meta 占位）
    case 2068: return 0x21;  // KEY_PAGE_UP
    case 2069: return 0x22;  // KEY_PAGE_DOWN
    case 2070: return 0x1B;  // KEY_ESCAPE
    case 2071: return 0x2E;  // KEY_FORWARD_DEL（Delete）
    case 2072:               // KEY_CTRL_LEFT
    case 2073: return 0x11;  // KEY_CTRL_RIGHT
    case 2074: return 0x14;  // KEY_CAPS_LOCK
    case 2075: return 0x91;  // KEY_SCROLL_LOCK
    case 2076: return 0x5B;  // KEY_META_LEFT
    case 2077: return 0x5C;  // KEY_META_RIGHT
    case 2079: return 0x2C;  // KEY_SYSRQ
    case 2081: return 0x24;  // KEY_MOVE_HOME
    case 2082: return 0x23;  // KEY_MOVE_END
    case 2083: return 0x2D;  // KEY_INSERT
    case 2102: return 0x90;  // KEY_NUM_LOCK
    case 2113: return 0x6F;  // KEY_NUMPAD_DIVIDE
    case 2114: return 0x6A;  // KEY_NUMPAD_MULTIPLY
    case 2115: return 0x6D;  // KEY_NUMPAD_SUBTRACT
    case 2116: return 0x6B;  // KEY_NUMPAD_ADD
    case 2117: return 0x6E;  // KEY_NUMPAD_DOT
    case 2118: return 0x6C;  // KEY_NUMPAD_COMMA
    case 2119: return 0x0D;  // KEY_NUMPAD_ENTER
    case 2120: return 0xBB;  // KEY_NUMPAD_EQUALS
    default: return 0;
    }
}

}    // namespace kwik_harmony

#endif    // KWIK_PLATFORM_INPUT_HARMONY_H
