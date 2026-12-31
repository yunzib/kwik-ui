// ── X11 KeySym（XK_*）→ KwiK 语义键码（Key 数值，与 Win32 VK 对齐）──
// 纯头文件、不引入 X11 头依赖（单测可直接 include）。数值取 X11 keysymdef.h
// 协议稳定常量；文本输入仍走 XIM/Xutf8LookupString，不在此表生成字符。
#ifndef KWIK_PLATFORM_INPUT_X11_H
#define KWIK_PLATFORM_INPUT_X11_H

#include <cstdint>

namespace kwik_x11 {

inline constexpr std::uint32_t keySymToKey(std::uint64_t ks) {
    // Latin-1 可打印 ASCII：字母映射 KeyA..KeyZ，数字/标点映射 Win32 VK 兼容值
    if (ks >= 'a' && ks <= 'z') return 0x41u + static_cast<std::uint32_t>(ks - 'a');
    if (ks >= 'A' && ks <= 'Z') return 0x41u + static_cast<std::uint32_t>(ks - 'A');
    if (ks >= '0' && ks <= '9') return 0x30u + static_cast<std::uint32_t>(ks - '0');
    switch (ks) {
    // 控制/编辑/导航
    case 0xff08u: return 0x08u;    // XK_BackSpace
    case 0xff09u: return 0x09u;    // XK_Tab
    case 0xfe20u: return 0x09u;    // XK_ISO_Left_Tab
    case 0xff0du:                  // XK_Return
    case 0xff8du: return 0x0Du;    // XK_KP_Enter
    case 0xff13u: return 0x13u;    // XK_Pause
    case 0xffe5u: return 0x14u;    // XK_Caps_Lock
    case 0xff1bu: return 0x1Bu;    // XK_Escape
    case 0x0020u: return 0x20u;    // space
    case 0xff55u: return 0x21u;    // XK_Page_Up
    case 0xff56u: return 0x22u;    // XK_Page_Down
    case 0xff57u: return 0x23u;    // XK_End
    case 0xff50u: return 0x24u;    // XK_Home
    case 0xff51u: return 0x25u;    // XK_Left
    case 0xff52u: return 0x26u;    // XK_Up
    case 0xff53u: return 0x27u;    // XK_Right
    case 0xff54u: return 0x28u;    // XK_Down
    case 0xff61u: return 0x2Cu;    // XK_Print
    case 0xff63u: return 0x2Du;    // XK_Insert
    case 0xffffu: return 0x2Eu;    // XK_Delete

    // 修饰键
    case 0xffe1u:                  // XK_Shift_L
    case 0xffe2u: return 0x10u;    // XK_Shift_R
    case 0xffe3u:                  // XK_Control_L
    case 0xffe4u: return 0x11u;    // XK_Control_R
    case 0xffe9u:                  // XK_Alt_L
    case 0xffeau: return 0x12u;    // XK_Alt_R
    case 0xffe7u:                  // XK_Meta_L
    case 0xffebu: return 0x5Bu;    // XK_Super_L → MetaLeft
    case 0xffe8u:                  // XK_Meta_R
    case 0xffecu: return 0x5Cu;    // XK_Super_R → MetaRight

    // 功能键 F1..F12
    case 0xffbeu: return 0x70u;
    case 0xffbfu: return 0x71u;
    case 0xffc0u: return 0x72u;
    case 0xffc1u: return 0x73u;
    case 0xffc2u: return 0x74u;
    case 0xffc3u: return 0x75u;
    case 0xffc4u: return 0x76u;
    case 0xffc5u: return 0x77u;
    case 0xffc6u: return 0x78u;
    case 0xffc7u: return 0x79u;
    case 0xffc8u: return 0x7Au;
    case 0xffc9u: return 0x7Bu;

    // 锁定键
    case 0xff7fu: return 0x90u;    // XK_Num_Lock
    case 0xff14u: return 0x91u;    // XK_Scroll_Lock

    // 标点（未 Shift 的基准键）
    case 0x003bu: return 0xBAu;    // ';'
    case 0x003du: return 0xBBu;    // '='
    case 0x002cu: return 0xBCu;    // ','
    case 0x002du: return 0xBDu;    // '-'
    case 0x002eu: return 0xBEu;    // '.'
    case 0x002fu: return 0xBFu;    // '/'
    case 0x0060u: return 0xC0u;    // '`'
    case 0x005bu: return 0xDBu;    // '['
    case 0x005cu: return 0xDCu;    // '\\'
    case 0x005du: return 0xDDu;    // ']'
    case 0x0027u: return 0xDEu;    // '\''

    // Shift 后的标点仍映射到物理基准键（键语义与文档键码一致）
    case 0x0021u: return 0x31u;    // !
    case 0x0040u: return 0x32u;    // @
    case 0x0023u: return 0x33u;    // #
    case 0x0024u: return 0x34u;    // $
    case 0x0025u: return 0x35u;    // %
    case 0x005eu: return 0x36u;    // ^
    case 0x0026u: return 0x37u;    // &
    case 0x002au: return 0x38u;    // *
    case 0x0028u: return 0x39u;    // (
    case 0x0029u: return 0x30u;    // )
    case 0x005fu: return 0xBDu;    // _
    case 0x002bu: return 0xBBu;    // +
    case 0x007bu: return 0xDBu;    // {
    case 0x007du: return 0xDDu;    // }
    case 0x007cu: return 0xDCu;    // |
    case 0x003au: return 0xBAu;    // :
    case 0x0022u: return 0xDEu;    // "
    case 0x003cu: return 0xBCu;    // <
    case 0x003eu: return 0xBEu;    // >
    case 0x003fu: return 0xBFu;    // ?
    case 0x007eu: return 0xC0u;    // ~

    // 小键盘
    case 0xffaau: return 0x6Au;    // XK_KP_Multiply
    case 0xffabu: return 0x6Bu;    // XK_KP_Add
    case 0xffacu: return 0x6Cu;    // XK_KP_Separator
    case 0xffadu: return 0x6Du;    // XK_KP_Subtract
    case 0xffaeu: return 0x6Eu;    // XK_KP_Decimal
    case 0xffafu: return 0x6Fu;    // XK_KP_Divide
    default: break;
    }
    if (ks >= 0xffb0u && ks <= 0xffb9u) return 0x60u + static_cast<std::uint32_t>(ks - 0xffb0u);
    return 0u;
}

}    // namespace kwik_x11

#endif    // KWIK_PLATFORM_INPUT_X11_H
