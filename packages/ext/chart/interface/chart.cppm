/**
 * @file chart.cppm
 * @brief 可选扩展元素 Chart — 可插拔图表子系统接口
 *
 * 架构（对标 ECharts「内核 + 注册 chart 模块」/ Qt「Series + Theme 正交」）：
 *   Chart (View 外壳: 动画 CoreTimer / 主题解析 / reconcile)
 *    ├─ ChartRenderer 类型注册表 — type 字符串 → 渲染器策略（类型级可插拔）
 *    │    内置: pie / line / bar；新类型经 registerChartRenderer 注入
 *    └─ 共享图层: AxisLayer(网格+刻度+x 轴标签) / LegendLayer(图例)
 *
 * 仪表盘已迁出：Gauge 为独立扩展元素（kwik.ext.gauge），Chart 不再承载
 * type=="gauge"。
 *
 * 类型归属：扩展组件（kwik.ext.chart）。type() 返回
 * registerExtensionType("Chart")——与内置枚举注册同名幂等复用同一 id，
 * to_string/reconcile 字符串匹配路径零改动。
 *
 * JS 用法（与原内置 Chart 完全兼容，工厂由扩展运行时注入）:
 *   Chart({ type: "pie", series: [{ label: "访问来源", data: [30, 20, 15, 35] }] })
 *   Chart({ type: "line", categories: ["周一","周二"], series: [{label:"销量", data:[3,5]}] })
 *   // 仪表盘用独立元素：Gauge({ value: ref(cpu,"v"), min:0, max:100, ticks:10 })
 *   // style 子对象（新增能力）：集中样式覆写（字号/间距/调色板…）
 *   Chart({ type: "bar", series: [...], style: { barCornerRadius: 6 } })
 */
export module kwik.ext.chart;

import kwik.element.view;
import kwik.core.props;
import kwik.core.types;
import kwik.core.constraints;
import kwik.core.ring_geom;    // 圆环共享几何（与内置 ProgressRing 同口径）
import kwik.core.timer;
import kwik.render.graphics;
import kwik.event;             // DispatchEvent / scrollCompensationOf（onEvent 命中路径）

import std;

// ════════════════════════════════════════════════════════════
// 专有属性（自 modules/core/props.cppm 迁出，扩展自有共置）
// ════════════════════════════════════════════════════════════

/**
 * @brief 数据系列
 *
 * 饼图 (pie):   取第一个可见 series 的 data 作为扇区值列表，
 *               每个扇区角度 = 值 / 总和 * 360°。
 * 折线图 (line): 每个 series 绘制一条折线，data[i] 为第 i 个点 y 值。
 */
export struct ChartSeries {
	std::string label;                 // 系列名（图例 / 标签）
	std::vector<float> data;           // 数据点（饼图=扇区值, 折线=各点 y）
	Color color{0, 0, 0, 0};           // 系列颜色（transparent=自动分配调色板色）
	bool visible = true;

	/// P1a reconcile 精准标脏：applyChartProps 全等门（真值变化才重绘）
#if __cplusplus >= 202002L
	constexpr bool operator==(const ChartSeries&) const = default;
#else
	// cxx17 无 defaulted 比较：逐成员展开（新增成员须同步；cxx26 自动覆盖）
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 8
	// GCC7 拒绝 constexpr 内调用 std::string/vector 非 constexpr operator==
	bool operator==(const ChartSeries &o) const {
		return label == o.label && data == o.data && color == o.color && visible == o.visible;
	}
#else
	constexpr bool operator==(const ChartSeries &o) const {
		return label == o.label && data == o.data && color == o.color && visible == o.visible;
	}
#endif
#endif
};

/**
 * @brief 宿主图表数据源只读接口
 *
 * Chart source 适配器（bridge）把 SeriesSource/ValueSource/自定义源转成
 * ChartSeries；Chart 只以 revision 判断是否需要重取，不依赖具体数据模型。
 */
export class ChartDataSource {
public:
	virtual ~ChartDataSource() = default;
	virtual std::uint64_t revision() const = 0;
	virtual std::vector<ChartSeries> readSeries() const = 0;
};

/**
 * @brief 饼图/环形图专用属性 — ChartProps.pie 子结构（子结构模式）
 *
 * JS 嵌套用法：Chart({ type:"pie", pie:{ innerRatio:0.55, startAngle:-90 } })
 */
export struct PieProps {
	float innerRatio = 0.0f;         ///< donut 内半径占 r 比例（0=实心饼；0.55=环形）
	float labelRadiusRatio = 0.62f;  ///< 百分比标签半径（占 r；实心饼时即原 0.62r 口径；donut 时映射到带内）
	float startAngle = -90.0f;       ///< 起始角（度，-90=12 点方向顺时针展开）

	/// P1a reconcile 精准标脏：applyChartProps 全等门
#if __cplusplus >= 202002L
	constexpr bool operator==(const PieProps&) const = default;
#else
	constexpr bool operator==(const PieProps &o) const {
		return innerRatio == o.innerRatio && labelRadiusRatio == o.labelRadiusRatio &&
		       startAngle == o.startAngle;
	}
#endif
};

/**
 * @brief 集中式图表样式 — ChartProps.style 子对象（新增能力）
 *
 * 收纳原硬编码在绘制代码内的视觉参数（字号/间距/几何比例/调色板），
 * 全部字段默认值 = 原硬编码值（不传 style 时视觉与历史版本一致）。
 * 旧顶层颜色字段（gridColor/labelColor/legendColor/emptyColor）继续生效且
 * 优先于本结构对应项——兼容层，新代码建议走 style。
 */
export struct ChartStyle {
	// ── 颜色 ──
	std::vector<Color> palette;               ///< 系列调色板（空 = 主题 chartPalette / 内置默认板，resolveThemeDefaults 填充）

	// ── 字号（各标签位）──
	float pieLabelFontSize = 12.0f;    ///< 饼图百分比标签
	float axisTickFontSize = 10.0f;    ///< y 轴刻度数值
	float categoryFontSize = 11.0f;    ///< x 轴分类名
	float legendFontSize = 12.0f;      ///< 图例文字
	float tooltipFontSize = 12.0f;     ///< 悬停 tooltip 文字

	// ── 布局 ──
	float legendBandHeight = 24.0f;    ///< 顶部图例预留带高
	float xAxisBandHeight = 20.0f;     ///< 底部 x 轴标签带高
	float plotPadding = 8.0f;          ///< 绘图区四向内边距
	float pieRadiusInset = 8.0f;       ///< 饼图半径缩进
	int gridDivisions = 4;             ///< y 轴刻度目标密度（nice-number 步进参考，实际刻度数 ±2 内浮动）

	// ── 柱 / 数据点几何 ──
	float barCornerRadius = 2.0f;      ///< 柱顶圆角
	float barWidthRatio = 0.72f;       ///< 柱宽占槽内均分宽比例（0.72 = 留 28% 缝）
	float dotDiameter = 6.0f;          ///< 折线数据点直径

	// ── 数值格式化 / 折线形态 ──
	std::string valueFormat;           ///< 数值 printf 规格（如 "%.1f" / "%g"；空=各处沿用旧格式）
	float lineAreaOpacity = 0.0f;      ///< 折线面积填充透明度 0..1（0=不填充，默认旧行为）
	bool lineCurve = false;            ///< true → 折线平滑（二次贝塞尔中点法，仍走胶囊线段管线）

	/// P1a reconcile 精准标脏：applyChartProps 全等门
#if __cplusplus >= 202002L
	constexpr bool operator==(const ChartStyle&) const = default;
#else
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 8
	// GCC7拒绝 constexpr 内调用 std::string/vector 非 constexpr operator==
	bool operator==(const ChartStyle &o) const {
#else
	constexpr bool operator==(const ChartStyle &o) const {
#endif
		return palette == o.palette && pieLabelFontSize == o.pieLabelFontSize &&
		       axisTickFontSize == o.axisTickFontSize && categoryFontSize == o.categoryFontSize &&
		       legendFontSize == o.legendFontSize && tooltipFontSize == o.tooltipFontSize &&
		       legendBandHeight == o.legendBandHeight && xAxisBandHeight == o.xAxisBandHeight &&
		       plotPadding == o.plotPadding && pieRadiusInset == o.pieRadiusInset &&
		       gridDivisions == o.gridDivisions && barCornerRadius == o.barCornerRadius &&
		       barWidthRatio == o.barWidthRatio && dotDiameter == o.dotDiameter &&
		       valueFormat == o.valueFormat && lineAreaOpacity == o.lineAreaOpacity &&
		       lineCurve == o.lineCurve;
	}
#endif
};

/**
 * @brief 坐标轴值域覆写 — ChartProps.axis 子结构（type=="line"/"bar" 时生效；
 *        pie 无轴）
 *
 * yMin/yMax 缺省 NaN = 自动值域（可见系列数据扫描 + nice-number 取整扩边）；
 * 显式传合法数值即固定值域（该侧不参与取整扩边，刻度步进仍为 1/2/5×10ⁿ）。
 * 用途：HMI 传感器已知量程（如 {yMin:0, yMax:100}）、实时曲线空数据起步
 * 先立坐标系（双侧均显式时数据未到网格/刻度照画，单侧缺省维持旧行为）。
 * JS 用法：Chart({ type:"line", axis:{ yMin:0, yMax:100 }, series:[...] })
 */
export struct AxisProps {
	float yMin = std::numeric_limits<float>::quiet_NaN();   ///< y 轴下限覆写（NaN=自动值域）
	float yMax = std::numeric_limits<float>::quiet_NaN();   ///< y 轴上限覆写（NaN=自动值域）

	/// P1a reconcile 精准标脏：applyChartProps 全等门。
	/// 自定义比较：缺省 NaN=自动值域的语义下"双侧皆 NaN"应视为相等
	/// （默认 operator== 的 NaN!=NaN 会让缺省轴每轮 reconcile 误判变化）
	constexpr bool operator==(const AxisProps &o) const {
		auto eq = [](float a, float b) {
			return (a != a && b != b) || a == b;    // 双 NaN 相等（a!=a 即 isnan，constexpr 可用）
		};
		return eq(yMin, o.yMin) && eq(yMax, o.yMax);
	}
};

/**
 * @brief 图表专有属性
 *
 * 过渡动画: 数据首次渲染或 series 更新时, 按 duration 时长
 * 从 0 缓动展开到目标值（smoothstep 插值）。
 */
export struct ChartProps {
	std::string type = "pie";          // "pie" | "line" | "bar"（注册表键，未注册回退 pie）
	std::vector<ChartSeries> series;   // 数据系列
	float duration = 600.0f;           // 过渡动画时长（毫秒）
	/**
	 * 数据更新语义（F 批次）：
	 *   true（默认）= 更新走 morph——系列身份一致（同数量+同 label 序）时从
	 *                「当前显示值」插值到新值（实时仪表连续刷新不再从零扫入）；
	 *                身份不一致（系列增删/换名）→ 重放入场动画。
	 *   false       = 立即落位（高频实时传感器 10Hz+ 场景，无插值开销）。
	 * 首次入场动画不受影响（始终从 0 扫入一次）。
	 */
	bool animateOnData = true;
	float strokeWidth = 2.0f;          // 折线线宽 (像素)
	bool showGrid = true;              // 折线图: 水平网格线
	bool showLabels = true;            // 数据标签（饼图=百分比, 折线=x 轴分类名）
	bool showLegend = true;            // 图例（顶部横向排列）
	bool showTooltip = true;           // 悬停 tooltip 浮层（hitTest 命中时显示）
	std::vector<std::string> categories;  // 折线图 x 轴分类标签
	Color gridColor{230, 230, 230, 255};  // 网格线色
	Color labelColor{120, 120, 120, 255}; // 数据标签色
	Color legendColor{80, 80, 80, 255};   // 图例文字色
	Color emptyColor{235, 235, 235, 255}; // 饼图扇区分隔细缝色
	std::string legendPosition = "top";   ///< 图例位置: "top"（默认，原行为）| "bottom"
	PieProps pie;                   ///< 饼图/环形图专用（type=="pie" 时生效；子结构模式）
	AxisProps axis;                 ///< 轴值域覆写（type=="line"/"bar" 时生效；子结构模式）
	ChartStyle style;               ///< 集中样式覆写（新增能力；旧顶层颜色字段优先于此处对应项）

	/// P1a reconcile 精准标脏：applyChartProps 全等门（走 structPropsEqual 成员级比较；
	/// 类内 == 仅为 cxx26 defaulted 保留，cxx17 不展开——无直接使用，误用即编译错）
#if __cplusplus >= 202002L
	constexpr bool operator==(const ChartProps&) const = default;
#endif
};

// ════════════════════════════════════════════════════════════
// 交互 — 命中 / 点位事件 / 悬停（D 批次：对标主流库 tooltip 体验）
// ════════════════════════════════════════════════════════════

/**
 * @brief 命中结果 — 各 renderer hitTest 的返回负载
 *
 * anchor 为命中元素在 ctx.frame 坐标域（布局域）上的锚位（扇区中线 /
 * 数据点圆心 / 柱顶中线），tooltip 据此定位。
 */
export struct ChartHit {
	int seriesIndex = -1;    ///< 系列索引（pie=-1）
	int pointIndex = -1;     ///< 数据点索引（pie=扇区；line/bar=点序）
	float value = 0.0f;      ///< 命中数值
	Point anchor{0, 0};      ///< 锚位（tooltip 定位）
};

/** @brief 点位事件负载（onPointHover / onPointClick；label/category 由外壳按 props 补齐） */
export struct ChartPointEvent {
	int seriesIndex = -1;
	int pointIndex = -1;
	float value = 0.0f;
	std::string label;       ///< 系列名（seriesIndex 越界时为空）
	std::string category;    ///< x 轴分类名（categories[pointIndex]；pie 为空）
};

/**
 * @brief 图例项（共享图例层消费：色块 + 系列名）
 *
 * D 批次起包含全部系列（visible=false 灰显）——否则系列隐藏后图例项
 * 消失，无法再点击恢复（主流库图例开关语义）。
 */
export struct LegendItem {
	std::string label;    ///< 系列名（空时由 legendItems 提取按原系列索引回退为序号）
	Color color;          ///< 系列色
	int seriesIndex = -1; ///< 原系列索引（图例点击开关系列）
	bool visible = true;  ///< 显示态（false=灰显）
};

// ════════════════════════════════════════════════════════════
// 渲染器契约（类型级可插拔）
// ════════════════════════════════════════════════════════════

/**
 * @brief 渲染上下文 — renderer 绘制所需的全部输入（外壳装配）
 *
 * props/style/frame 均为引用（外壳存活期内有效，仅 draw 调用期间解引用）；
 * paletteColor 按 style.palette（resolveThemeDefaults 后保证非空）循环取色。
 */
export struct ChartContext {
	const ChartProps &props;    ///< 专有属性（含旧顶层颜色字段，renderer 直接读）
	const ChartStyle &style;    ///< 集中样式（主题解析后；palette 已填充非空）
	Rect frame;                 ///< 布局框
	EdgeInsets padding;         ///< 通用内边距（ViewProps 解析件；绘图区/图例预算扣减用）
	float animProgress = 0.0f;  ///< 0..1 缓动进度（入场/更新动画）
	const ChartHit *hover = nullptr;    ///< 当前悬停命中（高亮消费；null=无悬停）

	/** @brief 系列调色板取色（按索引循环） */
	Color paletteColor(std::size_t index) const;
};

/**
 * @brief 图表渲染器策略 — 每种图表类型一个实现
 *
 * 新增图表类型（如 radar/candlestick）三步：
 *   1. 实现 ChartRenderer 子类（可放本扩展 impl/ 或外部扩展链接 kwik_ext_chart）
 *   2. registerChartRenderer("radar", []{ return std::make_unique<RadarRenderer>(); })
 *   3. JS 侧 Chart({ type: "radar", ... }) 直接可用（未注册类型回退 pie）
 */
export class ChartRenderer {
public:
	virtual ~ChartRenderer() = default;

	/** @brief 绘制本类型图表主体（图例由外壳统一绘制，不在此处） */
	virtual void draw(Graphics &g, const ChartContext &ctx) = 0;

	/**
	 * @brief 命中测试 — 渲染器无状态纯函数（从 ctx 重算 draw 同口径几何）
	 * @param p   ctx.frame 坐标域（布局域）上的点
	 * @return 未命中/无数据返回 nullopt
	 */
	virtual std::optional<ChartHit> hitTest(Point p, const ChartContext &ctx) const;

	/** @brief tooltip 文本（默认「系列名: 值」；pie 与数据点各自覆写） */
	virtual std::string tooltipText(const ChartHit &hit, const ChartContext &ctx) const;

	/** @brief 图例项提取（外壳 LegendLayer 消费；默认按系列序生成，含隐藏系列灰显） */
	virtual std::vector<LegendItem> legendItems(const ChartContext &ctx) const;
};

/** @brief 注册图表渲染器（同名覆盖；registerChartElement 前/后均可调）。 */
export void registerChartRenderer(std::string type, std::function<std::unique_ptr<ChartRenderer>()> factory);

/** @brief 按类型名查渲染器（未注册回退 PieRenderer；永不返回空）。 */
export ChartRenderer &chartRendererOf(const std::string &type);

// ════════════════════════════════════════════════════════════
// 共享绘制辅助（AxisLayer/LegendLayer/renderer 公用）
// ════════════════════════════════════════════════════════════

/** @brief 居中绘制标签文字（锚点 x,y 为文本中心；复用 TextRenderPipeline，与 Text 组件同管线）。 */
export void chartDrawLabel(Graphics &g, const std::string &text, float cx, float cy, float fontSize,
                           const Color &color);

/** @brief 测量标签宽度（图例水平推进/刻度右对齐用）。 */
export float chartLabelWidth(const std::string &text, float fontSize);

/**
 * @brief 数值格式化 — 轴刻度/柱标签/仪表刻度共用
 * @param value  数值
 * @param format style.valueFormat（严格单浮点 printf 规格，可选尾随 "%%"；空/非法回退 legacy）
 * @param legacy 各调用点的历史格式串（如 "%g" / "%.0f"）
 * @return 格式化文本；非法规格（%s、%n、星号宽度、长度修饰等）回退 legacy，负零归 0
 */
export std::string chartFormatValue(float value, const std::string &format, const char *legacy);

/** @brief 绘图区 + 值域（nice-number 取整后口径；renderer 数据映射与 hitTest 共用） */
export struct ChartPlotArea {
	Rect plot;      ///< 绘图区
	float vmin;     ///< y 轴范围下限
	float vmax;     ///< y 轴范围上限
};

/**
 * @brief 共享坐标轴计算（纯函数，无绘制副作用）
 *
 * 绘图区预算 + 值域扫描/axis 覆写 + nice-number 步进取整（1/2/5×10ⁿ，
 * style.gridDivisions 为目标密度）；自动值域边界扩到步进整数倍，
 * axis.yMin/yMax 显式侧不扩边；值域双侧显式且数据为空时仍返回有效
 * 绘图区（实时曲线空数据起步先立坐标系）。
 * @return 空间不足或无可画内容（空数据且值域不全显式）返回 nullopt
 */
export std::optional<ChartPlotArea> chartPlotAreaOf(const ChartContext &ctx, bool baselineZero);

/** @brief 共享坐标轴图层 — chartPlotAreaOf 取值域后绘制网格/刻度（hitTest 勿用：有绘制副作用） */
export std::optional<ChartPlotArea> chartDrawAxis(Graphics &g, const ChartContext &ctx, bool baselineZero);

/**
 * @brief 共享图例层 — 顶部/底部横向图例（props.legendPosition；色块 + 系列名，消费 legendItems）
 * @return 各图例项命中矩形（与 items 一一对应；隐藏系列灰显但仍可点回）
 */
export std::vector<Rect> chartDrawLegend(Graphics &g, const ChartContext &ctx, const std::vector<LegendItem> &items);

/** @brief tooltip 浮层 — 深底圆角盒 + 白字（锚定 hit.anchor 上方，clamp 于 frame 内） */
export void chartDrawTooltip(Graphics &g, const ChartContext &ctx, const ChartHit &hit, const std::string &text);

// ════════════════════════════════════════════════════════════
// Chart 元素（View 外壳）
// ════════════════════════════════════════════════════════════

/**
 * @brief Chart 图表元素 — 声明式外壳（动画/主题/reconcile），绘制委托注册表渲染器
 *
 * 动画: CoreTimer 绘制外驱动 — 首帧记录 animStart_, smoothstep 缓动,
 *       progress<1 时经 CoreTimer 周期 markDirty()(绘制外, 存活 clearDirty),
 *       到达 1 后 clear 定时器停止自刷新。
 */
export class Chart : public View {
public:
	/**
	 * @brief 构建 Chart
	 * @param vp 通用视图属性
	 * @param cp 图表专有属性
	 */
	explicit Chart(ViewProps vp, ChartProps cp);
	~Chart() override;   // 清理动画定时器, 防回调悬垂

	// ─── 查询 ─────────────────────────────────────────
	ElementType type() const override {
		// 注册式扩展类型：与内置枚举注册名 "Chart" 幂等复用同一 id（to_string 兼容）
		static ElementType id = registerExtensionType("Chart");
		return id;
	}
	const ChartProps &chartProps() const { return cp_; }

	/** @brief 渲染快照查询（morph 期间 series data 为插值中间态；测试/调试用） */
	const ChartProps &displayProps() const { return displayProps_; }

	/** @brief 数据更新 morph 是否进行中（测试/调试用） */
	bool isMorphing() const { return morphing_; }

	/** @brief reconcile 原地覆盖专有属性（增量更新 + 重启动画） */
	void applyChartProps(const ChartProps &cp);

	/** @brief 便捷数据更新入口（语义同 animateOnData：身份一致走 morph，否则重放入场） */
	void setSeries(std::vector<ChartSeries> series);

	/** @brief 绑定宿主数据源（source prop；空 = 解绑，回到 JS series） */
	void setDataSource(std::shared_ptr<const ChartDataSource> dataSource);
	/** @brief 数据源源更新回调（UI 线程；revision 变化才重取） */
	void refreshDataSource();

	/** @brief 当前宿主数据源（bridge 适配器生命周期检查用） */
	const ChartDataSource *dataSource() const { return dataSource_.get(); }

	/**
	 * @brief 事件处理 — HoverMove/HoverLeave 更新悬停态，Tap 命中图例开关/数据点
	 *
	 * HoverMove 不消费（冒泡无槽位无害）；图例命中消费（阻止 onClick）；
	 * 数据点命中后透传（onClick 可并存）。悬停命中变化才 markDirty
	 * （tooltip 锚定命中点不跟鼠标，指针在同一元素内移动零重绘）。
	 */
	bool onEvent(const DispatchEvent &event) override;

	void resolveThemeDefaults() override;

	// ─── 点位事件（bindings 层 attachHandlers 注入 JS 回调；空=不回调）───
	// nullopt = 指针离开图表 / 悬停清除
	std::function<void(const std::optional<ChartPointEvent> &)> onPointHover;
	std::function<void(const std::optional<ChartPointEvent> &)> onPointClick;

protected:
	Size onMeasure(Constraints constraints) override;
	void onDraw(Graphics &graphics) override;

private:
	void scheduleNextFrame();        // 安排动画推进（CoreTimer 绘制外驱动）
	std::optional<ChartHit> hitTestAt(Point p) const;              // frame 域坐标 → renderer 命中
	void applyHover(std::optional<ChartHit> hit);                  // 更新悬停 + 变化时回调/重绘
	void firePoint(std::function<void(const std::optional<ChartPointEvent> &)> &cb,
	               const std::optional<ChartHit> &hit) const;      // 命中 → 补 label/category → 回调

	ChartProps cp_;
	ChartStyle styleParsed_;         // 解析原件（resolveThemeDefaults 重建基线，不被主题改写）
	ChartStyle styleResolved_;       // 主题解析后的样式（palette 已填充非空）

	// ── 过渡动画状态 ──
	std::chrono::steady_clock::time_point animStart_;  // 动画起点（首帧/morph 起点记录）
	bool animStarted_ = false;                          // 是否已启动（首帧置真）
	float animProgress_ = 0.0f;                         // 0..1 缓动进度（入场；morph 期间恒 1）
	std::uint32_t animTimerId_ = 0;                          // 动画定时器 id（0=未启动）

	// ── 数据更新 morph（animateOnData=true 且系列身份一致时消费）──
	// displayProps_ = 渲染/命中唯一入口：非 morph 期 = cp_ 同步副本；morph 期
	// series data 为旧值→新值插值中间态（渲染器零改动，命中/tooltip 同源）。
	ChartProps displayProps_;                            // 渲染快照（构造时 = cp_）
	bool morphing_ = false;                              // morph 进行中
	std::vector<std::vector<float>> morphFrom_;          // 各系列 morph 起点（旧数据，按索引对齐）

	// ── Native Source 数据源（source prop；JS series 不再参与）──
	std::shared_ptr<const ChartDataSource> dataSource_;
	std::uint64_t dataSourceRevision_ = 0;

	// ── 交互状态（onDraw 缓存，onEvent 消费）──
	std::optional<ChartHit> hover_;          // 当前悬停命中（nullopt=无）
	std::vector<Rect> legendRects_;          // 最近一帧图例项命中矩形（与 legendItems_ 对齐）
	std::vector<LegendItem> legendItems_;    // 最近一帧图例项（含隐藏系列灰显）
};

/** @brief 自注册入口 (App 在 register_kwikui_module 前调用；内部注册 4 内置渲染器)。 */
export void registerChartElement();
