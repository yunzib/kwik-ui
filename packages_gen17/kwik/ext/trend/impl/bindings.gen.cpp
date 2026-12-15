/** @brief Trend 扩展: 属性解析 / JS 工厂 / ElementSpec 自注册。 */
#include "quickjs.h"

#include "kwik/ext/trend/interface/trend.h"

#include "kwik/bridge/element_parser.h"
#include "kwik/bridge/element_spec.h"
#include "kwik/bridge/props_parser.h"
#include "kwik/bridge/bindings.h"
#include "kwik/engine/js_value.h"
#include "kwik/element/typed_prop.h"

#include "kwik/std_umbrella.h"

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

    tp.timeWindow = std::isfinite(tp.timeWindow) ? std::clamp(tp.timeWindow, 0.2f, 3600.0f) : 20.0f;
    tp.maxColumns = std::clamp(tp.maxColumns, 0, 2048);
    tp.lineWidth = (std::isfinite(tp.lineWidth) && tp.lineWidth > 0.0f)
                       ? std::clamp(tp.lineWidth, 0.5f, 8.0f)
                       : 1.5f;
    tp.gridDivisions = std::clamp(tp.gridDivisions, 1, 12);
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
