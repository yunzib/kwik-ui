// ============================================================================
// kwik/core/props_tables.gen.h — 代码生成（scripts/kwik_props_codegen.py），禁手改
//
// cxx17 经典构建的反射替代表；cxx26 主线经 P2996 反射直接装配，不消费本头。
// 漂移门禁: python scripts/kwik_props_codegen.py --check
// 事实源: packages/core/prop_meta.cppm（kPropKeys 行序）+ packages/core/props.cppm（ViewProps 成员）
// ============================================================================
#ifndef KWIK_CORE_PROPS_TABLES_GEN_H
#define KWIK_CORE_PROPS_TABLES_GEN_H

#include "kwik/core/types.h"
#include "kwik/core/props.h"

using KW17Reader = TypedProp (*)(const ViewProps &);
using KW17Writer = void (*)(ViewProps &, const TypedProp &);

// 行序 = kPropKeys 行序（prop_meta.cppm）；手写行为 nullptr（make_meta 取
// 语义行函数指针，不经本表）。生成行语义与 cxx26 member_to_typed /
// typed_to_member 逐行等价。
inline constexpr KW17Reader kW17GenReaders[] = {
    [](const ViewProps &p) -> TypedProp { return TypedProp{static_cast<double>(p.opacity)}; },  /*  0 opacity */
    nullptr,  /*  1 scale（手写行） */
    [](const ViewProps &p) -> TypedProp { return TypedProp{p.visible}; },  /*  2 visible */
    [](const ViewProps &p) -> TypedProp { return TypedProp{p.background}; },  /*  3 background */
    [](const ViewProps &p) -> TypedProp { return TypedProp{static_cast<double>(p.borderRadius)}; },  /*  4 borderRadius */
    [](const ViewProps &p) -> TypedProp { return TypedProp{static_cast<double>(p.borderWidth)}; },  /*  5 borderWidth */
    [](const ViewProps &p) -> TypedProp { return TypedProp{p.borderColor}; },  /*  6 borderColor */
    nullptr,  /*  7 shadow（手写行） */
    [](const ViewProps &p) -> TypedProp { return TypedProp{p.transform.value_or(Transform{})}; },  /*  8 transform */
    nullptr,  /*  9 translateX（手写行） */
    nullptr,  /* 10 translateY（手写行） */
    nullptr,  /* 11 rotate（手写行） */
    nullptr,  /* 12 width（手写行） */
    nullptr,  /* 13 height（手写行） */
    [](const ViewProps &p) -> TypedProp { return TypedProp{p.padding}; },  /* 14 padding */
    [](const ViewProps &p) -> TypedProp { return TypedProp{p.margin}; },  /* 15 margin */
    nullptr,  /* 16 x（手写行） */
    nullptr,  /* 17 y（手写行） */
    [](const ViewProps &p) -> TypedProp { return TypedProp{static_cast<double>(p.absTop)}; },  /* 18 absTop */
    [](const ViewProps &p) -> TypedProp { return TypedProp{static_cast<double>(p.absLeft)}; },  /* 19 absLeft */
    [](const ViewProps &p) -> TypedProp { return TypedProp{static_cast<double>(p.absRight)}; },  /* 20 absRight */
    [](const ViewProps &p) -> TypedProp { return TypedProp{static_cast<double>(p.absBottom)}; },  /* 21 absBottom */
    nullptr,  /* 22 textColor（手写行） */
    nullptr,  /* 23 fontSize（手写行） */
    [](const ViewProps &p) -> TypedProp { return TypedProp{static_cast<double>(p.backdropBlur)}; },  /* 24 backdropBlur */
    [](const ViewProps &p) -> TypedProp { return TypedProp{static_cast<double>(p.backdropRefraction)}; },  /* 25 backdropRefraction */
    [](const ViewProps &p) -> TypedProp { return TypedProp{static_cast<double>(p.backdropSpecular)}; },  /* 26 backdropSpecular */
    [](const ViewProps &p) -> TypedProp { return TypedProp{static_cast<double>(p.flexGrow)}; },  /* 27 flexGrow */
    [](const ViewProps &p) -> TypedProp { return TypedProp{static_cast<double>(p.flexShrink)}; },  /* 28 flexShrink */
    [](const ViewProps &p) -> TypedProp { return TypedProp{static_cast<double>(p.flexBasis)}; },  /* 29 flexBasis */
    nullptr,  /* 30 gridRow（手写行） */
    nullptr,  /* 31 gridColumn（手写行） */
    nullptr,  /* 32 gridRowSpan（手写行） */
    nullptr,  /* 33 gridColumnSpan（手写行） */
    [](const ViewProps &p) -> TypedProp { return TypedProp{static_cast<double>(p.transitionDuration)}; },  /* 34 transitionDuration */
    nullptr,  /* 35 align（手写行） */
    nullptr,  /* 36 borderStyle（手写行） */
    nullptr,  /* 37 gradient（手写行） */
    [](const ViewProps &p) -> TypedProp { return TypedProp{p.disabled}; },  /* 38 disabled */
};

inline constexpr KW17Writer kW17GenWriters[] = {
    [](ViewProps &p, const TypedProp &v) { p.opacity = static_cast<float>(std::get<double>(v)); },
    nullptr,
    [](ViewProps &p, const TypedProp &v) { p.visible = std::get<bool>(v); },
    [](ViewProps &p, const TypedProp &v) { p.background = std::get<Color>(v); },
    [](ViewProps &p, const TypedProp &v) { p.borderRadius = static_cast<float>(std::get<double>(v)); },
    [](ViewProps &p, const TypedProp &v) { p.borderWidth = static_cast<float>(std::get<double>(v)); },
    [](ViewProps &p, const TypedProp &v) { p.borderColor = std::get<Color>(v); },
    nullptr,
    [](ViewProps &p, const TypedProp &v) { p.transform = std::get<Transform>(v); },
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    [](ViewProps &p, const TypedProp &v) { p.padding = std::get<EdgeInsets>(v); },
    [](ViewProps &p, const TypedProp &v) { p.margin = std::get<EdgeInsets>(v); },
    nullptr,
    nullptr,
    [](ViewProps &p, const TypedProp &v) { p.absTop = static_cast<float>(std::get<double>(v)); },
    [](ViewProps &p, const TypedProp &v) { p.absLeft = static_cast<float>(std::get<double>(v)); },
    [](ViewProps &p, const TypedProp &v) { p.absRight = static_cast<float>(std::get<double>(v)); },
    [](ViewProps &p, const TypedProp &v) { p.absBottom = static_cast<float>(std::get<double>(v)); },
    nullptr,
    nullptr,
    [](ViewProps &p, const TypedProp &v) { p.backdropBlur = static_cast<float>(std::get<double>(v)); },
    [](ViewProps &p, const TypedProp &v) { p.backdropRefraction = static_cast<float>(std::get<double>(v)); },
    [](ViewProps &p, const TypedProp &v) { p.backdropSpecular = static_cast<float>(std::get<double>(v)); },
    [](ViewProps &p, const TypedProp &v) { p.flexGrow = static_cast<float>(std::get<double>(v)); },
    [](ViewProps &p, const TypedProp &v) { p.flexShrink = static_cast<float>(std::get<double>(v)); },
    [](ViewProps &p, const TypedProp &v) { p.flexBasis = static_cast<float>(std::get<double>(v)); },
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    [](ViewProps &p, const TypedProp &v) { p.transitionDuration = static_cast<float>(std::get<double>(v)); },
    nullptr,
    nullptr,
    nullptr,
    [](ViewProps &p, const TypedProp &v) { p.disabled = std::get<bool>(v); },
};

#endif // KWIK_CORE_PROPS_TABLES_GEN_H
