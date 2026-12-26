/** @brief Trend 扩展: 属性解析 / JS 工厂 / ElementSpec 自注册。 */
module;
#include "quickjs.h"

module kwik.ext.trend;

import kwik.bridge.element_parser;    // ElementParser::registerExtension / applyBindings
import kwik.bridge.element_spec;      // ElementSpec
import kwik.bridge.props_parser;      // PropsExtractor / parseViewProps
import kwik.bridge.bindings;          // makeElementHelper
import kwik.core.color_parser;        // parseColor（嵌套系列颜色本地解析）
import kwik.engine.js_value;          // JSValueRef
import kwik.element.typed_prop;       // TypedPropMap

import std;

// JS 值 → Color（与 Chart 扩展同语义：字符串走 parseColor；[r,g,b]/[r,g,b,a] 数组；
// 其余/非法值保持透明哨兵 → resolveThemeDefaults 自动调色板兜底）
static Color trendJsColor(const JSValueRef &v) {
    if (v.isString()) return parseColor(v.toString());
    if (v.isArray() && v.getArrayLength() >= 3) {
        std::uint8_t r = static_cast<std::uint8_t>(v.getArrayElement(0).toInt());
        std::uint8_t g = static_cast<std::uint8_t>(v.getArrayElement(1).toInt());
        std::uint8_t b = static_cast<std::uint8_t>(v.getArrayElement(2).toInt());
        std::uint8_t a = v.getArrayLength() >= 4 ? static_cast<std::uint8_t>(v.getArrayElement(3).toInt()) : 255;
        return {r, g, b, a};
    }
    return Color::transparent();
}

// 嵌套子对象字段守卫（同 Chart 扩展口径）：null/undefined/字符串（含 @token）
// 拒绝进入数值/布尔转换，非有限数值拒绝，防止 NaN 进入绘制/布局。
static bool nestedNum(const JSValueRef &obj, const char *k, float &v) {
    auto p = obj.getProperty(k);
    if (p.isNull() || p.isUndefined() || p.isString()) return false;
    const float f = p.toFloat();
    if (!std::isfinite(f)) return false;
    v = f;
    return true;
}

static bool nestedBool(const JSValueRef &obj, const char *k, bool &v) {
    auto p = obj.getProperty(k);
    if (p.isNull() || p.isUndefined() || p.isString()) return false;
    v = p.toBool();
    return true;
}

static void parseTrendSeries(PropsExtractor &ex, TrendProps &tp) {
    if (!ex.has("series")) return;
    auto arr = ex.raw().getProperty("series");
    if (!arr.isArray()) return;
    const int n = arr.getArrayLength();
    if (n <= 0) return;
    tp.series.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        auto s = arr.getArrayElement(i);
        TrendSeries ts;
        auto sv = s.getProperty("source");
        if (!sv.isNull() && !sv.isUndefined()) ts.source = sv.toString();
        auto lv = s.getProperty("label");
        if (!lv.isNull() && !lv.isUndefined()) ts.label = lv.toString();
        auto cv = s.getProperty("color");
        if (!cv.isNull() && !cv.isUndefined()) ts.color = trendJsColor(cv);
        auto av = s.getProperty("areaColor");
        if (!av.isNull() && !av.isUndefined()) ts.areaColor = trendJsColor(av);
        float lw = 0.0f;
        if (nestedNum(s, "lineWidth", lw)) {
            ts.lineWidth = lw > 0.0f ? std::clamp(lw, 0.5f, 8.0f) : 0.0f;
        }
        nestedBool(s, "showArea", ts.showArea);
        nestedBool(s, "visible", ts.visible);
        auto axv = s.getProperty("axis");
        if (axv.isString()) {
            ts.axis = (axv.toString() == "right") ? 1 : 0;
        } else if (!axv.isNull() && !axv.isUndefined()) {
            ts.axis = axv.toInt() != 0 ? 1 : 0;
        }
        tp.series.push_back(std::move(ts));
    }
}

static TrendProps parseTrendProps(PropsExtractor &ex) {
    TrendProps tp;
    ex.get("timeWindow", tp.timeWindow);
    ex.get("yMin", tp.yMin);
    ex.get("yMax", tp.yMax);
    ex.get("maxColumns", tp.maxColumns);
    ex.get("lineWidth", tp.lineWidth);
    ex.get("showArea", tp.showArea);
    ex.get("showGrid", tp.showGrid);
    ex.get("showLabels", tp.showLabels);
    ex.get("gridDivisions", tp.gridDivisions);
    ex.get("lineColor", tp.lineColor);
    ex.get("areaColor", tp.areaColor);
    ex.get("gridColor", tp.gridColor);
    ex.get("labelColor", tp.labelColor);
    ex.get("labelFontSize", tp.labelFontSize);
    ex.get("valueFormat", tp.valueFormat);
    // 多系列 / 图例 / 双轴（0.6.46）
    ex.get("showLegend", tp.showLegend);
    ex.get("legendPosition", tp.legendPosition);
    ex.get("y2Min", tp.y2Min);
    ex.get("y2Max", tp.y2Max);
    ex.get("rightValueFormat", tp.rightValueFormat);
    ex.get("timeMode", tp.timeMode);
    ex.get("smoothScroll", tp.smoothScroll);
    ex.get("showTooltip", tp.showTooltip);
    ex.get("enableZoomPan", tp.enableZoomPan);
    ex.get("followLatest", tp.followLatest);
    parseTrendSeries(ex, tp);

    tp.timeWindow = std::isfinite(tp.timeWindow) ? std::clamp(tp.timeWindow, 0.2f, 3600.0f) : 20.0f;
    tp.maxColumns = std::clamp(tp.maxColumns, 0, 2048);
    tp.lineWidth = (std::isfinite(tp.lineWidth) && tp.lineWidth > 0.0f)
                       ? std::clamp(tp.lineWidth, 0.5f, 8.0f)
                       : 1.5f;
    tp.gridDivisions = std::clamp(tp.gridDivisions, 1, 12);
    if (tp.legendPosition != "bottom") tp.legendPosition = "top";
    if (tp.timeMode != "clock") tp.timeMode = "relative";
    if (!std::isfinite(tp.labelFontSize) || tp.labelFontSize < 0.0f) tp.labelFontSize = 0.0f;
    else if (tp.labelFontSize > 0.0f) tp.labelFontSize = std::clamp(tp.labelFontSize, 8.0f, 24.0f);
    return tp;
}

static std::string trendSourceName(PropsExtractor &ex) {
    if (!ex.has("source")) return {};
    auto value = ex.raw().getProperty("source");
    return value.isString() ? value.toString() : std::string{};
}

static std::unique_ptr<View> createTrend(const JSValueRef &pv) {
    TypedPropMap meta;
    PropsExtractor ex(pv, &meta);
    auto v = std::make_unique<Trend>(parseViewProps(ex), parseTrendProps(ex));
    v->propMeta = std::move(meta);
    v->bindSource(trendSourceName(ex));
    applyBindings(v.get(), pv);
    return v;
}

static void reconcileTrend(View *view, PropsExtractor &ex) {
    auto *trend = static_cast<Trend *>(view);
    trend->applyTrendProps(parseTrendProps(ex));
    trend->bindSource(trendSourceName(ex));
    view->resolveThemeDefaults();
}

static JSValue js_trend(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1 && JS_IsObject(argv[0])) ? argv[0] : JS_UNDEFINED;
    JSValue children = (argc >= 2) ? argv[1] : JS_UNDEFINED;
    return makeElementHelper(ctx, "Trend", props, children);
}

void registerTrendElement() {
    ElementSpec spec;
    spec.typeName = "Trend";
    spec.creator = createTrend;
    spec.reconcileProps = reconcileTrend;
    spec.jsFactoryName = "Trend";
    spec.jsFactoryFn = js_trend;
    spec.jsFactoryArgc = 2;
    ElementParser::registerExtension(std::move(spec));
}
