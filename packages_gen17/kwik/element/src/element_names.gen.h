// ============================================================================
// kwik/element/src/element_names.gen.h — 代码生成（scripts/kwik_props_codegen.py），禁手改
//
// cxx17 经典构建的反射替代表；cxx26 主线经 P2996 反射直接装配，不消费本头。
// 漂移门禁: python scripts/kwik_props_codegen.py --check
// 事实源: packages/element/element_type.cppm（ElementType 枚举）
// ============================================================================
#ifndef KWIK_ELEMENT_SRC_ELEMENT_NAMES_GEN_H
#define KWIK_ELEMENT_SRC_ELEMENT_NAMES_GEN_H

#include <array>
#include <string_view>

// 枚举成员序 = 枚举值 = 表下标（与 cxx26 builtin_names() 同构）
inline constexpr std::array<std::string_view, 36> kBuiltinNames = {
    "View",
    "Button",
    "Text",
    "Input",
    "Image",
    "Checkbox",
    "RadioButton",
    "Dropdown",
    "TextArea",
    "FlexLayout",
    "GridLayout",
    "ListLayout",
    "StackLayout",
    "RadioGroup",
    "Slider",
    "ProgressBar",
    "Switch",
    "Line",
    "Spinner",
    "Table",
    "TextView",
    "RootView",
    "Tabs",
    "G2D",
    "ThemeProvider",
    "StackIndex",
    "LayerView",
    "ScrollView",
    "TreeMenu",
    "LazyList",
    "Keyboard",
    "DateTimePicker",
    "Chart",
    "ProgressRing",
    "SpinBox",
    "Expansion",
};

#endif // KWIK_ELEMENT_SRC_ELEMENT_NAMES_GEN_H
