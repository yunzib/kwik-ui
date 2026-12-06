#ifndef KWIK_EXT_GAUGE_INTERFACE_GAUGE_H
#define KWIK_EXT_GAUGE_INTERFACE_GAUGE_H
/**
 * @file gauge.cppm
 * @brief Gauge 仪表盘扩展元素 — 弧形刻度 + 指示弧/指针 + 中心读数
 *
 * 独立元素（非 Chart 子类型）：声明式接入经 ElementSpec 自注册
 * （create / reconcileProps / JS 工厂），type() 走 registerExtensionType
 * 分配独立扩展 id，与内置元素在解析/reconcile/事件三链路上同权。
 *
 * 视觉分层（自下而上）：
 *   ① 底槽轨道（trackColor，全扫角平头）
 *   ② 立体倒角（bevel：外缘高光 + 内缘阴影，可选）
 *   ③ 阈值分段（segments，铺在轨道外侧 42% 带内）
 *   ④ 次/主刻度（盘外短线；标签在盘外环带，半径预算自动扣除）
 *   ⑤ 指示弧（indicatorColor→indicatorColor2 沿弧固定渐变）或指针 + hub
 *   ⑥ 中心读数（大号值 + 小号单位）与标题（缺口区）
 *
 * 动画：value 变化时视觉值按 damping 逐帧指数趋近（CoreTimer 绘制外驱动），
 * 高频 ref 更新不跳变；animate=false 直落。
 */

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"
#include "kwik/element/typed_prop.h"

#include "kwik/std_umbrella.h"

// ════════════════════════════════════════════════════════════
// 属性
// ════════════════════════════════════════════════════════════

/**
 * @brief 仪表分段区间（绿/黄/红区）
 *
 * value 为段上界（自 min 起按数组顺序铺满），color 为该段轨道色。
 */
struct GaugeSegment {
	float value = 0.0f;               ///< 段上界（<= 上一段上界则忽略；>max 按 max 截断）
	Color color{76, 175, 80, 255};    ///< 段色（默认绿）

#if __cplusplus >= 202002L
	constexpr bool operator==(const GaugeSegment &) const = default;
#else
	// cxx17 无 defaulted 比较：逐成员展开（新增成员须同步；cxx26 自动覆盖）
	constexpr bool operator==(const GaugeSegment &o) const {
		return value == o.value && color == o.color;
	}
#endif
};

/**
 * @brief 仪表盘专有属性（扁平口径，无嵌套子对象）
 *
 * 角度几何：startAngle=135°、sweep=270° → 左下起顺时针扫到右下，缺口朝下。
 * 半径口径：r = min(宽,高)/2 扣除刻度标签外扩预算；轨道外缘 = r*outerRatio。
 * 刻度：主刻度 tickLength 长（从外缘 + tickInnerOffset 起向外），次刻度半长；
 *       标签在 rOut + tickLabelOffset 处居中，labelEvery 控制密度。
 * 指示：pointer=false → 弧指示（宽度 r*innerRatio，固定角度渐变）；
 *       pointer=true → 指针（triangle/torpedo/counterweight/blade）+ hub 双环。
 */
struct GaugeProps {
	// ── 量程与几何 ──
	float value = 0.0f;                 ///< 当前值（支持 ref 双向绑定）
	float min = 0.0f;                   ///< 最小值
	float max = 100.0f;                 ///< 最大值
	float startAngle = 135.0f;          ///< 起始角（度，135 = 左下）
	float sweep = 270.0f;               ///< 扫过角（度，270 = 缺口朝下）
	float trackRatio = 0.23f;           ///< 轨道带宽 ÷ r
	float innerRatio = 0.18f;           ///< 指示弧带宽 ÷ r（居中于轨道带内）
	float outerRatio = 0.95f;           ///< 轨道外缘 ÷ r（刻度/针尖基准缘）

	// ── 刻度 ──
	int ticks = 10;                     ///< 主刻度段数（ticks+1 个刻度点；0 = 无刻度）
	int labelEvery = 1;                 ///< 每 N 个主刻度标一个值（0 = 不标）
	int minorTicks = 0;                 ///< 两主刻度间的次刻度数（0 = 无）
	float tickInnerOffset = 6.0f;       ///< 刻度线起点距外缘
	float tickLength = 8.0f;            ///< 主刻度线长（次刻度为其 1/2）
	float tickLabelOffset = 22.0f;      ///< 标签中心距外缘
	float tickFontSize = 0.0f;          ///< 刻度标签字号（0 = 按尺寸自适应）
	int labelDecimals = -1;             ///< 刻度标签小数位（-1 = 按值域自适应）

	// ── 配色 ──
	Color trackColor{224, 228, 234, 255};     ///< 底槽轨道色
	Color tickColor{120, 130, 144, 255};      ///< 刻度线色
	Color labelColor{96, 106, 120, 255};      ///< 刻度标签色
	Color indicatorColor{33, 150, 243, 255};  ///< 指示色（弧起点/单色）
	Color indicatorColor2{33, 150, 243, 255}; ///< 指示色终点（相等 = 单色）

	// ── 指针（pointer=true 生效）──
	bool pointer = false;                    ///< true → 指针形态；false → 弧指示
	std::string needleStyle = "triangle";    ///< triangle / torpedo / counterweight / blade
	Color needleColor{211, 47, 47, 255};     ///< 指针色
	Color hubColor{20, 30, 45, 255};         ///< 轴心色
	float hubRadius = 0.0f;                  ///< 轴心半径 px（0 = 0.07r）
	float needleWidth = 0.0f;                ///< 指针半宽 ÷ r（0 = 按造型自动）
	float needleTailRatio = 0.30f;           ///< counterweight 尾长 ÷ r
	float needleBaseRatio = 0.075f;          ///< torpedo 底座圆半径 ÷ r
	bool needleShadow = true;                ///< 指针投影（右上偏移暗影）

	// ── 中心读数与标题 ──
	bool detail = true;                      ///< 是否画中心读数
	std::string detailUnit;                  ///< 单位（小号字，同行右侧）
	float detailFontSize = 0.0f;             ///< 读数字号（0 = 0.16r，clamp 11..44）
	int detailDecimals = -1;                 ///< 读数小数位（-1 = 按值域自适应）
	Color detailColor{32, 38, 46, 255};      ///< 读数值色
	float detailOffsetY = 0.0f;              ///< 读数纵向偏移（指针模式 0 = 自动下沉避让 hub）
	std::string title;                       ///< 标题（画在缺口区，盘心下方）
	float titleFontSize = 0.0f;              ///< 标题字号（0 = 0.085r，clamp 9..18）
	Color titleColor{96, 106, 120, 255};     ///< 标题色

	// ── 分段与质感/动画 ──
	std::vector<GaugeSegment> segments;      ///< 阈值分段（空 = 无分段）
	bool bevel = true;                       ///< 轨道立体倒角（外高光 + 内阴影）
	bool animate = true;                     ///< 值变化逐帧趋近（阻尼动画）
	float damping = 0.22f;                   ///< 阻尼系数 0..1（每帧趋近比例，越大越快）

	// 全等门走 structPropsEqual（gauge.cpp applyGaugeProps，成员级比较）；类内
	// == 仅为 cxx26 defaulted 保留，cxx17 不展开——无直接使用，误用即编译错
#if __cplusplus >= 202002L
	constexpr bool operator==(const GaugeProps &) const = default;
#endif
};

// ════════════════════════════════════════════════════════════
// 元素
// ════════════════════════════════════════════════════════════

/**
 * @brief Gauge 仪表盘元素（View 外壳，绘制自持）
 *
 * 只读展示组件：无命中/悬停交互；value 经 setPropertyTyped 增量更新。
 * 阻尼动画由 CoreTimer 在绘制外拉起下一帧（同 Chart 机制），析构兜底清理。
 */
class Gauge : public View {
public:
	/**
	 * @brief 构建 Gauge
	 * @param vp 通用视图属性
	 * @param gp 仪表专有属性
	 */
	explicit Gauge(ViewProps vp, GaugeProps gp);
	~Gauge() override;    // 清理动画定时器，防回调悬垂

	/** @brief 扩展类型 id（运行时分配，to_string 回读 "Gauge"） */
	ElementType type() const override;

	const GaugeProps &gaugeProps() const { return gp_; }

	/** @brief reconcile 原地覆盖专有属性（视觉值连续趋近新目标，不闪回） */
	void applyGaugeProps(const GaugeProps &gp);

	/** @brief 主题 token 解析（@token 颜色字段；盘面几何无主题语义） */
	void resolveThemeDefaults() override;

	/** @brief 专有属性增量更新（ref 绑定链路：value / min / max / 颜色） */
	bool setPropertyTyped(const char *name, const TypedProp &value) override;

	/** @brief getProp("gaugeId", "value") 支持 */
	std::string getProperty(const char *name) const override;

protected:
	Size onMeasure(Constraints constraints) override;
	void onDraw(Graphics &graphics) override;

private:
	/** @brief 启动阻尼动画泵（已有则空操作） */
	void ensurePump();
	/** @brief 停止动画泵 */
	void stopPump();

	GaugeProps gpParsed_;          ///< 解析原件（resolveThemeDefaults 以此重建，主题切换可跟随）
	GaugeProps gp_;                ///< 生效属性（主题解析后；绘制唯一入口）
	float visual_ = 0.0f;          ///< 视觉值（阻尼中间态；首帧直落目标）
	bool visualInit_ = false;      ///< 是否已初始化（首帧/禁动画直落）
	std::uint32_t pumpId_ = 0;     ///< 动画泵定时器 id（0 = 未运行）
};

/** @brief 自注册入口（App 在 register_kwikui_module 前调用；JS 工厂 Gauge 由此注入） */
void registerGaugeElement();
#endif // KWIK_EXT_GAUGE_INTERFACE_GAUGE_H
