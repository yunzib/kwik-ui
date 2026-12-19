// ============================================================================
// keys.cpp — 语义键码契约实现（名称表 / 字符映射 / 键常量表）
// ============================================================================

#include "kwik/core/keys.h"

#include "kwik/std_umbrella.h"

// ── 基础查询 ────────────────────────────────────────────────────────────────
bool isKnownKey(std::uint32_t code) {
    if ((code >= 0x30 && code <= 0x39) || (code >= 0x41 && code <= 0x5A)
        || (code >= 0x60 && code <= 0x7B)) {
        return true;    // 数字 / 字母 / 小键盘 / F1–F12
    }
    switch (code) {
    case 0x08: case 0x09: case 0x0D: case 0x10: case 0x11: case 0x12:
    case 0x13: case 0x14: case 0x1B: case 0x20: case 0x21: case 0x22:
    case 0x23: case 0x24: case 0x25: case 0x26: case 0x27: case 0x28:
    case 0x2C: case 0x2D: case 0x2E:
    case 0x5B: case 0x5C:
    case 0x90: case 0x91:
    case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF: case 0xC0:
    case 0xDB: case 0xDC: case 0xDD: case 0xDE:
        return true;
    default:
        return false;
    }
}

Key keyFromUint32(std::uint32_t code) {
    return isKnownKey(code) ? static_cast<Key>(code) : Key::Unknown;
}

Key keyFromWinVK(std::uint32_t vk) {
    // 左右分侧 VK 归并到通用修饰键；其余语义键码数值与 Win32 VK 对齐直接直通，
    // 未知/IME 占位（VK_PROCESSKEY 等）归 Unknown（不泄漏平台原始码）
    switch (vk) {
    case 0xA0:    // VK_LSHIFT
    case 0xA1: return Key::Shift;    // VK_RSHIFT
    case 0xA2:    // VK_LCONTROL
    case 0xA3: return Key::Control;    // VK_RCONTROL
    case 0xA4:    // VK_LMENU
    case 0xA5: return Key::Alt;    // VK_RMENU
    default: return keyFromUint32(vk);
    }
}

Key keyFromChar(std::uint32_t cp) {
    if (cp >= 'a' && cp <= 'z') return static_cast<Key>(keyValue(Key::KeyA) + (cp - 'a'));
    if (cp >= 'A' && cp <= 'Z') return static_cast<Key>(keyValue(Key::KeyA) + (cp - 'A'));
    if (cp >= '0' && cp <= '9') return static_cast<Key>(keyValue(Key::Digit0) + (cp - '0'));
    switch (cp) {
    case ' ': return Key::Space;
    case '!': return Key::Digit1;
    case '@': return Key::Digit2;
    case '#': return Key::Digit3;
    case '$': return Key::Digit4;
    case '%': return Key::Digit5;
    case '^': return Key::Digit6;
    case '&': return Key::Digit7;
    case '*': return Key::Digit8;
    case '(': return Key::Digit9;
    case ')': return Key::Digit0;
    case '-': case '_': return Key::Minus;
    case '=': case '+': return Key::Equal;
    case '[': case '{': return Key::BracketLeft;
    case ']': case '}': return Key::BracketRight;
    case '\\': case '|': return Key::Backslash;
    case ';': case ':': return Key::Semicolon;
    case '\'': case '"': return Key::Quote;
    case ',': case '<': return Key::Comma;
    case '.': case '>': return Key::Period;
    case '/': case '?': return Key::Slash;
    case '`': case '~': return Key::Backquote;
    default: return Key::Unknown;
    }
}

// ── 可打印字符（US QWERTY 基准；不含 CapsLock，由调用方结合布局/状态处理） ──
char keyToAscii(Key key, std::uint32_t modifiers) {
    const bool shift = (modifiers & kKeyModShift) != 0;
    const auto code = keyValue(key);
    if (code >= keyValue(Key::KeyA) && code <= keyValue(Key::KeyZ)) {
        char c = static_cast<char>('a' + (code - keyValue(Key::KeyA)));
        return shift ? static_cast<char>(c - 32) : c;
    }
    if (code >= keyValue(Key::Digit0) && code <= keyValue(Key::Digit9)) {
        static constexpr const char *base = "1234567890";
        static constexpr const char *upper = "!@#$%^&*()";
        const std::size_t i = static_cast<std::size_t>((code - keyValue(Key::Digit0) + 9) % 10);
        // Digit0 → index 9（'0'），Digit1 → 0，...，Digit9 → 8
        return shift ? upper[i] : base[i];
    }
    if (code >= keyValue(Key::Numpad0) && code <= keyValue(Key::Numpad9)) {
        return static_cast<char>('0' + (code - keyValue(Key::Numpad0)));
    }
    switch (key) {
    case Key::Space: return ' ';
    case Key::Semicolon: return shift ? ':' : ';';
    case Key::Equal: return shift ? '+' : '=';
    case Key::Comma: return shift ? '<' : ',';
    case Key::Minus: return shift ? '_' : '-';
    case Key::Period: return shift ? '>' : '.';
    case Key::Slash: return shift ? '?' : '/';
    case Key::Backquote: return shift ? '~' : '`';
    case Key::BracketLeft: return shift ? '{' : '[';
    case Key::Backslash: return shift ? '|' : '\\';
    case Key::BracketRight: return shift ? '}' : ']';
    case Key::Quote: return shift ? '"' : '\'';
    case Key::NumpadMultiply: return '*';
    case Key::NumpadAdd: return '+';
    case Key::NumpadSeparator: return ',';
    case Key::NumpadSubtract: return '-';
    case Key::NumpadDecimal: return '.';
    case Key::NumpadDivide: return '/';
    default: return 0;
    }
}

std::string keyName(Key key, std::uint32_t modifiers) {
    if (const char c = keyToAscii(key, modifiers); c != 0) return std::string(1, c);
    switch (key) {
    case Key::Backspace: return "Backspace";
    case Key::Tab: return "Tab";
    case Key::Enter: return "Enter";
    case Key::Shift: return "Shift";
    case Key::Control: return "Control";
    case Key::Alt: return "Alt";
    case Key::Pause: return "Pause";
    case Key::CapsLock: return "CapsLock";
    case Key::Escape: return "Escape";
    case Key::PageUp: return "PageUp";
    case Key::PageDown: return "PageDown";
    case Key::End: return "End";
    case Key::Home: return "Home";
    case Key::ArrowLeft: return "ArrowLeft";
    case Key::ArrowUp: return "ArrowUp";
    case Key::ArrowRight: return "ArrowRight";
    case Key::ArrowDown: return "ArrowDown";
    case Key::PrintScreen: return "PrintScreen";
    case Key::Insert: return "Insert";
    case Key::Delete: return "Delete";
    case Key::MetaLeft:
    case Key::MetaRight: return "Meta";
    case Key::F1: return "F1";
    case Key::F2: return "F2";
    case Key::F3: return "F3";
    case Key::F4: return "F4";
    case Key::F5: return "F5";
    case Key::F6: return "F6";
    case Key::F7: return "F7";
    case Key::F8: return "F8";
    case Key::F9: return "F9";
    case Key::F10: return "F10";
    case Key::F11: return "F11";
    case Key::F12: return "F12";
    case Key::NumLock: return "NumLock";
    case Key::ScrollLock: return "ScrollLock";
    default: return "Unidentified";
    }
}

std::string keyCodeName(Key key) {
    const auto code = keyValue(key);
    if (code >= keyValue(Key::KeyA) && code <= keyValue(Key::KeyZ)) {
        return std::string("Key") + static_cast<char>('A' + (code - keyValue(Key::KeyA)));
    }
    if (code >= keyValue(Key::Digit0) && code <= keyValue(Key::Digit9)) {
        return std::string("Digit") + static_cast<char>('0' + (code - keyValue(Key::Digit0)));
    }
    if (code >= keyValue(Key::Numpad0) && code <= keyValue(Key::Numpad9)) {
        return std::string("Numpad") + static_cast<char>('0' + (code - keyValue(Key::Numpad0)));
    }
    switch (key) {
    case Key::Backspace: return "Backspace";
    case Key::Tab: return "Tab";
    case Key::Enter: return "Enter";
    case Key::Shift: return "ShiftLeft";
    case Key::Control: return "ControlLeft";
    case Key::Alt: return "AltLeft";
    case Key::Pause: return "Pause";
    case Key::CapsLock: return "CapsLock";
    case Key::Escape: return "Escape";
    case Key::Space: return "Space";
    case Key::PageUp: return "PageUp";
    case Key::PageDown: return "PageDown";
    case Key::End: return "End";
    case Key::Home: return "Home";
    case Key::ArrowLeft: return "ArrowLeft";
    case Key::ArrowUp: return "ArrowUp";
    case Key::ArrowRight: return "ArrowRight";
    case Key::ArrowDown: return "ArrowDown";
    case Key::PrintScreen: return "PrintScreen";
    case Key::Insert: return "Insert";
    case Key::Delete: return "Delete";
    case Key::MetaLeft: return "MetaLeft";
    case Key::MetaRight: return "MetaRight";
    case Key::NumpadMultiply: return "NumpadMultiply";
    case Key::NumpadAdd: return "NumpadAdd";
    case Key::NumpadSeparator: return "NumpadComma";
    case Key::NumpadSubtract: return "NumpadSubtract";
    case Key::NumpadDecimal: return "NumpadDecimal";
    case Key::NumpadDivide: return "NumpadDivide";
    case Key::F1: return "F1";
    case Key::F2: return "F2";
    case Key::F3: return "F3";
    case Key::F4: return "F4";
    case Key::F5: return "F5";
    case Key::F6: return "F6";
    case Key::F7: return "F7";
    case Key::F8: return "F8";
    case Key::F9: return "F9";
    case Key::F10: return "F10";
    case Key::F11: return "F11";
    case Key::F12: return "F12";
    case Key::NumLock: return "NumLock";
    case Key::ScrollLock: return "ScrollLock";
    case Key::Semicolon: return "Semicolon";
    case Key::Equal: return "Equal";
    case Key::Comma: return "Comma";
    case Key::Minus: return "Minus";
    case Key::Period: return "Period";
    case Key::Slash: return "Slash";
    case Key::Backquote: return "Backquote";
    case Key::BracketLeft: return "BracketLeft";
    case Key::Backslash: return "Backslash";
    case Key::BracketRight: return "BracketRight";
    case Key::Quote: return "Quote";
    default: return "";
    }
}

// ── 命名键常量表（JS keys 对象单一导出源；与 enum 逐项一致） ────────────────
std::vector<std::pair<std::string, std::uint32_t>> keyConstants() {
    std::vector<std::pair<std::string, std::uint32_t>> out;
    auto add = [&](const char *name, Key key) { out.emplace_back(name, keyValue(key)); };
    add("Backspace", Key::Backspace);
    add("Tab", Key::Tab);
    add("Enter", Key::Enter);
    add("Shift", Key::Shift);
    add("Control", Key::Control);
    add("Alt", Key::Alt);
    add("Pause", Key::Pause);
    add("CapsLock", Key::CapsLock);
    add("Escape", Key::Escape);
    add("Space", Key::Space);
    add("PageUp", Key::PageUp);
    add("PageDown", Key::PageDown);
    add("End", Key::End);
    add("Home", Key::Home);
    add("ArrowLeft", Key::ArrowLeft);
    add("ArrowUp", Key::ArrowUp);
    add("ArrowRight", Key::ArrowRight);
    add("ArrowDown", Key::ArrowDown);
    add("PrintScreen", Key::PrintScreen);
    add("Insert", Key::Insert);
    add("Delete", Key::Delete);
    for (int i = 0; i <= 9; ++i) {
        out.emplace_back(std::string("Digit") + static_cast<char>('0' + i),
                         keyValue(Key::Digit0) + static_cast<std::uint32_t>(i));
    }
    for (int i = 0; i < 26; ++i) {
        out.emplace_back(std::string("Key") + static_cast<char>('A' + i),
                         keyValue(Key::KeyA) + static_cast<std::uint32_t>(i));
    }
    add("MetaLeft", Key::MetaLeft);
    add("MetaRight", Key::MetaRight);
    for (int i = 0; i <= 9; ++i) {
        out.emplace_back(std::string("Numpad") + static_cast<char>('0' + i),
                         keyValue(Key::Numpad0) + static_cast<std::uint32_t>(i));
    }
    add("NumpadMultiply", Key::NumpadMultiply);
    add("NumpadAdd", Key::NumpadAdd);
    add("NumpadSeparator", Key::NumpadSeparator);
    add("NumpadSubtract", Key::NumpadSubtract);
    add("NumpadDecimal", Key::NumpadDecimal);
    add("NumpadDivide", Key::NumpadDivide);
    for (int i = 1; i <= 12; ++i) {
        std::string name = "F" + std::to_string(i);
        out.emplace_back(name, keyValue(Key::F1) + static_cast<std::uint32_t>(i - 1));
    }
    add("NumLock", Key::NumLock);
    add("ScrollLock", Key::ScrollLock);
    add("Semicolon", Key::Semicolon);
    add("Equal", Key::Equal);
    add("Comma", Key::Comma);
    add("Minus", Key::Minus);
    add("Period", Key::Period);
    add("Slash", Key::Slash);
    add("Backquote", Key::Backquote);
    add("BracketLeft", Key::BracketLeft);
    add("Backslash", Key::Backslash);
    add("BracketRight", Key::BracketRight);
    add("Quote", Key::Quote);
    return out;
}
