    // ── evdev keycode（KEY_*）→ 语义键码（Key 数值，与 Win32 VK 对齐）+ US QWERTY 文本字符 ──
    // 默认 US QWERTY 表产出文本字符。RawEvent 全库口径与 win32 WndProc 一致；不做 IME/布局切换，
    // 首版够用。Wayland 的 wl_keyboard 与 DRM 的 evdev 读到的都是同一套 Linux 键码。
#ifndef KWIK_PLATFORM_INPUT_EVDEV_H
#define KWIK_PLATFORM_INPUT_EVDEV_H

#include <cstdint>

namespace kwik_evdev {

struct KeyDef {
    std::uint32_t evdev;
    std::uint32_t key;    // 语义键码（Key 数值，与 Win32 VK 对齐）
    char base;       // 无修饰字符（0 = 不产生文本）
    char shifted;    // Shift 字符
};

// Linux evdev keycode 表（KEY_*；US QWERTY 文本）
inline constexpr KeyDef kKeyDefs[] = {
    {1, 27, 0, 0},      {2, 49, '1', '!'},   {3, 50, '2', '@'},   {4, 51, '3', '#'},   {5, 52, '4', '$'},
    {6, 53, '5', '%'},  {7, 54, '6', '^'},   {8, 55, '7', '&'},   {9, 56, '8', '*'},   {10, 57, '9', '('},
    {11, 48, '0', ')'}, {12, 189, '-', '_'},  {13, 187, '=', '+'}, {14, 8, 0, 0},       {15, 9, 0, 0},
    {16, 81, 'q', 'Q'}, {17, 87, 'w', 'W'},  {18, 69, 'e', 'E'},  {19, 82, 'r', 'R'},  {20, 84, 't', 'T'},
    {21, 89, 'y', 'Y'}, {22, 85, 'u', 'U'},  {23, 73, 'i', 'I'},  {24, 79, 'o', 'O'},  {25, 80, 'p', 'P'},
    {26, 219, '[', '{'}, {27, 221, ']', '}'}, {28, 13, 0, 0},     {29, 17, 0, 0},      {30, 65, 'a', 'A'},
    {31, 83, 's', 'S'}, {32, 68, 'd', 'D'},  {33, 70, 'f', 'F'},  {34, 71, 'g', 'G'},  {35, 72, 'h', 'H'},
    {36, 74, 'j', 'J'}, {37, 75, 'k', 'K'},  {38, 76, 'l', 'L'},  {39, 186, ';', ':'}, {40, 222, '\'', '"'},
    {41, 192, '`', '~'}, {42, 16, 0, 0},     {43, 220, '\\', '|'}, {44, 90, 'z', 'Z'},  {45, 88, 'x', 'X'},
    {46, 67, 'c', 'C'}, {47, 86, 'v', 'V'},  {48, 66, 'b', 'B'},  {49, 78, 'n', 'N'},  {50, 77, 'm', 'M'},
    {51, 188, ',', '<'}, {52, 190, '.', '>'}, {53, 191, '/', '?'}, {54, 16, 0, 0},      {56, 18, 0, 0},
    {57, 32, ' ', ' '}, {58, 20, 0, 0},      {59, 112, 0, 0},     {60, 113, 0, 0},     {61, 114, 0, 0},
    {62, 115, 0, 0},    {63, 116, 0, 0},     {64, 117, 0, 0},     {65, 118, 0, 0},     {66, 119, 0, 0},
    {67, 120, 0, 0},    {68, 121, 0, 0},     {87, 122, 0, 0},     {88, 123, 0, 0},     {96, 13, 0, 0},
    {97, 17, 0, 0},     {100, 18, 0, 0},     {102, 36, 0, 0},     {103, 38, 0, 0},     {104, 33, 0, 0},
    {105, 37, 0, 0},    {106, 39, 0, 0},     {107, 35, 0, 0},     {108, 40, 0, 0},     {109, 34, 0, 0},
    {110, 45, 0, 0},    {111, 46, 0, 0},     {125, 91, 0, 0},     {126, 91, 0, 0},
};

inline const KeyDef *findKey(std::uint32_t evdev) {
    for (const auto &k : kKeyDefs) {
        if (k.evdev == evdev) return &k;
    }
    return nullptr;
}

// ── evdev/xkb 翻译槽 ───────────────────────────────────────────────────────
// 默认：内置 US QWERTY 表（evdev → 语义键码 + ASCII 文本，Shift 折算；
// Ctrl/Alt 组合不产文本——快捷键语义）。
// xkb 布局接入点：Wayland 收到 wl_keyboard.keymap 或宿主解析出 xkb keymap 后，
// 可实现 Translator 并经 setTranslator 安装，按实际布局返回语义键码与文本码点；
// 槽为空即回退 US 表，不引入 libxkbcommon 硬依赖。
//
// 入参 modifiers 为框架修饰位（bit0=Ctrl / bit1=Shift / bit2=Alt / bit3=Meta）。
struct Translation {
    std::uint32_t keyCode = 0;     // 语义键码（Key 数值；0=未知）
    std::uint32_t charCode = 0;    // 文本 Unicode 码点（0=不产生文本）
};

using Translator = Translation (*)(std::uint32_t evdev, std::uint32_t modifiers, bool capsLock);

inline Translator &translatorSlot() {
    static Translator fn = nullptr;
    return fn;
}

inline void setTranslator(Translator fn) { translatorSlot() = fn; }

inline Translation translate(std::uint32_t evdev, std::uint32_t modifiers, bool capsLock) {
    if (auto fn = translatorSlot()) return fn(evdev, modifiers, capsLock);
    Translation out;
    const KeyDef *def = findKey(evdev);
    if (!def) return out;
    out.keyCode = def->key;
    const bool ctrl = (modifiers & 0x01) != 0;
    const bool shift = (modifiers & 0x02) != 0;
    const bool alt = (modifiers & 0x04) != 0;
    if (def->base != 0 && !ctrl && !alt) {
        char c = def->base;
        if (c >= 'a' && c <= 'z') {
            c = (shift != capsLock) ? static_cast<char>(c - 32) : c;    // Caps 与 Shift 互抵
        } else {
            c = shift ? def->shifted : def->base;
        }
        out.charCode = static_cast<std::uint32_t>(static_cast<unsigned char>(c));
    }
    return out;
}

}    // namespace kwik_evdev

#endif    // KWIK_PLATFORM_INPUT_EVDEV_H
