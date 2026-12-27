/** @brief Chart 扩展: 属性解析 / JS 工厂 / ElementSpec 自注册。 */
module;
#include "quickjs.h"

module kwik.ext.chart;

import kwik.bridge.element_parser;    // ElementParser::registerExtension / applyBindings
import kwik.bridge.element_spec;      // ElementSpec
import kwik.bridge.props_parser;      // PropsExtractor / parseViewProps
import kwik.bridge.event_adapter;     // attachJsHandlers — 通用 JS 事件接线
import kwik.bridge.bindings;          // makeElementHelper
import kwik.core.color_parser;        // parseColor（本地颜色转换，jsColor 未导出）
import kwik.core.log;                 // Log — 点位回调异常上报
import kwik.engine.js_value;          // JSValueRef
import kwik.element.typed_prop;       // TypedPropMap
import kwik.core.data_source;         // SourceRegistry / SeriesSource / ValueSource
import kwik.bridge.binding_registry;  // getRegisteredSourceRegistry

import std;

// ═══════════════════════════════════════════════════════════
// JS 值 → Color（等价 props_parser 的 jsColor 语义：
// 字符串走 parseColor；[r,g,b] / [r,g,b,a] 数组按通道取值，缺省 alpha=255）
// 说明：jsColor 模板特化未从 kwik.bridge.props_parser 导出，
// 扩展侧自备同名语义的本地辅助（扩展自有解析的常规做法）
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
// 嵌套子对象字段守卫 — 与核心 PropsExtractor::get 的 @token 拦截 +
// 非有限数值拒绝同口径（props_parser.cppm get<T>）。子对象解析不走
// PropsExtractor（核心不感知扩展子结构），本地复刻其防御语义：
//   - 字符串值一律不进数值/颜色转换（"14" / "@caption" 都拒绝）：
//     数值字段无 token 语义（resolveToken 只出 Color），字符串保持字段
//     默认值（哨兵 → resolveThemeDefaults 走 caption 等主题兜底）；
//   - 非有限数值（NaN/±Inf）拒绝：JS 侧 0/0、动画残留等注入源，
//     拒绝后走字段默认值，防 NaN 沿 measure/layout 传播（std::clamp 直通）。
// ═══════════════════════════════════════════════════════════
static bool nestedNum(const JSValueRef &obj, const char *k, float &v) {
	auto p = obj.getProperty(k);
	if (p.isNull() || p.isUndefined() || p.isString()) return false;    // 字符串拒绝（含 @token）
	float f = p.toFloat();
	if (!std::isfinite(f)) return false;
	v = f;
	return true;
}
static bool nestedInt(const JSValueRef &obj, const char *k, int &v) {
	auto p = obj.getProperty(k);
	if (p.isNull() || p.isUndefined() || p.isString()) return false;
	v = p.toInt();
	return true;
}
static bool nestedBool(const JSValueRef &obj, const char *k, bool &v) {
	auto p = obj.getProperty(k);
	if (p.isNull() || p.isUndefined() || p.isString()) return false;
	v = p.toBool();
	return true;
}

// ═══════════════════════════════════════════════════════════
// 属性解析（自内置 props_parser.cpp parseChartProps 迁移 + style 子对象），
// 声明式扩展自有解析：新增字段只改本文件，不动核心桥接层
// ═══════════════════════════════════════════════════════════
static ChartProps parseChartProps(PropsExtractor &ex) {
	ChartProps result;
	ex.get("type", result.type);
	ex.get("duration", result.duration);
	ex.get("strokeWidth", result.strokeWidth);
	ex.get("showGrid", result.showGrid);
	ex.get("showLabels", result.showLabels);
	ex.get("showLegend", result.showLegend);
	ex.get("showTooltip", result.showTooltip);    // 悬停 tooltip 浮层开关（默认 true）
	ex.get("animateOnData", result.animateOnData);    // 数据更新语义 true=morph / false=立即落位
	ex.get("legendPosition", result.legendPosition);    // 图例位置 top（默认）/bottom
	ex.get("gridColor", result.gridColor);
	ex.get("labelColor", result.labelColor);
	ex.get("legendColor", result.legendColor);
	ex.get("emptyColor", result.emptyColor);

	// ── categories — 字符串数组 ──
	if (ex.has("categories")) {
		auto arr = ex.raw().getProperty("categories");
		if (arr.isArray()) {
			for (int i = 0; i < arr.getArrayLength(); ++i)
				result.categories.push_back(arr.getArrayElement(i).toString());
		}
	}

	// ── series — 嵌套对象数组 [{label, data, color, visible}] ──
	if (ex.has("series")) {
		auto arr = ex.raw().getProperty("series");
		if (arr.isArray()) {
			for (int i = 0; i < arr.getArrayLength(); ++i) {
				auto s = arr.getArrayElement(i);
				ChartSeries cs;
				auto lv = s.getProperty("label");
				if (!lv.isNull() && !lv.isUndefined()) cs.label = lv.toString();
				auto cv = s.getProperty("color");
				if (!cv.isNull() && !cv.isUndefined()) cs.color = jsColor(cv);
				// visible 缺省保护：结构默认 true（绘制全链按其过滤）；
				// 无守卫时 undefined → toBool=false 会把未声明的系列全部打灭
				auto vv = s.getProperty("visible");
				if (!vv.isNull() && !vv.isUndefined()) cs.visible = vv.toBool();
				auto dv = s.getProperty("data");
				if (dv.isArray()) {
					for (int j = 0; j < dv.getArrayLength(); ++j) cs.data.push_back(dv.getArrayElement(j).toFloat());
				}
				result.series.push_back(std::move(cs));
			}
		}
	}

	// ── gauge 子对象已迁出：仪表盘用独立扩展元素 Gauge({...})（kwik.ext.gauge）──

	// ── pie — 饼图/环形图子对象（新增能力；子结构模式，其他类型忽略）──
	if (ex.has("pie")) {
		auto pv2 = ex.raw().getProperty("pie");
		if (pv2.isObject()) {
			auto &p = result.pie;
			nestedNum(pv2, "innerRatio", p.innerRatio);                // donut 内半径比例（0=实心）
			nestedNum(pv2, "labelRadiusRatio", p.labelRadiusRatio);    // 百分比标签半径
			nestedNum(pv2, "startAngle", p.startAngle);                // 起始角（度，-90=12 点）
		}
	}

	// ── axis — 轴值域覆写子对象 {yMin, yMax}（line/bar 生效；NaN=自动值域）──
	// nestedNum 拒非有限值 → 未传/传入 NaN 保持字段默认 NaN = 自动值域哨兵；
	// 空数据 + 双侧显式 → 立空坐标系（实时曲线数据未到先画网格/刻度）
	if (ex.has("axis")) {
		auto av = ex.raw().getProperty("axis");
		if (av.isObject()) {
			auto &ax = result.axis;
			nestedNum(av, "yMin", ax.yMin);    // NaN=自动（值域扫描 + nice-number 扩边）
			nestedNum(av, "yMax", ax.yMax);
		}
	}

	// ── style — 集中样式子对象（新增能力；全部字段缺省 = 原硬编码值）──
	// 字段读取走嵌套守卫：字符串值不进数值转换（字号等无 token 语义，保持
	// 默认哨兵 → resolveThemeDefaults 走 caption 兜底）
	if (ex.has("style")) {
		auto sv = ex.raw().getProperty("style");
		if (sv.isObject()) {
			auto &st = result.style;
			// 颜色
			auto pal = sv.getProperty("palette");         // 系列调色板（字符串/数组颜色均可）
			if (pal.isArray()) {
				st.palette.clear();
				for (int i = 0; i < pal.getArrayLength(); ++i) {
					auto c = pal.getArrayElement(i);
					if (!c.isNull() && !c.isUndefined()) st.palette.push_back(jsColor(c));
				}
			}
			// 字号
			nestedNum(sv, "pieLabelFontSize", st.pieLabelFontSize);
			nestedNum(sv, "axisTickFontSize", st.axisTickFontSize);
			nestedNum(sv, "categoryFontSize", st.categoryFontSize);
			nestedNum(sv, "legendFontSize", st.legendFontSize);
			// 布局
			nestedNum(sv, "legendBandHeight", st.legendBandHeight);
			nestedNum(sv, "xAxisBandHeight", st.xAxisBandHeight);
			nestedNum(sv, "plotPadding", st.plotPadding);
			nestedNum(sv, "pieRadiusInset", st.pieRadiusInset);
			nestedInt(sv, "gridDivisions", st.gridDivisions);
			// 柱 / 数据点几何
			nestedNum(sv, "barCornerRadius", st.barCornerRadius);
			nestedNum(sv, "barWidthRatio", st.barWidthRatio);
			nestedNum(sv, "dotDiameter", st.dotDiameter);
			// 数值格式化 / 折线形态（新增）
			auto vf = sv.getProperty("valueFormat");
			if (vf.isString()) st.valueFormat = vf.toString();
			nestedNum(sv, "lineAreaOpacity", st.lineAreaOpacity);    // 折线面积填充透明度
			nestedBool(sv, "lineCurve", st.lineCurve);               // 折线平滑开关
		}
	}
	return result;
}

// ═══════════════════════════════════════════════════════════
// 事件接线 — 通用 attachJsHandlers（onClick/onHoverEnter 等照常可用）
//            + Chart 专属 onPointHover/onPointClick（点位命中负载）
//
// attachHandlers 非 null 时核心不再调内置 attachJsHandlers（覆盖式替换），
// 故先显式补调通用接线，再注扩展专属回调。回调持有与 event_adapter 同款
// shared_ptr<JSValueRef> RAII 语义；Chart* 与 std::function 同生共死。
// 负载形状: { seriesIndex, pointIndex, value, label, category }，离开= null。
// ═══════════════════════════════════════════════════════════
static std::shared_ptr<JSValueRef> dupFn(const JSValueRef &props, const char *name) {
	if (!props.hasProperty(name)) return nullptr;
	auto raw = props.getProperty(name);
	if (!JS_IsFunction(props.context(), raw.raw())) return nullptr;
	return std::make_shared<JSValueRef>(props.context(), JS_DupValue(props.context(), raw.raw()));
}

/** @brief 点位负载 → JS（nullopt → JS null；返回的 JSValueRef 接管引用） */
static JSValueRef makePointEvent(JSContext *ctx, const std::optional<ChartPointEvent> &e) {
	if (!e) return JSValueRef(ctx, JS_NULL);
	JSValue obj = JS_NewObject(ctx);
	JS_SetPropertyStr(ctx, obj, "seriesIndex", JS_NewInt32(ctx, e->seriesIndex));
	JS_SetPropertyStr(ctx, obj, "pointIndex", JS_NewInt32(ctx, e->pointIndex));
	JS_SetPropertyStr(ctx, obj, "value", JS_NewFloat64(ctx, static_cast<double>(e->value)));
	JS_SetPropertyStr(ctx, obj, "label", JS_NewString(ctx, e->label.c_str()));
	JS_SetPropertyStr(ctx, obj, "category", JS_NewString(ctx, e->category.c_str()));
	return JSValueRef(ctx, obj);
}

static void chartAttachHandlers(View &view, const JSValueRef &props) {
	// 通用回调照常绑定（onClick/onHoverEnter/onPan 族/生命周期等）
	attachJsHandlers(view, props);

	auto *chart = dynamic_cast<Chart *>(&view);
	if (!chart) return;
	// 覆盖式重绑：旧点位回调随 props 移除而清空（防旧 JSValue 残留）
	chart->onPointHover = nullptr;
	chart->onPointClick = nullptr;
	if (!props.isObject()) return;
	JSContext *ctx = props.context();
	if (!ctx) return;

	auto bindPoint = [&](const char *name,
	                     std::function<void(const std::optional<ChartPointEvent> &)> &slot) {
		if (auto h = dupFn(props, name)) {
			slot = [ctx, h, name](const std::optional<ChartPointEvent> &e) {
				JSValueRef arg = makePointEvent(ctx, e);    // 接管负载引用
				JSValue raw = arg.raw();
				JSValue ret = JS_Call(ctx, h->raw(), JS_UNDEFINED, 1, &raw);
				if (JS_IsException(ret)) {
					js_log_pending_exception(ctx, name);
				}
				JS_FreeValue(ctx, ret);
			};
		}
	};
	bindPoint("onPointHover", chart->onPointHover);
	bindPoint("onPointClick", chart->onPointClick);
}

// ═══════════════════════════════════════════════════════════
// Native Source 适配 — source prop → ChartDataSource
//
// 优先序列：
//   1. 源实现 ChartDataSource（自定义图表数据）
//   2. SeriesSource（数值环快速路径）
//   3. ValueSource 根数组 / { values:[...] }
// 源更新经 Registry attach 回调刷新；revision 用本地 generation，源替换/移除
// 也能触发重取。
// ═══════════════════════════════════════════════════════════
static std::string chartSourceName(PropsExtractor &ex) {
	if (!ex.has("source")) return {};
	auto value = ex.raw().getProperty("source");
	return value.isString() ? value.toString() : std::string{};
}

class NamedChartSource final : public ChartDataSource {
public:
	NamedChartSource(SourceRegistry *registry, std::string name, Chart *chart) :
	    registry_(registry), name_(std::move(name)), chart_(chart) {
		if (registry_) token_ = registry_->attach(name_, [this]() { onSourceChanged(); });
	}

	~NamedChartSource() override {
		if (registry_ && token_) registry_->detach(token_);
	}

	std::uint64_t revision() const override { return generation_.load(std::memory_order_acquire); }

	std::vector<ChartSeries> readSeries() const override {
		if (!registry_) return {};
		auto source = registry_->find(name_);
		source_ = std::move(source);
		if (!source_) return {};

		if (auto custom = std::dynamic_pointer_cast<const ChartDataSource>(source_))
			return custom->readSeries();

		ChartSeries series;
		series.label = name_;
		if (auto seriesSource = std::dynamic_pointer_cast<const SeriesSource>(source_)) {
			for (float value : seriesSource->snapshot().values) series.data.push_back(value);
			return {std::move(series)};
		}

		if (auto valueSource = std::dynamic_pointer_cast<const ValueSource>(source_)) {
			auto snapshot = valueSource->snapshot();
			const DataValue::Array *items = nullptr;
			if (snapshot.isArray()) items = &snapshot.items();
			else if (snapshot.isObject()) {
				if (auto values = snapshot.find("values"); values && values->isArray()) items = &values->items();
			}
			if (items) {
				for (const auto &item : *items) {
					if (item.isNumber()) series.data.push_back(static_cast<float>(item.asNumber()));
					else if (item.isInt()) series.data.push_back(static_cast<float>(item.asInt()));
				}
			}
			return {std::move(series)};
		}
		return {};
	}

private:
	void onSourceChanged() {
		generation_.fetch_add(1, std::memory_order_release);
		if (chart_) chart_->refreshDataSource();
	}

	SourceRegistry *registry_ = nullptr;
	std::string name_;
	Chart *chart_ = nullptr;
	std::uint64_t token_ = 0;
	std::atomic<std::uint64_t> generation_{0};
	mutable std::shared_ptr<const DataSource> source_;
};

static void bindChartSource(Chart &chart, const std::string &name) {
	if (name.empty()) {
		chart.setDataSource(nullptr);
		return;
	}
	chart.setDataSource(std::make_shared<NamedChartSource>(getRegisteredSourceRegistry(), name, &chart));
}

// ═══════════════════════════════════════════════════════════
// 创建器 (creator) — 复用 parseViewProps + parseChartProps + applyBindings
// ═══════════════════════════════════════════════════════════
static std::unique_ptr<View> createChart(const JSValueRef &pv) {
	TypedPropMap meta;
	PropsExtractor ex(pv, &meta);
	auto v = std::make_unique<Chart>(parseViewProps(ex), parseChartProps(ex));
	v->propMeta = std::move(meta);
	if (ex.has("source") && ex.has("series"))
		Log::warn("Chart: source 与 series 同时存在，按 source 单写者语义忽略 series");
	bindChartSource(*v, chartSourceName(ex));
	applyBindings(v.get(), pv);    // State 双向绑定
	return v;
}

// ═══════════════════════════════════════════════════════════
// reconcile 专有属性重解析 (reconcileProps 钩子；series 变更重播入场动画)
// ═══════════════════════════════════════════════════════════
static void reconcileChart(View *view, PropsExtractor &ex) {
	auto *chart = static_cast<Chart *>(view);
	chart->applyChartProps(parseChartProps(ex));
	bindChartSource(*chart, chartSourceName(ex));
	// 钩子在核心 resolveThemeDefaults 之后执行：applyChartProps 重置了
	// styleParsed_ 基线，须补一次解析（重建 styleResolved_；幂等）
	view->resolveThemeDefaults();
}

// ═══════════════════════════════════════════════════════════
// JS 工厂: Chart({...}) → { type, props, children }（与原内置工厂同签名，
// children 透传——图例/备注等靠子组件叠加的用法保持兼容）
// ═══════════════════════════════════════════════════════════
static JSValue js_chart(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
	JSValue props = (argc >= 1 && JS_IsObject(argv[0])) ? argv[0] : JS_UNDEFINED;
	JSValue children = (argc >= 2) ? argv[1] : JS_UNDEFINED;
	return makeElementHelper(ctx, "Chart", props, children);
}

// ═══════════════════════════════════════════════════════════
// 自注册 — 组装 ElementSpec 交给 ElementParser::registerExtension
// （attachHandlers：通用回调 + onPointHover/onPointClick 点位事件，见上）
// ═══════════════════════════════════════════════════════════
void registerChartElement() {
	ElementSpec spec;
	spec.typeName = "Chart";
	spec.creator = createChart;
	spec.reconcileProps = reconcileChart;
	spec.attachHandlers = chartAttachHandlers;
	spec.jsFactoryName = "Chart";
	spec.jsFactoryFn = js_chart;
	spec.jsFactoryArgc = 2;
	ElementParser::registerExtension(std::move(spec));
}
