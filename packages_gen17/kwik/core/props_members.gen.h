// ============================================================================
// kwik/core/props_members.gen.h — 代码生成（scripts/kwik_props_codegen.py），禁手改
//
// cxx17 经典构建的反射替代表；cxx26 主线经 P2996 反射直接装配，不消费本头。
// 漂移门禁: python scripts/kwik_props_codegen.py --check
// 事实源: packages/core/*.cppm 的 *Props + TextContent 结构体
// ============================================================================
#ifndef KWIK_CORE_PROPS_MEMBERS_GEN_H
#define KWIK_CORE_PROPS_MEMBERS_GEN_H

#include <cstddef>

// 结构体定义随各包接口头；本头只挂特化。未登记结构体走主模板
// （无 each）= cxx17 编译错（fail-loud）。
#include "kwik/core/props.h"
#include "kwik/core/theme.h"

template <typename P> struct PropsMembers;

template <> struct PropsMembers<ButtonStateProps> {
    static constexpr std::size_t count = 8;
    template <typename F> static void each(F &&f, ButtonStateProps &p) {
        f("hoverBackground", p.hoverBackground), f("pressedBackground", p.pressedBackground), f("pressedScale", p.pressedScale), f("hoverBorderColor", p.hoverBorderColor), f("pressedBorderColor", p.pressedBorderColor), f("hoverShadow", p.hoverShadow), f("pressedShadow", p.pressedShadow), f("hasBackground", p.hasBackground);
    }
    template <typename F> static void each2(F &&f, const ButtonStateProps &a, const ButtonStateProps &b) {
        f("hoverBackground", a.hoverBackground, b.hoverBackground), f("pressedBackground", a.pressedBackground, b.pressedBackground), f("pressedScale", a.pressedScale, b.pressedScale), f("hoverBorderColor", a.hoverBorderColor, b.hoverBorderColor), f("pressedBorderColor", a.pressedBorderColor, b.pressedBorderColor), f("hoverShadow", a.hoverShadow, b.hoverShadow), f("pressedShadow", a.pressedShadow, b.pressedShadow), f("hasBackground", a.hasBackground, b.hasBackground);
    }
};

template <> struct PropsMembers<CheckboxProps> {
    static constexpr std::size_t count = 9;
    template <typename F> static void each(F &&f, CheckboxProps &p) {
        f("checked", p.checked), f("checkedColor", p.checkedColor), f("uncheckedColor", p.uncheckedColor), f("checkedFillColor", p.checkedFillColor), f("checkMarkColor", p.checkMarkColor), f("boxSize", p.boxSize), f("borderRadius", p.borderRadius), f("ringWidth", p.ringWidth), f("textSpacing", p.textSpacing);
    }
    template <typename F> static void each2(F &&f, const CheckboxProps &a, const CheckboxProps &b) {
        f("checked", a.checked, b.checked), f("checkedColor", a.checkedColor, b.checkedColor), f("uncheckedColor", a.uncheckedColor, b.uncheckedColor), f("checkedFillColor", a.checkedFillColor, b.checkedFillColor), f("checkMarkColor", a.checkMarkColor, b.checkMarkColor), f("boxSize", a.boxSize, b.boxSize), f("borderRadius", a.borderRadius, b.borderRadius), f("ringWidth", a.ringWidth, b.ringWidth), f("textSpacing", a.textSpacing, b.textSpacing);
    }
};

template <> struct PropsMembers<ColorScheme> {
    static constexpr std::size_t count = 13;
    template <typename F> static void each(F &&f, ColorScheme &p) {
        f("primary", p.primary), f("onPrimary", p.onPrimary), f("surface", p.surface), f("onSurface", p.onSurface), f("surfaceVariant", p.surfaceVariant), f("onSurfaceVariant", p.onSurfaceVariant), f("error", p.error), f("onError", p.onError), f("outline", p.outline), f("divider", p.divider), f("disabled", p.disabled), f("disabledText", p.disabledText), f("chartPalette", p.chartPalette);
    }
    template <typename F> static void each2(F &&f, const ColorScheme &a, const ColorScheme &b) {
        f("primary", a.primary, b.primary), f("onPrimary", a.onPrimary, b.onPrimary), f("surface", a.surface, b.surface), f("onSurface", a.onSurface, b.onSurface), f("surfaceVariant", a.surfaceVariant, b.surfaceVariant), f("onSurfaceVariant", a.onSurfaceVariant, b.onSurfaceVariant), f("error", a.error, b.error), f("onError", a.onError, b.onError), f("outline", a.outline, b.outline), f("divider", a.divider, b.divider), f("disabled", a.disabled, b.disabled), f("disabledText", a.disabledText, b.disabledText), f("chartPalette", a.chartPalette, b.chartPalette);
    }
};

template <> struct PropsMembers<ContainerProps> {
    static constexpr std::size_t count = 17;
    template <typename F> static void each(F &&f, ContainerProps &p) {
        f("flexDirection", p.flexDirection), f("flexWrap", p.flexWrap), f("mainAxisAlignment", p.mainAxisAlignment), f("crossAxisAlignment", p.crossAxisAlignment), f("gap", p.gap), f("gridCols", p.gridCols), f("gridRows", p.gridRows), f("columnGap", p.columnGap), f("rowGap", p.rowGap), f("columnTracks", p.columnTracks), f("rowTracks", p.rowTracks), f("gridAutoFlow", p.gridAutoFlow), f("gridJustifyItems", p.gridJustifyItems), f("gridAlignItems", p.gridAlignItems), f("scrollDir", p.scrollDir), f("dividerColor", p.dividerColor), f("dividerHeight", p.dividerHeight);
    }
    template <typename F> static void each2(F &&f, const ContainerProps &a, const ContainerProps &b) {
        f("flexDirection", a.flexDirection, b.flexDirection), f("flexWrap", a.flexWrap, b.flexWrap), f("mainAxisAlignment", a.mainAxisAlignment, b.mainAxisAlignment), f("crossAxisAlignment", a.crossAxisAlignment, b.crossAxisAlignment), f("gap", a.gap, b.gap), f("gridCols", a.gridCols, b.gridCols), f("gridRows", a.gridRows, b.gridRows), f("columnGap", a.columnGap, b.columnGap), f("rowGap", a.rowGap, b.rowGap), f("columnTracks", a.columnTracks, b.columnTracks), f("rowTracks", a.rowTracks, b.rowTracks), f("gridAutoFlow", a.gridAutoFlow, b.gridAutoFlow), f("gridJustifyItems", a.gridJustifyItems, b.gridJustifyItems), f("gridAlignItems", a.gridAlignItems, b.gridAlignItems), f("scrollDir", a.scrollDir, b.scrollDir), f("dividerColor", a.dividerColor, b.dividerColor), f("dividerHeight", a.dividerHeight, b.dividerHeight);
    }
};

template <> struct PropsMembers<DateTimePickerProps> {
    static constexpr std::size_t count = 22;
    template <typename F> static void each(F &&f, DateTimePickerProps &p) {
        f("placeholder", p.placeholder), f("value", p.value), f("mode", p.mode), f("fontSize", p.fontSize), f("cellSize", p.cellSize), f("wheelItemHeight", p.wheelItemHeight), f("wheelColWidth", p.wheelColWidth), f("wheelVisibleRows", p.wheelVisibleRows), f("textColor", p.textColor), f("placeholderColor", p.placeholderColor), f("arrowColor", p.arrowColor), f("panelBackground", p.panelBackground), f("headerColor", p.headerColor), f("weekdayColor", p.weekdayColor), f("todayColor", p.todayColor), f("selectedBackground", p.selectedBackground), f("selectedTextColor", p.selectedTextColor), f("hoverBackground", p.hoverBackground), f("outOfMonthColor", p.outOfMonthColor), f("navArrowColor", p.navArrowColor), f("wheelDimColor", p.wheelDimColor), f("separatorColor", p.separatorColor);
    }
    template <typename F> static void each2(F &&f, const DateTimePickerProps &a, const DateTimePickerProps &b) {
        f("placeholder", a.placeholder, b.placeholder), f("value", a.value, b.value), f("mode", a.mode, b.mode), f("fontSize", a.fontSize, b.fontSize), f("cellSize", a.cellSize, b.cellSize), f("wheelItemHeight", a.wheelItemHeight, b.wheelItemHeight), f("wheelColWidth", a.wheelColWidth, b.wheelColWidth), f("wheelVisibleRows", a.wheelVisibleRows, b.wheelVisibleRows), f("textColor", a.textColor, b.textColor), f("placeholderColor", a.placeholderColor, b.placeholderColor), f("arrowColor", a.arrowColor, b.arrowColor), f("panelBackground", a.panelBackground, b.panelBackground), f("headerColor", a.headerColor, b.headerColor), f("weekdayColor", a.weekdayColor, b.weekdayColor), f("todayColor", a.todayColor, b.todayColor), f("selectedBackground", a.selectedBackground, b.selectedBackground), f("selectedTextColor", a.selectedTextColor, b.selectedTextColor), f("hoverBackground", a.hoverBackground, b.hoverBackground), f("outOfMonthColor", a.outOfMonthColor, b.outOfMonthColor), f("navArrowColor", a.navArrowColor, b.navArrowColor), f("wheelDimColor", a.wheelDimColor, b.wheelDimColor), f("separatorColor", a.separatorColor, b.separatorColor);
    }
};

template <> struct PropsMembers<DropdownProps> {
    static constexpr std::size_t count = 13;
    template <typename F> static void each(F &&f, DropdownProps &p) {
        f("placeholder", p.placeholder), f("value", p.value), f("items", p.items), f("selectedIndex", p.selectedIndex), f("fontSize", p.fontSize), f("itemHeight", p.itemHeight), f("maxVisibleItems", p.maxVisibleItems), f("textColor", p.textColor), f("placeholderColor", p.placeholderColor), f("arrowColor", p.arrowColor), f("menuBackground", p.menuBackground), f("hoverBackground", p.hoverBackground), f("selectedBackground", p.selectedBackground);
    }
    template <typename F> static void each2(F &&f, const DropdownProps &a, const DropdownProps &b) {
        f("placeholder", a.placeholder, b.placeholder), f("value", a.value, b.value), f("items", a.items, b.items), f("selectedIndex", a.selectedIndex, b.selectedIndex), f("fontSize", a.fontSize, b.fontSize), f("itemHeight", a.itemHeight, b.itemHeight), f("maxVisibleItems", a.maxVisibleItems, b.maxVisibleItems), f("textColor", a.textColor, b.textColor), f("placeholderColor", a.placeholderColor, b.placeholderColor), f("arrowColor", a.arrowColor, b.arrowColor), f("menuBackground", a.menuBackground, b.menuBackground), f("hoverBackground", a.hoverBackground, b.hoverBackground), f("selectedBackground", a.selectedBackground, b.selectedBackground);
    }
};

template <> struct PropsMembers<ImageProps> {
    static constexpr std::size_t count = 9;
    template <typename F> static void each(F &&f, ImageProps &p) {
        f("src", p.src), f("svg", p.svg), f("data", p.data), f("bufferWidth", p.bufferWidth), f("bufferHeight", p.bufferHeight), f("source", p.source), f("fit", p.fit), f("imageOpacity", p.imageOpacity), f("dataHash", p.dataHash);
    }
    template <typename F> static void each2(F &&f, const ImageProps &a, const ImageProps &b) {
        f("src", a.src, b.src), f("svg", a.svg, b.svg), f("data", a.data, b.data), f("bufferWidth", a.bufferWidth, b.bufferWidth), f("bufferHeight", a.bufferHeight, b.bufferHeight), f("source", a.source, b.source), f("fit", a.fit, b.fit), f("imageOpacity", a.imageOpacity, b.imageOpacity), f("dataHash", a.dataHash, b.dataHash);
    }
};

template <> struct PropsMembers<InputProps> {
    static constexpr std::size_t count = 14;
    template <typename F> static void each(F &&f, InputProps &p) {
        f("value", p.value), f("placeholder", p.placeholder), f("fontSize", p.fontSize), f("textColor", p.textColor), f("placeholderColor", p.placeholderColor), f("cursorColor", p.cursorColor), f("focusedBorderColor", p.focusedBorderColor), f("maxLength", p.maxLength), f("readOnly", p.readOnly), f("isPassword", p.isPassword), f("isNumber", p.isNumber), f("min", p.min), f("max", p.max), f("step", p.step);
    }
    template <typename F> static void each2(F &&f, const InputProps &a, const InputProps &b) {
        f("value", a.value, b.value), f("placeholder", a.placeholder, b.placeholder), f("fontSize", a.fontSize, b.fontSize), f("textColor", a.textColor, b.textColor), f("placeholderColor", a.placeholderColor, b.placeholderColor), f("cursorColor", a.cursorColor, b.cursorColor), f("focusedBorderColor", a.focusedBorderColor, b.focusedBorderColor), f("maxLength", a.maxLength, b.maxLength), f("readOnly", a.readOnly, b.readOnly), f("isPassword", a.isPassword, b.isPassword), f("isNumber", a.isNumber, b.isNumber), f("min", a.min, b.min), f("max", a.max, b.max), f("step", a.step, b.step);
    }
};

template <> struct PropsMembers<KeyboardProps> {
    static constexpr std::size_t count = 17;
    template <typename F> static void each(F &&f, KeyboardProps &p) {
        f("visible", p.visible), f("layout", p.layout), f("keyHeight", p.keyHeight), f("background", p.background), f("keyBackground", p.keyBackground), f("keyActiveBackground", p.keyActiveBackground), f("keyTextColor", p.keyTextColor), f("keyFontSize", p.keyFontSize), f("keyGap", p.keyGap), f("keyRadius", p.keyRadius), f("panelRadius", p.panelRadius), f("panelPadding", p.panelPadding), f("dock", p.dock), f("widthRatio", p.widthRatio), f("offsetBottom", p.offsetBottom), f("x", p.x), f("y", p.y);
    }
    template <typename F> static void each2(F &&f, const KeyboardProps &a, const KeyboardProps &b) {
        f("visible", a.visible, b.visible), f("layout", a.layout, b.layout), f("keyHeight", a.keyHeight, b.keyHeight), f("background", a.background, b.background), f("keyBackground", a.keyBackground, b.keyBackground), f("keyActiveBackground", a.keyActiveBackground, b.keyActiveBackground), f("keyTextColor", a.keyTextColor, b.keyTextColor), f("keyFontSize", a.keyFontSize, b.keyFontSize), f("keyGap", a.keyGap, b.keyGap), f("keyRadius", a.keyRadius, b.keyRadius), f("panelRadius", a.panelRadius, b.panelRadius), f("panelPadding", a.panelPadding, b.panelPadding), f("dock", a.dock, b.dock), f("widthRatio", a.widthRatio, b.widthRatio), f("offsetBottom", a.offsetBottom, b.offsetBottom), f("x", a.x, b.x), f("y", a.y, b.y);
    }
};

template <> struct PropsMembers<LayerProps> {
    static constexpr std::size_t count = 14;
    template <typename F> static void each(F &&f, LayerProps &p) {
        f("active", p.active), f("modal", p.modal), f("maskColor", p.maskColor), f("maskClosable", p.maskClosable), f("transparent", p.transparent), f("anchor", p.anchor), f("position", p.position), f("offsetX", p.offsetX), f("offsetY", p.offsetY), f("width", p.width), f("height", p.height), f("background", p.background), f("borderRadius", p.borderRadius), f("padding", p.padding);
    }
    template <typename F> static void each2(F &&f, const LayerProps &a, const LayerProps &b) {
        f("active", a.active, b.active), f("modal", a.modal, b.modal), f("maskColor", a.maskColor, b.maskColor), f("maskClosable", a.maskClosable, b.maskClosable), f("transparent", a.transparent, b.transparent), f("anchor", a.anchor, b.anchor), f("position", a.position, b.position), f("offsetX", a.offsetX, b.offsetX), f("offsetY", a.offsetY, b.offsetY), f("width", a.width, b.width), f("height", a.height, b.height), f("background", a.background, b.background), f("borderRadius", a.borderRadius, b.borderRadius), f("padding", a.padding, b.padding);
    }
};

template <> struct PropsMembers<LazyListProps> {
    static constexpr std::size_t count = 6;
    template <typename F> static void each(F &&f, LazyListProps &p) {
        f("itemHeight", p.itemHeight), f("itemWidth", p.itemWidth), f("estimatedItemSize", p.estimatedItemSize), f("overscan", p.overscan), f("dividerHeight", p.dividerHeight), f("dividerColor", p.dividerColor);
    }
    template <typename F> static void each2(F &&f, const LazyListProps &a, const LazyListProps &b) {
        f("itemHeight", a.itemHeight, b.itemHeight), f("itemWidth", a.itemWidth, b.itemWidth), f("estimatedItemSize", a.estimatedItemSize, b.estimatedItemSize), f("overscan", a.overscan, b.overscan), f("dividerHeight", a.dividerHeight, b.dividerHeight), f("dividerColor", a.dividerColor, b.dividerColor);
    }
};

template <> struct PropsMembers<LineProps> {
    static constexpr std::size_t count = 3;
    template <typename F> static void each(F &&f, LineProps &p) {
        f("direction", p.direction), f("strokeWidth", p.strokeWidth), f("color", p.color);
    }
    template <typename F> static void each2(F &&f, const LineProps &a, const LineProps &b) {
        f("direction", a.direction, b.direction), f("strokeWidth", a.strokeWidth, b.strokeWidth), f("color", a.color, b.color);
    }
};

template <> struct PropsMembers<ProgressBarProps> {
    static constexpr std::size_t count = 6;
    template <typename F> static void each(F &&f, ProgressBarProps &p) {
        f("value", p.value), f("min", p.min), f("max", p.max), f("color", p.color), f("trackColor", p.trackColor), f("trackHeight", p.trackHeight);
    }
    template <typename F> static void each2(F &&f, const ProgressBarProps &a, const ProgressBarProps &b) {
        f("value", a.value, b.value), f("min", a.min, b.min), f("max", a.max, b.max), f("color", a.color, b.color), f("trackColor", a.trackColor, b.trackColor), f("trackHeight", a.trackHeight, b.trackHeight);
    }
};

template <> struct PropsMembers<ProgressRingProps> {
    static constexpr std::size_t count = 11;
    template <typename F> static void each(F &&f, ProgressRingProps &p) {
        f("value", p.value), f("min", p.min), f("max", p.max), f("trackColor", p.trackColor), f("trackThickness", p.trackThickness), f("thickness", p.thickness), f("startColor", p.startColor), f("endColor", p.endColor), f("startAngle", p.startAngle), f("sweep", p.sweep), f("roundCap", p.roundCap);
    }
    template <typename F> static void each2(F &&f, const ProgressRingProps &a, const ProgressRingProps &b) {
        f("value", a.value, b.value), f("min", a.min, b.min), f("max", a.max, b.max), f("trackColor", a.trackColor, b.trackColor), f("trackThickness", a.trackThickness, b.trackThickness), f("thickness", a.thickness, b.thickness), f("startColor", a.startColor, b.startColor), f("endColor", a.endColor, b.endColor), f("startAngle", a.startAngle, b.startAngle), f("sweep", a.sweep, b.sweep), f("roundCap", a.roundCap, b.roundCap);
    }
};

template <> struct PropsMembers<RadioButtonProps> {
    static constexpr std::size_t count = 10;
    template <typename F> static void each(F &&f, RadioButtonProps &p) {
        f("checked", p.checked), f("group", p.group), f("value", p.value), f("checkedColor", p.checkedColor), f("uncheckedColor", p.uncheckedColor), f("dotColor", p.dotColor), f("radioSize", p.radioSize), f("dotSize", p.dotSize), f("ringWidth", p.ringWidth), f("textSpacing", p.textSpacing);
    }
    template <typename F> static void each2(F &&f, const RadioButtonProps &a, const RadioButtonProps &b) {
        f("checked", a.checked, b.checked), f("group", a.group, b.group), f("value", a.value, b.value), f("checkedColor", a.checkedColor, b.checkedColor), f("uncheckedColor", a.uncheckedColor, b.uncheckedColor), f("dotColor", a.dotColor, b.dotColor), f("radioSize", a.radioSize, b.radioSize), f("dotSize", a.dotSize, b.dotSize), f("ringWidth", a.ringWidth, b.ringWidth), f("textSpacing", a.textSpacing, b.textSpacing);
    }
};

template <> struct PropsMembers<RadioGroupProps> {
    static constexpr std::size_t count = 2;
    template <typename F> static void each(F &&f, RadioGroupProps &p) {
        f("name", p.name), f("selected", p.selected);
    }
    template <typename F> static void each2(F &&f, const RadioGroupProps &a, const RadioGroupProps &b) {
        f("name", a.name, b.name), f("selected", a.selected, b.selected);
    }
};

template <> struct PropsMembers<RichTextProps> {
    static constexpr std::size_t count = 8;
    template <typename F> static void each(F &&f, RichTextProps &p) {
        f("content", p.content), f("selectable", p.selectable), f("lineHeight", p.lineHeight), f("textAlign", p.textAlign), f("selectionColor", p.selectionColor), f("selectionPadY", p.selectionPadY), f("linkColor", p.linkColor), f("highlightColor", p.highlightColor);
    }
    template <typename F> static void each2(F &&f, const RichTextProps &a, const RichTextProps &b) {
        f("content", a.content, b.content), f("selectable", a.selectable, b.selectable), f("lineHeight", a.lineHeight, b.lineHeight), f("textAlign", a.textAlign, b.textAlign), f("selectionColor", a.selectionColor, b.selectionColor), f("selectionPadY", a.selectionPadY, b.selectionPadY), f("linkColor", a.linkColor, b.linkColor), f("highlightColor", a.highlightColor, b.highlightColor);
    }
};

template <> struct PropsMembers<ScrollViewProps> {
    static constexpr std::size_t count = 7;
    template <typename F> static void each(F &&f, ScrollViewProps &p) {
        f("direction", p.direction), f("showScrollbar", p.showScrollbar), f("scrollbarThickness", p.scrollbarThickness), f("scrollbarColor", p.scrollbarColor), f("scrollbarTrackColor", p.scrollbarTrackColor), f("scrollStep", p.scrollStep), f("reachEndThreshold", p.reachEndThreshold);
    }
    template <typename F> static void each2(F &&f, const ScrollViewProps &a, const ScrollViewProps &b) {
        f("direction", a.direction, b.direction), f("showScrollbar", a.showScrollbar, b.showScrollbar), f("scrollbarThickness", a.scrollbarThickness, b.scrollbarThickness), f("scrollbarColor", a.scrollbarColor, b.scrollbarColor), f("scrollbarTrackColor", a.scrollbarTrackColor, b.scrollbarTrackColor), f("scrollStep", a.scrollStep, b.scrollStep), f("reachEndThreshold", a.reachEndThreshold, b.reachEndThreshold);
    }
};

template <> struct PropsMembers<ShapeTheme> {
    static constexpr std::size_t count = 1;
    template <typename F> static void each(F &&f, ShapeTheme &p) {
        f("borderRadius", p.borderRadius);
    }
    template <typename F> static void each2(F &&f, const ShapeTheme &a, const ShapeTheme &b) {
        f("borderRadius", a.borderRadius, b.borderRadius);
    }
};

template <> struct PropsMembers<SliderProps> {
    static constexpr std::size_t count = 12;
    template <typename F> static void each(F &&f, SliderProps &p) {
        f("value", p.value), f("min", p.min), f("max", p.max), f("step", p.step), f("color", p.color), f("trackColor", p.trackColor), f("thumbSize", p.thumbSize), f("trackHeight", p.trackHeight), f("vertical", p.vertical), f("thumbColor", p.thumbColor), f("thumbBorderColor", p.thumbBorderColor), f("showThumb", p.showThumb);
    }
    template <typename F> static void each2(F &&f, const SliderProps &a, const SliderProps &b) {
        f("value", a.value, b.value), f("min", a.min, b.min), f("max", a.max, b.max), f("step", a.step, b.step), f("color", a.color, b.color), f("trackColor", a.trackColor, b.trackColor), f("thumbSize", a.thumbSize, b.thumbSize), f("trackHeight", a.trackHeight, b.trackHeight), f("vertical", a.vertical, b.vertical), f("thumbColor", a.thumbColor, b.thumbColor), f("thumbBorderColor", a.thumbBorderColor, b.thumbBorderColor), f("showThumb", a.showThumb, b.showThumb);
    }
};

template <> struct PropsMembers<SpinBoxProps> {
    static constexpr std::size_t count = 14;
    template <typename F> static void each(F &&f, SpinBoxProps &p) {
        f("value", p.value), f("min", p.min), f("max", p.max), f("step", p.step), f("arrowsWidth", p.arrowsWidth), f("arrowColor", p.arrowColor), f("arrowHoverColor", p.arrowHoverColor), f("placeholder", p.placeholder), f("fontSize", p.fontSize), f("textColor", p.textColor), f("placeholderColor", p.placeholderColor), f("cursorColor", p.cursorColor), f("focusedBorderColor", p.focusedBorderColor), f("readOnly", p.readOnly);
    }
    template <typename F> static void each2(F &&f, const SpinBoxProps &a, const SpinBoxProps &b) {
        f("value", a.value, b.value), f("min", a.min, b.min), f("max", a.max, b.max), f("step", a.step, b.step), f("arrowsWidth", a.arrowsWidth, b.arrowsWidth), f("arrowColor", a.arrowColor, b.arrowColor), f("arrowHoverColor", a.arrowHoverColor, b.arrowHoverColor), f("placeholder", a.placeholder, b.placeholder), f("fontSize", a.fontSize, b.fontSize), f("textColor", a.textColor, b.textColor), f("placeholderColor", a.placeholderColor, b.placeholderColor), f("cursorColor", a.cursorColor, b.cursorColor), f("focusedBorderColor", a.focusedBorderColor, b.focusedBorderColor), f("readOnly", a.readOnly, b.readOnly);
    }
};

template <> struct PropsMembers<SpinnerProps> {
    static constexpr std::size_t count = 5;
    template <typename F> static void each(F &&f, SpinnerProps &p) {
        f("color", p.color), f("trackColor", p.trackColor), f("size", p.size), f("strokeWidth", p.strokeWidth), f("arcLength", p.arcLength);
    }
    template <typename F> static void each2(F &&f, const SpinnerProps &a, const SpinnerProps &b) {
        f("color", a.color, b.color), f("trackColor", a.trackColor, b.trackColor), f("size", a.size, b.size), f("strokeWidth", a.strokeWidth, b.strokeWidth), f("arcLength", a.arcLength, b.arcLength);
    }
};

template <> struct PropsMembers<StackIndexProps> {
    static constexpr std::size_t count = 1;
    template <typename F> static void each(F &&f, StackIndexProps &p) {
        f("index", p.index);
    }
    template <typename F> static void each2(F &&f, const StackIndexProps &a, const StackIndexProps &b) {
        f("index", a.index, b.index);
    }
};

template <> struct PropsMembers<SwitchProps> {
    static constexpr std::size_t count = 6;
    template <typename F> static void each(F &&f, SwitchProps &p) {
        f("checked", p.checked), f("checkedColor", p.checkedColor), f("uncheckedColor", p.uncheckedColor), f("thumbColor", p.thumbColor), f("trackHeight", p.trackHeight), f("thumbSize", p.thumbSize);
    }
    template <typename F> static void each2(F &&f, const SwitchProps &a, const SwitchProps &b) {
        f("checked", a.checked, b.checked), f("checkedColor", a.checkedColor, b.checkedColor), f("uncheckedColor", a.uncheckedColor, b.uncheckedColor), f("thumbColor", a.thumbColor, b.thumbColor), f("trackHeight", a.trackHeight, b.trackHeight), f("thumbSize", a.thumbSize, b.thumbSize);
    }
};

template <> struct PropsMembers<TableProps> {
    static constexpr std::size_t count = 15;
    template <typename F> static void each(F &&f, TableProps &p) {
        f("columns", p.columns), f("headerColor", p.headerColor), f("headerTextColor", p.headerTextColor), f("stripeColor", p.stripeColor), f("rowTextColor", p.rowTextColor), f("borderColor", p.borderColor), f("sortArrowColor", p.sortArrowColor), f("headerHeight", p.headerHeight), f("rowHeight", p.rowHeight), f("fontSize", p.fontSize), f("fontFamily", p.fontFamily), f("borderWidth", p.borderWidth), f("showHeader", p.showHeader), f("striped", p.striped), f("showScrollbar", p.showScrollbar);
    }
    template <typename F> static void each2(F &&f, const TableProps &a, const TableProps &b) {
        f("columns", a.columns, b.columns), f("headerColor", a.headerColor, b.headerColor), f("headerTextColor", a.headerTextColor, b.headerTextColor), f("stripeColor", a.stripeColor, b.stripeColor), f("rowTextColor", a.rowTextColor, b.rowTextColor), f("borderColor", a.borderColor, b.borderColor), f("sortArrowColor", a.sortArrowColor, b.sortArrowColor), f("headerHeight", a.headerHeight, b.headerHeight), f("rowHeight", a.rowHeight, b.rowHeight), f("fontSize", a.fontSize, b.fontSize), f("fontFamily", a.fontFamily, b.fontFamily), f("borderWidth", a.borderWidth, b.borderWidth), f("showHeader", a.showHeader, b.showHeader), f("striped", a.striped, b.striped), f("showScrollbar", a.showScrollbar, b.showScrollbar);
    }
};

template <> struct PropsMembers<TabsProps> {
    static constexpr std::size_t count = 10;
    template <typename F> static void each(F &&f, TabsProps &p) {
        f("items", p.items), f("selectedIndex", p.selectedIndex), f("fontSize", p.fontSize), f("indicatorHeight", p.indicatorHeight), f("tabSpacing", p.tabSpacing), f("tabColor", p.tabColor), f("activeColor", p.activeColor), f("tabBackground", p.tabBackground), f("activeTabBackground", p.activeTabBackground), f("indicatorColor", p.indicatorColor);
    }
    template <typename F> static void each2(F &&f, const TabsProps &a, const TabsProps &b) {
        f("items", a.items, b.items), f("selectedIndex", a.selectedIndex, b.selectedIndex), f("fontSize", a.fontSize, b.fontSize), f("indicatorHeight", a.indicatorHeight, b.indicatorHeight), f("tabSpacing", a.tabSpacing, b.tabSpacing), f("tabColor", a.tabColor, b.tabColor), f("activeColor", a.activeColor, b.activeColor), f("tabBackground", a.tabBackground, b.tabBackground), f("activeTabBackground", a.activeTabBackground, b.activeTabBackground), f("indicatorColor", a.indicatorColor, b.indicatorColor);
    }
};

template <> struct PropsMembers<TextAreaProps> {
    static constexpr std::size_t count = 10;
    template <typename F> static void each(F &&f, TextAreaProps &p) {
        f("value", p.value), f("placeholder", p.placeholder), f("fontSize", p.fontSize), f("rows", p.rows), f("textColor", p.textColor), f("placeholderColor", p.placeholderColor), f("cursorColor", p.cursorColor), f("focusedBorderColor", p.focusedBorderColor), f("maxLength", p.maxLength), f("readOnly", p.readOnly);
    }
    template <typename F> static void each2(F &&f, const TextAreaProps &a, const TextAreaProps &b) {
        f("value", a.value, b.value), f("placeholder", a.placeholder, b.placeholder), f("fontSize", a.fontSize, b.fontSize), f("rows", a.rows, b.rows), f("textColor", a.textColor, b.textColor), f("placeholderColor", a.placeholderColor, b.placeholderColor), f("cursorColor", a.cursorColor, b.cursorColor), f("focusedBorderColor", a.focusedBorderColor, b.focusedBorderColor), f("maxLength", a.maxLength, b.maxLength), f("readOnly", a.readOnly, b.readOnly);
    }
};

template <> struct PropsMembers<TextContent> {
    static constexpr std::size_t count = 13;
    template <typename F> static void each(F &&f, TextContent &p) {
        f("text", p.text), f("fontSize", p.fontSize), f("fontFamily", p.fontFamily), f("fontWeight", p.fontWeight), f("fontStyle", p.fontStyle), f("textColor", p.textColor), f("textAlign", p.textAlign), f("wordWrap", p.wordWrap), f("maxLines", p.maxLines), f("ellipsis", p.ellipsis), f("lineHeight", p.lineHeight), f("verticalAlign", p.verticalAlign), f("selectable", p.selectable);
    }
    template <typename F> static void each2(F &&f, const TextContent &a, const TextContent &b) {
        f("text", a.text, b.text), f("fontSize", a.fontSize, b.fontSize), f("fontFamily", a.fontFamily, b.fontFamily), f("fontWeight", a.fontWeight, b.fontWeight), f("fontStyle", a.fontStyle, b.fontStyle), f("textColor", a.textColor, b.textColor), f("textAlign", a.textAlign, b.textAlign), f("wordWrap", a.wordWrap, b.wordWrap), f("maxLines", a.maxLines, b.maxLines), f("ellipsis", a.ellipsis, b.ellipsis), f("lineHeight", a.lineHeight, b.lineHeight), f("verticalAlign", a.verticalAlign, b.verticalAlign), f("selectable", a.selectable, b.selectable);
    }
};

template <> struct PropsMembers<TextEditorProps> {
    static constexpr std::size_t count = 15;
    template <typename F> static void each(F &&f, TextEditorProps &p) {
        f("content", p.content), f("value", p.value), f("placeholder", p.placeholder), f("placeholderFontSize", p.placeholderFontSize), f("placeholderColor", p.placeholderColor), f("cursorColor", p.cursorColor), f("selectionColor", p.selectionColor), f("selectionPadY", p.selectionPadY), f("focusedBorderColor", p.focusedBorderColor), f("maxLength", p.maxLength), f("readOnly", p.readOnly), f("lineHeight", p.lineHeight), f("textAlign", p.textAlign), f("linkColor", p.linkColor), f("highlightColor", p.highlightColor);
    }
    template <typename F> static void each2(F &&f, const TextEditorProps &a, const TextEditorProps &b) {
        f("content", a.content, b.content), f("value", a.value, b.value), f("placeholder", a.placeholder, b.placeholder), f("placeholderFontSize", a.placeholderFontSize, b.placeholderFontSize), f("placeholderColor", a.placeholderColor, b.placeholderColor), f("cursorColor", a.cursorColor, b.cursorColor), f("selectionColor", a.selectionColor, b.selectionColor), f("selectionPadY", a.selectionPadY, b.selectionPadY), f("focusedBorderColor", a.focusedBorderColor, b.focusedBorderColor), f("maxLength", a.maxLength, b.maxLength), f("readOnly", a.readOnly, b.readOnly), f("lineHeight", a.lineHeight, b.lineHeight), f("textAlign", a.textAlign, b.textAlign), f("linkColor", a.linkColor, b.linkColor), f("highlightColor", a.highlightColor, b.highlightColor);
    }
};

template <> struct PropsMembers<TextStyleToken> {
    static constexpr std::size_t count = 2;
    template <typename F> static void each(F &&f, TextStyleToken &p) {
        f("fontSize", p.fontSize), f("fontWeight", p.fontWeight);
    }
    template <typename F> static void each2(F &&f, const TextStyleToken &a, const TextStyleToken &b) {
        f("fontSize", a.fontSize, b.fontSize), f("fontWeight", a.fontWeight, b.fontWeight);
    }
};

template <> struct PropsMembers<TextTheme> {
    static constexpr std::size_t count = 3;
    template <typename F> static void each(F &&f, TextTheme &p) {
        f("heading", p.heading), f("body", p.body), f("caption", p.caption);
    }
    template <typename F> static void each2(F &&f, const TextTheme &a, const TextTheme &b) {
        f("heading", a.heading, b.heading), f("body", a.body, b.body), f("caption", a.caption, b.caption);
    }
};

template <> struct PropsMembers<ThemeData> {
    static constexpr std::size_t count = 4;
    template <typename F> static void each(F &&f, ThemeData &p) {
        f("colors", p.colors), f("text", p.text), f("shape", p.shape), f("isDark", p.isDark);
    }
    template <typename F> static void each2(F &&f, const ThemeData &a, const ThemeData &b) {
        f("colors", a.colors, b.colors), f("text", a.text, b.text), f("shape", a.shape, b.shape), f("isDark", a.isDark, b.isDark);
    }
};

template <> struct PropsMembers<TreeMenuProps> {
    static constexpr std::size_t count = 14;
    template <typename F> static void each(F &&f, TreeMenuProps &p) {
        f("nodes", p.nodes), f("rowHeight", p.rowHeight), f("indent", p.indent), f("showCheckbox", p.showCheckbox), f("showIcon", p.showIcon), f("textColor", p.textColor), f("iconColor", p.iconColor), f("checkboxColor", p.checkboxColor), f("hoverBackground", p.hoverBackground), f("arrowColor", p.arrowColor), f("expanded", p.expanded), f("expandedControlled", p.expandedControlled), f("checked", p.checked), f("checkedControlled", p.checkedControlled);
    }
    template <typename F> static void each2(F &&f, const TreeMenuProps &a, const TreeMenuProps &b) {
        f("nodes", a.nodes, b.nodes), f("rowHeight", a.rowHeight, b.rowHeight), f("indent", a.indent, b.indent), f("showCheckbox", a.showCheckbox, b.showCheckbox), f("showIcon", a.showIcon, b.showIcon), f("textColor", a.textColor, b.textColor), f("iconColor", a.iconColor, b.iconColor), f("checkboxColor", a.checkboxColor, b.checkboxColor), f("hoverBackground", a.hoverBackground, b.hoverBackground), f("arrowColor", a.arrowColor, b.arrowColor), f("expanded", a.expanded, b.expanded), f("expandedControlled", a.expandedControlled, b.expandedControlled), f("checked", a.checked, b.checked), f("checkedControlled", a.checkedControlled, b.checkedControlled);
    }
};

template <> struct PropsMembers<ViewProps> {
    static constexpr std::size_t count = 51;
    template <typename F> static void each(F &&f, ViewProps &p) {
        f("id", p.id), f("width", p.width), f("height", p.height), f("widthPct", p.widthPct), f("heightPct", p.heightPct), f("minWidth", p.minWidth), f("maxWidth", p.maxWidth), f("minHeight", p.minHeight), f("maxHeight", p.maxHeight), f("background", p.background), f("gradient", p.gradient), f("borderRadius", p.borderRadius), f("borderWidth", p.borderWidth), f("borderColor", p.borderColor), f("borderStyle", p.borderStyle), f("padding", p.padding), f("margin", p.margin), f("visible", p.visible), f("opacity", p.opacity), f("disabled", p.disabled), f("transitionDuration", p.transitionDuration), f("pointerEvents", p.pointerEvents), f("cursor", p.cursor), f("shadow", p.shadow), f("backdropBlur", p.backdropBlur), f("backdropRefraction", p.backdropRefraction), f("backdropSpecular", p.backdropSpecular), f("align", p.align), f("x", p.x), f("y", p.y), f("flexGrow", p.flexGrow), f("flexShrink", p.flexShrink), f("flexBasis", p.flexBasis), f("flexBasisAuto", p.flexBasisAuto), f("alignSelf", p.alignSelf), f("justifySelf", p.justifySelf), f("gridRow", p.gridRow), f("gridColumn", p.gridColumn), f("gridRowSpan", p.gridRowSpan), f("gridColumnSpan", p.gridColumnSpan), f("absolute", p.absolute), f("absTop", p.absTop), f("absLeft", p.absLeft), f("absRight", p.absRight), f("absBottom", p.absBottom), f("z", p.z), f("overflow", p.overflow), f("transform", p.transform), f("hover", p.hover), f("pressed", p.pressed), f("themeTokens", p.themeTokens);
    }
    template <typename F> static void each2(F &&f, const ViewProps &a, const ViewProps &b) {
        f("id", a.id, b.id), f("width", a.width, b.width), f("height", a.height, b.height), f("widthPct", a.widthPct, b.widthPct), f("heightPct", a.heightPct, b.heightPct), f("minWidth", a.minWidth, b.minWidth), f("maxWidth", a.maxWidth, b.maxWidth), f("minHeight", a.minHeight, b.minHeight), f("maxHeight", a.maxHeight, b.maxHeight), f("background", a.background, b.background), f("gradient", a.gradient, b.gradient), f("borderRadius", a.borderRadius, b.borderRadius), f("borderWidth", a.borderWidth, b.borderWidth), f("borderColor", a.borderColor, b.borderColor), f("borderStyle", a.borderStyle, b.borderStyle), f("padding", a.padding, b.padding), f("margin", a.margin, b.margin), f("visible", a.visible, b.visible), f("opacity", a.opacity, b.opacity), f("disabled", a.disabled, b.disabled), f("transitionDuration", a.transitionDuration, b.transitionDuration), f("pointerEvents", a.pointerEvents, b.pointerEvents), f("cursor", a.cursor, b.cursor), f("shadow", a.shadow, b.shadow), f("backdropBlur", a.backdropBlur, b.backdropBlur), f("backdropRefraction", a.backdropRefraction, b.backdropRefraction), f("backdropSpecular", a.backdropSpecular, b.backdropSpecular), f("align", a.align, b.align), f("x", a.x, b.x), f("y", a.y, b.y), f("flexGrow", a.flexGrow, b.flexGrow), f("flexShrink", a.flexShrink, b.flexShrink), f("flexBasis", a.flexBasis, b.flexBasis), f("flexBasisAuto", a.flexBasisAuto, b.flexBasisAuto), f("alignSelf", a.alignSelf, b.alignSelf), f("justifySelf", a.justifySelf, b.justifySelf), f("gridRow", a.gridRow, b.gridRow), f("gridColumn", a.gridColumn, b.gridColumn), f("gridRowSpan", a.gridRowSpan, b.gridRowSpan), f("gridColumnSpan", a.gridColumnSpan, b.gridColumnSpan), f("absolute", a.absolute, b.absolute), f("absTop", a.absTop, b.absTop), f("absLeft", a.absLeft, b.absLeft), f("absRight", a.absRight, b.absRight), f("absBottom", a.absBottom, b.absBottom), f("z", a.z, b.z), f("overflow", a.overflow, b.overflow), f("transform", a.transform, b.transform), f("hover", a.hover, b.hover), f("pressed", a.pressed, b.pressed), f("themeTokens", a.themeTokens, b.themeTokens);
    }
};

#endif // KWIK_CORE_PROPS_MEMBERS_GEN_H
