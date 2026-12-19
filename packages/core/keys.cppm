export module kwik.core.keys;

import std;

// ============================================================================
// 语义键码契约（kwik.keys）
//
// 平台适配器把原生键值（Win32 VK / Linux evdev / Android AKEYCODE / 鸿蒙
// XComponent KeyCode）翻译到本枚举后再填 RawEvent::keyCode；事件层、组件与
// JS 侧只消费这一套语义键码。数值先与 Win32 VK 对齐（保留命名层）：既有
// 数字键码兼容，同时通过 Key::Xxx / keys.Xxx 命名常量阅读。
//
// 边界：本契约只覆盖命令/导航/快捷键语义；文本字符输入仍走 TextInput/
// CharInput 与系统 IME（两者互不替代）。
// ============================================================================

/** @brief 修饰位（与 RawEvent::modifiers 同口径：bit0=Ctrl bit1=Shift bit2=Alt bit3=Meta） */
export inline constexpr std::uint32_t kKeyModCtrl = 0x01;
export inline constexpr std::uint32_t kKeyModShift = 0x02;
export inline constexpr std::uint32_t kKeyModAlt = 0x04;
export inline constexpr std::uint32_t kKeyModMeta = 0x08;

/** @brief KwiK 语义键码（数值 = Win32 VK 兼容值；0 = 未知/不支持） */
export enum class Key : std::uint32_t {
    Unknown = 0x00,
    Backspace = 0x08,
    Tab = 0x09,
    Enter = 0x0D,
    Shift = 0x10,
    Control = 0x11,
    Alt = 0x12,
    Pause = 0x13,
    CapsLock = 0x14,
    Escape = 0x1B,
    Space = 0x20,
    PageUp = 0x21,
    PageDown = 0x22,
    End = 0x23,
    Home = 0x24,
    ArrowLeft = 0x25,
    ArrowUp = 0x26,
    ArrowRight = 0x27,
    ArrowDown = 0x28,
    PrintScreen = 0x2C,
    Insert = 0x2D,
    Delete = 0x2E,

    Digit0 = 0x30,
    Digit1 = 0x31,
    Digit2 = 0x32,
    Digit3 = 0x33,
    Digit4 = 0x34,
    Digit5 = 0x35,
    Digit6 = 0x36,
    Digit7 = 0x37,
    Digit8 = 0x38,
    Digit9 = 0x39,

    KeyA = 0x41,
    KeyB = 0x42,
    KeyC = 0x43,
    KeyD = 0x44,
    KeyE = 0x45,
    KeyF = 0x46,
    KeyG = 0x47,
    KeyH = 0x48,
    KeyI = 0x49,
    KeyJ = 0x4A,
    KeyK = 0x4B,
    KeyL = 0x4C,
    KeyM = 0x4D,
    KeyN = 0x4E,
    KeyO = 0x4F,
    KeyP = 0x50,
    KeyQ = 0x51,
    KeyR = 0x52,
    KeyS = 0x53,
    KeyT = 0x54,
    KeyU = 0x55,
    KeyV = 0x56,
    KeyW = 0x57,
    KeyX = 0x58,
    KeyY = 0x59,
    KeyZ = 0x5A,

    MetaLeft = 0x5B,
    MetaRight = 0x5C,

    Numpad0 = 0x60,
    Numpad1 = 0x61,
    Numpad2 = 0x62,
    Numpad3 = 0x63,
    Numpad4 = 0x64,
    Numpad5 = 0x65,
    Numpad6 = 0x66,
    Numpad7 = 0x67,
    Numpad8 = 0x68,
    Numpad9 = 0x69,
    NumpadMultiply = 0x6A,
    NumpadAdd = 0x6B,
    NumpadSeparator = 0x6C,
    NumpadSubtract = 0x6D,
    NumpadDecimal = 0x6E,
    NumpadDivide = 0x6F,

    F1 = 0x70,
    F2 = 0x71,
    F3 = 0x72,
    F4 = 0x73,
    F5 = 0x74,
    F6 = 0x75,
    F7 = 0x76,
    F8 = 0x77,
    F9 = 0x78,
    F10 = 0x79,
    F11 = 0x7A,
    F12 = 0x7B,

    NumLock = 0x90,
    ScrollLock = 0x91,

    Semicolon = 0xBA,
    Equal = 0xBB,
    Comma = 0xBC,
    Minus = 0xBD,
    Period = 0xBE,
    Slash = 0xBF,
    Backquote = 0xC0,
    BracketLeft = 0xDB,
    Backslash = 0xDC,
    BracketRight = 0xDD,
    Quote = 0xDE,
};

/** @brief 枚举 → 无符号键码（供 DispatchEvent::keyCode / switch case 常量使用） */
export inline constexpr std::uint32_t keyValue(Key key) noexcept {
    return static_cast<std::uint32_t>(key);
}

/** @brief 键码是否属于已定义语义键（未知平台键值归 Unknown） */
export bool isKnownKey(std::uint32_t keyCode);

/** @brief 无符号键码 → Key（未知返回 Key::Unknown） */
export Key keyFromUint32(std::uint32_t keyCode);

/** @brief Win32 虚拟键码 → Key（数值直通 + 命名层；未知 VK 归 Unknown） */
export Key keyFromWinVK(std::uint32_t vk);

/** @brief 字符码点（US 布局基准）→ Key（虚拟键盘 onKey 的 e.code 推导用） */
export Key keyFromChar(std::uint32_t codePoint);

/** @brief 语义键码 → DOM 风格逻辑键名（e.key：如 "Enter" / "a" / "A" / "!" / "ArrowLeft"） */
export std::string keyName(Key key, std::uint32_t modifiers = 0);

/** @brief 语义键码 → DOM 风格物理键位名（e.code：如 "KeyA" / "Digit1" / "ArrowLeft"） */
export std::string keyCodeName(Key key);

/** @brief 可打印键 US 字符（Shift 折算；不可打印返回 0；CapsLock 由调用方按需处理） */
export char keyToAscii(Key key, std::uint32_t modifiers = 0);

/** @brief 所有命名键常量（JS `keys` 对象导出源：{ 名称, 数值 }） */
export std::vector<std::pair<std::string, std::uint32_t>> keyConstants();
