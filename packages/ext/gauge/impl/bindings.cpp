/** @brief Gauge 扩展: 属性解析 / JS 工厂 / ElementSpec 自注册。 */
module;
#include "quickjs.h"

module kwik.ext.gauge;

import kwik.bridge.element_parser;    // ElementParser::registerExtension / applyBindings
import kwik.bridge.element_spec;      // ElementSpec
import kwik.bridge.props_parser;      // PropsExtractor / parseViewProps
import kwik.bridge.bindings;          // makeElementHelper
import kwik.core.color_parser;        // parseColor（本地颜色转换，jsColor 未导出）
import kwik.engine.js_value;          // JSValueRef
import kwik.element.typed_prop;       // TypedPropMap

import std;

// ═══════════════════════════════════════════════════════════
// JS 值 → Color（等价 props_parser 的 jsColor 语义：
// 字符串走 parseColor；[r,g,b] / [r,g,b,a] 数组按通道取值，缺省 alpha=255）
// ═══════════════════════════════════════════════════════════
static Color jsColor(const JSValueRef &v) {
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

// ═══════════════════════════════════════════════════════════
// 嵌套值守卫（segments 数组元素）— 与核心 PropsExtractor::get 同口径：
// 字符串值一律不进数值转换（含 "@token"），非有限数值拒绝（防 NaN 入值域）
// ═══════════════════════════════════════════════════════════
static bool nestedNum(const JSValueRef &obj, const char *k, float &v) {
	auto p = obj.getProperty(k);
	if (p.isNull() || p.isUndefined() || p.isString()) return false;
	const float f = p.toFloat();
	if (!std::isfinite(f)) return false;
	v = f;
	return true;
}

// ═══════════════════════════════════════════════════════════
// 属性解析 — 扁平字段走 PropsExtractor::get（顶层 @token 由核心
// extractThemeTokens 自动登记）；segments 数组就地解析
// ═══════════════════════════════════════════════════════════
static GaugeProps parseGaugeProps(PropsExtractor &ex) {
	GaugeProps g;

	// ── 量程 / 几何 ──
	ex.get("value", g.value);
	ex.get("min", g.min);
	ex.get("max", g.max);
	ex.get("startAngle", g.startAngle);
	ex.get("sweep", g.sweep);
	ex.get("trackRatio", g.trackRatio);
	ex.get("innerRatio", g.innerRatio);
	ex.get("outerRatio", g.outerRatio);

	// ── 刻度 ──
	ex.get("ticks", g.ticks);
	ex.get("labelEvery", g.labelEvery);
	ex.get("minorTicks", g.minorTicks);
	ex.get("tickInnerOffset", g.tickInnerOffset);
	ex.get("tickLength", g.tickLength);
	ex.get("tickLabelOffset", g.tickLabelOffset);
	ex.get("tickFontSize", g.tickFontSize);
	ex.get("labelDecimals", g.labelDecimals);

	// ── 配色（@token 由核心 extractThemeTokens 登记，resolveThemeDefaults 解析）──
	ex.get("trackColor", g.trackColor);
	ex.get("tickColor", g.tickColor);
	ex.get("labelColor", g.labelColor);
	ex.get("indicatorColor", g.indicatorColor);
	ex.get("indicatorColor2", g.indicatorColor2);

	// ── 指针 ──
	ex.get("pointer", g.pointer);
	ex.get("needleStyle", g.needleStyle);
	ex.get("needleColor", g.needleColor);
	ex.get("hubColor", g.hubColor);
	ex.get("hubRadius", g.hubRadius);
	ex.get("needleWidth", g.needleWidth);
	ex.get("needleTailRatio", g.needleTailRatio);
	ex.get("needleBaseRatio", g.needleBaseRatio);
	ex.get("needleShadow", g.needleShadow);

	// ── 读数 / 标题 ──
	ex.get("detail", g.detail);
	ex.get("detailUnit", g.detailUnit);
	ex.get("detailFontSize", g.detailFontSize);
	ex.get("detailDecimals", g.detailDecimals);
	ex.get("detailColor", g.detailColor);
	ex.get("detailOffsetY", g.detailOffsetY);
	ex.get("title", g.title);
	ex.get("titleFontSize", g.titleFontSize);
	ex.get("titleColor", g.titleColor);

	// ── 质感 / 动画 ──
	ex.get("bevel", g.bevel);
	ex.get("animate", g.animate);
	ex.get("damping", g.damping);

	// ── segments — 阈值分段数组 [{value, color}] ──
	if (ex.has("segments")) {
		auto arr = ex.raw().getProperty("segments");
		if (arr.isArray()) {
			for (int i = 0; i < arr.getArrayLength(); ++i) {
				auto s = arr.getArrayElement(i);
				GaugeSegment seg;
				nestedNum(s, "value", seg.value);    // 字符串/NaN 拒绝 → 保持 0，防污染值域
				auto cv = s.getProperty("color");
				if (!cv.isNull() && !cv.isUndefined()) seg.color = jsColor(cv);
				g.segments.push_back(std::move(seg));
			}
		}
	}

	// ── 合法性归一（防穿模/除零/抖爆）──
	if (!(g.max > g.min)) g.max = g.min + 1.0f;
	g.startAngle = std::isfinite(g.startAngle) ? g.startAngle : 135.0f;
	g.sweep = std::clamp(std::isfinite(g.sweep) ? g.sweep : 270.0f, -360.0f, 360.0f);
	g.trackRatio = std::clamp(g.trackRatio, 0.02f, 0.85f);
	g.innerRatio = std::clamp(g.innerRatio, 0.02f, 1.0f);
	g.outerRatio = std::clamp(g.outerRatio, 0.35f, 1.0f);
	g.ticks = std::clamp(g.ticks, 0, 60);
	g.minorTicks = std::clamp(g.minorTicks, 0, 10);
	g.labelEvery = std::clamp(g.labelEvery, 0, 60);
	g.labelDecimals = std::clamp(g.labelDecimals, -1, 4);
	g.detailDecimals = std::clamp(g.detailDecimals, -1, 4);
	g.damping = std::clamp(g.damping, 0.02f, 1.0f);
	return g;
}

// ═══════════════════════════════════════════════════════════
// 创建器 — parseViewProps + parseGaugeProps + applyBindings
// ═══════════════════════════════════════════════════════════
static std::unique_ptr<View> createGauge(const JSValueRef &pv) {
	TypedPropMap meta;
	PropsExtractor ex(pv, &meta);
	auto v = std::make_unique<Gauge>(parseViewProps(ex), parseGaugeProps(ex));
	v->propMeta = std::move(meta);
	applyBindings(v.get(), pv);    // State 双向绑定（value 的 ref 增量链路）
	return v;
}

// ═══════════════════════════════════════════════════════════
// reconcile 钩子 — 核心 resolveThemeDefaults 在钩子之前执行（此时新属性
// 尚未落地），故 applyGaugeProps 后须自行补一次主题解析（幂等）
// ═══════════════════════════════════════════════════════════
static void reconcileGauge(View *view, PropsExtractor &ex) {
	auto *g = static_cast<Gauge *>(view);
	g->applyGaugeProps(parseGaugeProps(ex));
	g->resolveThemeDefaults();
}

// ═══════════════════════════════════════════════════════════
// JS 工厂: Gauge({...}) → { type, props, children }
// ═══════════════════════════════════════════════════════════
static JSValue js_gauge(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
	JSValue props = (argc >= 1 && JS_IsObject(argv[0])) ? argv[0] : JS_UNDEFINED;
	JSValue children = (argc >= 2) ? argv[1] : JS_UNDEFINED;
	return makeElementHelper(ctx, "Gauge", props, children);
}

// ═══════════════════════════════════════════════════════════
// 自注册 — ElementSpec 四接入面（事件走空 = 回退通用 attachJsHandlers）
// ═══════════════════════════════════════════════════════════
void registerGaugeElement() {
	ElementSpec spec;
	spec.typeName = "Gauge";
	spec.creator = createGauge;
	spec.reconcileProps = reconcileGauge;
	spec.jsFactoryName = "Gauge";
	spec.jsFactoryFn = js_gauge;
	spec.jsFactoryArgc = 2;
	ElementParser::registerExtension(std::move(spec));
}
