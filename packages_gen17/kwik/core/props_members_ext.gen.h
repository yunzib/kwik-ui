// ============================================================================
// kwik/core/props_members_ext.gen.h — 代码生成（scripts/kwik_props_codegen.py），禁手改
//
// cxx17 经典构建的反射替代表；cxx26 主线经 P2996 反射直接装配，不消费本头。
// 漂移门禁: python scripts/kwik_props_codegen.py --check
// 事实源: packages/element + packages/ext 的 *Props 结构体
// ============================================================================
#ifndef KWIK_CORE_PROPS_MEMBERS_EXT_GEN_H
#define KWIK_CORE_PROPS_MEMBERS_EXT_GEN_H

#include <cstddef>

// 结构体定义随各包接口头；本头只挂特化。未登记结构体走主模板
// （无 each）= cxx17 编译错（fail-loud）。
#include "kwik/element/expansion.h"
#include "kwik/ext/chart/interface/chart.h"
#include "kwik/ext/codeeditor/interface/codeeditor.h"
#include "kwik/ext/gauge/interface/gauge.h"
#include "kwik/ext/trend/interface/trend.h"
#include "kwik/ext/video/interface/video.h"

template <typename P> struct PropsMembers;

template <> struct PropsMembers<AxisProps> {
    static constexpr std::size_t count = 2;
    template <typename F> static void each(F &&f, AxisProps &p) {
        f("yMin", p.yMin), f("yMax", p.yMax);
    }
    template <typename F> static void each2(F &&f, const AxisProps &a, const AxisProps &b) {
        f("yMin", a.yMin, b.yMin), f("yMax", a.yMax, b.yMax);
    }
};

template <> struct PropsMembers<ChartProps> {
    static constexpr std::size_t count = 18;
    template <typename F> static void each(F &&f, ChartProps &p) {
        f("type", p.type), f("series", p.series), f("duration", p.duration), f("animateOnData", p.animateOnData), f("strokeWidth", p.strokeWidth), f("showGrid", p.showGrid), f("showLabels", p.showLabels), f("showLegend", p.showLegend), f("showTooltip", p.showTooltip), f("categories", p.categories), f("gridColor", p.gridColor), f("labelColor", p.labelColor), f("legendColor", p.legendColor), f("emptyColor", p.emptyColor), f("legendPosition", p.legendPosition), f("pie", p.pie), f("axis", p.axis), f("style", p.style);
    }
    template <typename F> static void each2(F &&f, const ChartProps &a, const ChartProps &b) {
        f("type", a.type, b.type), f("series", a.series, b.series), f("duration", a.duration, b.duration), f("animateOnData", a.animateOnData, b.animateOnData), f("strokeWidth", a.strokeWidth, b.strokeWidth), f("showGrid", a.showGrid, b.showGrid), f("showLabels", a.showLabels, b.showLabels), f("showLegend", a.showLegend, b.showLegend), f("showTooltip", a.showTooltip, b.showTooltip), f("categories", a.categories, b.categories), f("gridColor", a.gridColor, b.gridColor), f("labelColor", a.labelColor, b.labelColor), f("legendColor", a.legendColor, b.legendColor), f("emptyColor", a.emptyColor, b.emptyColor), f("legendPosition", a.legendPosition, b.legendPosition), f("pie", a.pie, b.pie), f("axis", a.axis, b.axis), f("style", a.style, b.style);
    }
};

template <> struct PropsMembers<CodeEditorProps> {
    static constexpr std::size_t count = 17;
    template <typename F> static void each(F &&f, CodeEditorProps &p) {
        f("value", p.value), f("language", p.language), f("placeholder", p.placeholder), f("fontSize", p.fontSize), f("tabSize", p.tabSize), f("readOnly", p.readOnly), f("showLineNumbers", p.showLineNumbers), f("textColor", p.textColor), f("placeholderColor", p.placeholderColor), f("lineNumberColor", p.lineNumberColor), f("activeLineColor", p.activeLineColor), f("cursorColor", p.cursorColor), f("focusedBorderColor", p.focusedBorderColor), f("keywordColor", p.keywordColor), f("stringColor", p.stringColor), f("numberColor", p.numberColor), f("commentColor", p.commentColor);
    }
    template <typename F> static void each2(F &&f, const CodeEditorProps &a, const CodeEditorProps &b) {
        f("value", a.value, b.value), f("language", a.language, b.language), f("placeholder", a.placeholder, b.placeholder), f("fontSize", a.fontSize, b.fontSize), f("tabSize", a.tabSize, b.tabSize), f("readOnly", a.readOnly, b.readOnly), f("showLineNumbers", a.showLineNumbers, b.showLineNumbers), f("textColor", a.textColor, b.textColor), f("placeholderColor", a.placeholderColor, b.placeholderColor), f("lineNumberColor", a.lineNumberColor, b.lineNumberColor), f("activeLineColor", a.activeLineColor, b.activeLineColor), f("cursorColor", a.cursorColor, b.cursorColor), f("focusedBorderColor", a.focusedBorderColor, b.focusedBorderColor), f("keywordColor", a.keywordColor, b.keywordColor), f("stringColor", a.stringColor, b.stringColor), f("numberColor", a.numberColor, b.numberColor), f("commentColor", a.commentColor, b.commentColor);
    }
};

template <> struct PropsMembers<ExpansionProps> {
    static constexpr std::size_t count = 7;
    template <typename F> static void each(F &&f, ExpansionProps &p) {
        f("controlled", p.controlled), f("open", p.open), f("defaultOpen", p.defaultOpen), f("headerHeight", p.headerHeight), f("headerBackground", p.headerBackground), f("hoverBackground", p.hoverBackground), f("bodyGap", p.bodyGap);
    }
    template <typename F> static void each2(F &&f, const ExpansionProps &a, const ExpansionProps &b) {
        f("controlled", a.controlled, b.controlled), f("open", a.open, b.open), f("defaultOpen", a.defaultOpen, b.defaultOpen), f("headerHeight", a.headerHeight, b.headerHeight), f("headerBackground", a.headerBackground, b.headerBackground), f("hoverBackground", a.hoverBackground, b.hoverBackground), f("bodyGap", a.bodyGap, b.bodyGap);
    }
};

template <> struct PropsMembers<GaugeProps> {
    static constexpr std::size_t count = 43;
    template <typename F> static void each(F &&f, GaugeProps &p) {
        f("value", p.value), f("min", p.min), f("max", p.max), f("startAngle", p.startAngle), f("sweep", p.sweep), f("trackRatio", p.trackRatio), f("innerRatio", p.innerRatio), f("outerRatio", p.outerRatio), f("ticks", p.ticks), f("labelEvery", p.labelEvery), f("minorTicks", p.minorTicks), f("tickInnerOffset", p.tickInnerOffset), f("tickLength", p.tickLength), f("tickLabelOffset", p.tickLabelOffset), f("tickFontSize", p.tickFontSize), f("labelDecimals", p.labelDecimals), f("trackColor", p.trackColor), f("tickColor", p.tickColor), f("labelColor", p.labelColor), f("indicatorColor", p.indicatorColor), f("indicatorColor2", p.indicatorColor2), f("pointer", p.pointer), f("needleStyle", p.needleStyle), f("needleColor", p.needleColor), f("hubColor", p.hubColor), f("hubRadius", p.hubRadius), f("needleWidth", p.needleWidth), f("needleTailRatio", p.needleTailRatio), f("needleBaseRatio", p.needleBaseRatio), f("needleShadow", p.needleShadow), f("detail", p.detail), f("detailUnit", p.detailUnit), f("detailFontSize", p.detailFontSize), f("detailDecimals", p.detailDecimals), f("detailColor", p.detailColor), f("detailOffsetY", p.detailOffsetY), f("title", p.title), f("titleFontSize", p.titleFontSize), f("titleColor", p.titleColor), f("segments", p.segments), f("bevel", p.bevel), f("animate", p.animate), f("damping", p.damping);
    }
    template <typename F> static void each2(F &&f, const GaugeProps &a, const GaugeProps &b) {
        f("value", a.value, b.value), f("min", a.min, b.min), f("max", a.max, b.max), f("startAngle", a.startAngle, b.startAngle), f("sweep", a.sweep, b.sweep), f("trackRatio", a.trackRatio, b.trackRatio), f("innerRatio", a.innerRatio, b.innerRatio), f("outerRatio", a.outerRatio, b.outerRatio), f("ticks", a.ticks, b.ticks), f("labelEvery", a.labelEvery, b.labelEvery), f("minorTicks", a.minorTicks, b.minorTicks), f("tickInnerOffset", a.tickInnerOffset, b.tickInnerOffset), f("tickLength", a.tickLength, b.tickLength), f("tickLabelOffset", a.tickLabelOffset, b.tickLabelOffset), f("tickFontSize", a.tickFontSize, b.tickFontSize), f("labelDecimals", a.labelDecimals, b.labelDecimals), f("trackColor", a.trackColor, b.trackColor), f("tickColor", a.tickColor, b.tickColor), f("labelColor", a.labelColor, b.labelColor), f("indicatorColor", a.indicatorColor, b.indicatorColor), f("indicatorColor2", a.indicatorColor2, b.indicatorColor2), f("pointer", a.pointer, b.pointer), f("needleStyle", a.needleStyle, b.needleStyle), f("needleColor", a.needleColor, b.needleColor), f("hubColor", a.hubColor, b.hubColor), f("hubRadius", a.hubRadius, b.hubRadius), f("needleWidth", a.needleWidth, b.needleWidth), f("needleTailRatio", a.needleTailRatio, b.needleTailRatio), f("needleBaseRatio", a.needleBaseRatio, b.needleBaseRatio), f("needleShadow", a.needleShadow, b.needleShadow), f("detail", a.detail, b.detail), f("detailUnit", a.detailUnit, b.detailUnit), f("detailFontSize", a.detailFontSize, b.detailFontSize), f("detailDecimals", a.detailDecimals, b.detailDecimals), f("detailColor", a.detailColor, b.detailColor), f("detailOffsetY", a.detailOffsetY, b.detailOffsetY), f("title", a.title, b.title), f("titleFontSize", a.titleFontSize, b.titleFontSize), f("titleColor", a.titleColor, b.titleColor), f("segments", a.segments, b.segments), f("bevel", a.bevel, b.bevel), f("animate", a.animate, b.animate), f("damping", a.damping, b.damping);
    }
};

template <> struct PropsMembers<PieProps> {
    static constexpr std::size_t count = 3;
    template <typename F> static void each(F &&f, PieProps &p) {
        f("innerRatio", p.innerRatio), f("labelRadiusRatio", p.labelRadiusRatio), f("startAngle", p.startAngle);
    }
    template <typename F> static void each2(F &&f, const PieProps &a, const PieProps &b) {
        f("innerRatio", a.innerRatio, b.innerRatio), f("labelRadiusRatio", a.labelRadiusRatio, b.labelRadiusRatio), f("startAngle", a.startAngle, b.startAngle);
    }
};

template <> struct PropsMembers<TrendProps> {
    static constexpr std::size_t count = 26;
    template <typename F> static void each(F &&f, TrendProps &p) {
        f("timeWindow", p.timeWindow), f("yMin", p.yMin), f("yMax", p.yMax), f("maxColumns", p.maxColumns), f("lineWidth", p.lineWidth), f("showArea", p.showArea), f("showGrid", p.showGrid), f("showLabels", p.showLabels), f("gridDivisions", p.gridDivisions), f("lineColor", p.lineColor), f("areaColor", p.areaColor), f("gridColor", p.gridColor), f("labelColor", p.labelColor), f("labelFontSize", p.labelFontSize), f("valueFormat", p.valueFormat), f("series", p.series), f("showLegend", p.showLegend), f("legendPosition", p.legendPosition), f("y2Min", p.y2Min), f("y2Max", p.y2Max), f("rightValueFormat", p.rightValueFormat), f("timeMode", p.timeMode), f("smoothScroll", p.smoothScroll), f("showTooltip", p.showTooltip), f("enableZoomPan", p.enableZoomPan), f("followLatest", p.followLatest);
    }
    template <typename F> static void each2(F &&f, const TrendProps &a, const TrendProps &b) {
        f("timeWindow", a.timeWindow, b.timeWindow), f("yMin", a.yMin, b.yMin), f("yMax", a.yMax, b.yMax), f("maxColumns", a.maxColumns, b.maxColumns), f("lineWidth", a.lineWidth, b.lineWidth), f("showArea", a.showArea, b.showArea), f("showGrid", a.showGrid, b.showGrid), f("showLabels", a.showLabels, b.showLabels), f("gridDivisions", a.gridDivisions, b.gridDivisions), f("lineColor", a.lineColor, b.lineColor), f("areaColor", a.areaColor, b.areaColor), f("gridColor", a.gridColor, b.gridColor), f("labelColor", a.labelColor, b.labelColor), f("labelFontSize", a.labelFontSize, b.labelFontSize), f("valueFormat", a.valueFormat, b.valueFormat), f("series", a.series, b.series), f("showLegend", a.showLegend, b.showLegend), f("legendPosition", a.legendPosition, b.legendPosition), f("y2Min", a.y2Min, b.y2Min), f("y2Max", a.y2Max, b.y2Max), f("rightValueFormat", a.rightValueFormat, b.rightValueFormat), f("timeMode", a.timeMode, b.timeMode), f("smoothScroll", a.smoothScroll, b.smoothScroll), f("showTooltip", a.showTooltip, b.showTooltip), f("enableZoomPan", a.enableZoomPan, b.enableZoomPan), f("followLatest", a.followLatest, b.followLatest);
    }
};

template <> struct PropsMembers<VideoProps> {
    static constexpr std::size_t count = 5;
    template <typename F> static void each(F &&f, VideoProps &p) {
        f("src", p.src), f("autoplay", p.autoplay), f("loop", p.loop), f("muted", p.muted), f("fit", p.fit);
    }
    template <typename F> static void each2(F &&f, const VideoProps &a, const VideoProps &b) {
        f("src", a.src, b.src), f("autoplay", a.autoplay, b.autoplay), f("loop", a.loop, b.loop), f("muted", a.muted, b.muted), f("fit", a.fit, b.fit);
    }
};

#endif // KWIK_CORE_PROPS_MEMBERS_EXT_GEN_H
