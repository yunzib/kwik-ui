// ============================================================================
// gauge.cpp — Gauge 仪表盘扩展实现（测量 / 分层绘制 / 阻尼动画 / 主题 / 增量更新）
//
// 绘制全在 2D 录制域内完成：fillRing（SDF 弧带，渐变/端帽逐像素）、
// strokePath（刻度短线）、fillPath（指针多边形）、drawRoundedRect（hub）。
// 无 stencil/无离屏，走与内置 ProgressRing 同一套管线。
// ============================================================================

// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名
#include <string.h>


#include "kwik/ext/gauge/interface/gauge.h"

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/core/ring_geom.h"
#include "kwik/core/path.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/render/text/text_types.h"
#include "kwik/core/timer.h"
#include "kwik/element/typed_prop.h"
#include "kwik/core/props_compare.h"

#include "kwik/std_umbrella.h"

#include "kwik/compat.h"    // kwik::format（须在 import std 之后）
#if __cplusplus < 202002L
// PropsMembers<GaugeProps>（cxx17 成员表）：经典 TU 专属——快照头是经典
// include 链（内含 std 文本头），cxx26 模块 TU 文本 include 会把 std 声明
// 挂进模块与 import std 冲突，故 cxx26 臂不出现
#include "kwik/core/props_members_ext.gen.h"
#endif

namespace {

constexpr float kPi = 3.14159265358979323846f;

/** @brief 值域 → 默认小数位（0..10 用 1 位，更大值域取整） */
int autoDecimals(float range) {
	return range <= 10.0f ? 1 : 0;
}

/** @brief 数值格式化（运行时精度；非有限值归零） */
std::string formatNumber(float v, int decimals) {
	if (!std::isfinite(v)) v = 0.0f;
	decimals = std::clamp(decimals, 0, 4);
	return kwik::format("{:.{}f}", v, decimals);
}

/** @brief 线性插值颜色（沿弧固定渐变：tip 色按值比例预混，扫入时色标不漂移） */
Color lerpColor(const Color &a, const Color &b, float t) {
	auto mix = [t](std::uint8_t x, std::uint8_t y) {
		return static_cast<std::uint8_t>(std::lround(static_cast<float>(x) + (static_cast<float>(y) - x) * t));
	};
	return Color{mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), mix(a.a, b.a)};
}

/** @brief 文本布局宽度（TextRenderPipeline 同管线，与 Text 组件同字体） */
float measureText(const std::string &text, float fontSize) {
	if (text.empty()) return 0.0f;
	auto &pipe = TextRenderPipeline::instance();
	FontId fid = pipe.activeFont();
	if (fid == kInvalidFontId) fid = pipe.loadFont("");
	if (fid == kInvalidFontId) return 0.0f;
	TextLayoutConfig cfg;
	cfg.maxWidth = 1e10f;
	auto result = pipe.layoutText(text, fid, fontSize, cfg);
	return result ? result->totalWidth : 0.0f;
}

/** @brief 居中绘制单行文字（与 Chart 标签同口径） */
void drawTextAt(Graphics &g, const std::string &text, float cx, float cy, float fontSize, const Color &color) {
	if (text.empty()) return;
	auto &pipe = TextRenderPipeline::instance();
	FontId fid = pipe.activeFont();
	if (fid == kInvalidFontId) fid = pipe.loadFont("");
	if (fid == kInvalidFontId) return;
	TextLayoutConfig cfg;
	cfg.maxWidth = 1e10f;
	auto result = pipe.layoutText(text, fid, fontSize, cfg);
	if (!result || result->glyphs.empty()) return;
	pipe.ensureGlyphs(*result);
	g.save();
	g.translate(cx - result->totalWidth * 0.5f, cy - result->totalHeight * 0.5f);
	g.drawTextCached(result->glyphs, color);
	g.restore();
}

/**
 * @brief 指针多边形（四种造型，凸多边形 → 三角扇剖分 + 解析 AA 正确）
 *
 * 造型口径与旧 Chart gauge 一致：
 *   triangle      细长三角：针尖抵刻度，针尾半宽 0.05r 落于中心（hub 盖根）
 *   torpedo       圆底梭形：针尖 + 绕 hub 鼓出的圆弧底座（一体式无独立 hub）
 *   counterweight 配重尾针：针尖 + 穿出 hub 后方 needleTailRatio*r 的细尾
 *   blade         宽刀片梯形：针尖半宽 0.02r、根部 0.08r（距中心 0.18r）
 * cx/cy 为盘心；投影副本由调用方平移盘心后重复构建（路径坐标为绝对域）。
 */
Path buildNeedlePath(const GaugeProps &gp, float cx, float cy, float r, float rOut, float a) {
	const float ux = std::cos(a), uy = std::sin(a);    // 针向单位向量
	const float vx = -uy, vy = ux;                    // 针宽法向
	const float tip = rOut + 2.0f;                    // 针尖抵刻度内缘
	Path p;

	if (gp.needleStyle == "torpedo") {
		const float rb = std::max(gp.needleBaseRatio, 0.02f) * r;
		const float wb = 0.05f * r;
		const float beta = std::asin(std::min(1.0f, wb / rb));
		constexpr int N = 12;
		p.moveTo(cx + ux * tip, cy + uy * tip);
		for (int k = 0; k <= N; ++k) {
			const float ang = a + beta + (2.0f * kPi - 2.0f * beta) * (static_cast<float>(k) / N);
			p.lineTo(cx + std::cos(ang) * rb, cy + std::sin(ang) * rb);
		}
		p.closePath();
		return p;
	}

	if (gp.needleStyle == "counterweight") {
		const float wt = (gp.needleWidth > 0.0f ? gp.needleWidth : 0.018f) * r;
		const float tail = std::max(gp.needleTailRatio, 0.0f) * r;
		p.moveTo(cx + ux * tip, cy + uy * tip);
		p.lineTo(cx - ux * tail + vx * wt, cy - uy * tail + vy * wt);
		p.lineTo(cx - ux * tail - vx * wt, cy - uy * tail - vy * wt);
		p.closePath();
		return p;
	}

	if (gp.needleStyle == "blade") {
		const float wT = 0.02f * r, wB = 0.08f * r, baseAt = 0.18f * r;
		p.moveTo(cx + ux * tip - vx * wT, cy + uy * tip - vy * wT);
		p.lineTo(cx + ux * baseAt - vx * wB, cy + uy * baseAt - vy * wB);
		p.lineTo(cx + ux * baseAt + vx * wB, cy + uy * baseAt + vy * wB);
		p.lineTo(cx + ux * tip + vx * wT, cy + uy * tip + vy * wT);
		p.closePath();
		return p;
	}

	// triangle（默认）：针尖抵刻度，尾部半宽 0.05r 落于中心
	const float w = (gp.needleWidth > 0.0f ? gp.needleWidth : 0.05f) * r;
	p.moveTo(cx + ux * tip, cy + uy * tip);
	p.lineTo(cx + vx * w, cy + vy * w);
	p.lineTo(cx - vx * w, cy - vy * w);
	p.closePath();
	return p;
}

/**
 * @brief 指针 + hub 双环
 *
 * 投影：同一路径平移 (1.5, 2.5) 先填黑 35%（L1 质感——针浮于盘面）；
 * hub：深色 bezel（外圈 + 1px 高光描边）+ 针色内芯。torpedo 底座自带圆盘
 * → 不画独立 hub（与旧实现一致）。
 */
void drawNeedle(Graphics &g, const GaugeProps &gp, float cx, float cy, float r, float rOut, float a) {
	if (gp.needleShadow) {
		g.fillPath(buildNeedlePath(gp, cx + 1.5f, cy + 2.5f, r, rOut, a), Color{0, 0, 0, 45});
	}
	g.fillPath(buildNeedlePath(gp, cx, cy, r, rOut, a), gp.needleColor);

	if (gp.needleStyle == "torpedo") return;    // 一体式造型，无独立 hub

	const float hr = gp.hubRadius > 0.0f ? gp.hubRadius : 0.07f * r;
	const Rect bezel{cx - hr - 2.0f, cy - hr - 2.0f, (hr + 2.0f) * 2.0f, (hr + 2.0f) * 2.0f};
	g.drawRoundedRect(bezel, hr + 2.0f, gp.hubColor);
	g.drawRoundedRectStroke(bezel, hr + 2.0f, Color{255, 255, 255, 36}, 1.0f);
	g.drawRoundedRect(Rect{cx - hr, cy - hr, hr * 2.0f, hr * 2.0f}, hr, gp.needleColor);
}

}    // namespace

// ============================================================================
// 构造 / 析构
// ============================================================================
Gauge::Gauge(ViewProps vp, GaugeProps gp) : View(std::move(vp)), gp_(std::move(gp)) {
	gpParsed_ = gp_;    // 解析原件（resolveThemeDefaults 每次以此重建，主题切换可跟随）
}

Gauge::~Gauge() { stopPump(); }

// ============================================================================
// type — 扩展运行时 id（同名幂等；to_string 回读 "Gauge"）
// ============================================================================
ElementType Gauge::type() const {
	static ElementType id = registerExtensionType("Gauge");
	return id;
}

// ============================================================================
// applyGaugeProps — reconcile 增量覆盖（视觉值连续趋近新目标，不闪回）
//
//   rebuildTree 的兜底重建会以全等 props 重放本钩子：全等 → 仅标脏；
//   数据/样式变化 → 覆盖 props，animate 时保留 visual_ 做阻尼趋近
//   （高频 ref 更新视觉连续），!animate 时下一帧直落。
// ============================================================================
void Gauge::applyGaugeProps(const GaugeProps &gp) {
	gpParsed_ = gp;
	if (structPropsEqual(gp, gp_)) {    // 成员级全等（cxx26 splice / cxx17 PropsMembers 同语义）
		markDirty();
		return;
	}
	const float keepVisual = visual_;
	const bool keepInit = visualInit_;
	gp_ = gp;
	visual_ = keepVisual;      // 保留动画中间态（gp_ 覆盖不动视觉值）
	visualInit_ = keepInit;
	if (!gp_.animate) visualInit_ = false;    // 禁动画 → 下帧直落目标
	else if (visual_ != std::clamp(gp_.value, gp_.min, std::max(gp_.max, gp_.min + 1e-3f))) ensurePump();
	markDirty();
}

// ============================================================================
// resolveThemeDefaults — @token 解析 + 默认哨兵走主题语义色
//
//   以解析原件重建 gp_（主题运行时切换可跟随），仅保留运行期动态更新的
//   量程字段（value/min/max——ref 绑定链路），颜色/几何/文案全部回到
//   解析值后重解析 token。与 Chart 的 gaugeParsed_ 口径一致。
// ============================================================================
void Gauge::resolveThemeDefaults() {
	auto &t = theme();
	auto &tokens = props.themeTokens;

	const float keepValue = gp_.value;
	const float keepMin = gp_.min;
	const float keepMax = gp_.max;
	gp_ = gpParsed_;    // 解析原件重建
	gp_.value = keepValue;
	gp_.min = keepMin;
	gp_.max = keepMax;

	auto tok = [&](const char *key, Color &dst) {
		auto it = tokens.find(key);
		if (it != tokens.end()) {
			if (auto v = t.resolveToken(it->second)) dst = *v;
		}
	};

	// 默认哨兵 → 主题语义色（显式设成同值也会被主题化——与 Chart 约定一致）
	if (gp_.trackColor == Color{224, 228, 234, 255}) gp_.trackColor = t.colors.divider;
	if (gp_.labelColor == Color{96, 106, 120, 255}) gp_.labelColor = t.colors.onSurfaceVariant;
	if (gp_.titleColor == Color{96, 106, 120, 255}) gp_.titleColor = t.colors.onSurfaceVariant;
	if (gp_.detailColor == Color{32, 38, 46, 255}) gp_.detailColor = t.colors.onSurface;
	if (gp_.indicatorColor == Color{33, 150, 243, 255}) gp_.indicatorColor = t.colors.primary;

	// token 优先于哨兵兜底
	tok("trackColor", gp_.trackColor);
	tok("tickColor", gp_.tickColor);
	tok("labelColor", gp_.labelColor);
	tok("indicatorColor", gp_.indicatorColor);
	tok("needleColor", gp_.needleColor);
	tok("hubColor", gp_.hubColor);
	tok("detailColor", gp_.detailColor);
	tok("titleColor", gp_.titleColor);

	// 单色口径：终点色未显式指定（仍为默认蓝）→ 跟随起点色
	if (gp_.indicatorColor2 == Color{33, 150, 243, 255}) gp_.indicatorColor2 = gp_.indicatorColor;
	else tok("indicatorColor2", gp_.indicatorColor2);
}

// ============================================================================
// onMeasure — 默认 220×220 正方形（显式宽高优先）
// ============================================================================
Size Gauge::onMeasure(Constraints constraints) {
	// 默认 220×220；显式 px / widthPct-heightPct（基准父 content）/ min-max 钳制
	float w = props.width.value_or(220.0f);
	float h = props.height.value_or(220.0f);
	if (props.widthPct.has_value() && constraints.maxWidth < Constraints::INF)
		w = constraints.maxWidth * *props.widthPct;
	if (props.heightPct.has_value() && constraints.maxHeight < Constraints::INF)
		h = constraints.maxHeight * *props.heightPct;
	return constraints.constrain(applySizeLimits(props, {w, h}));
}

// ============================================================================
// onDraw — 分层绘制（见 gauge.cppm 文件头分层表）
// ============================================================================
void Gauge::onDraw(Graphics &graphics) {
	View::onDraw(graphics);
	graphics.save();    // 新录制域（增量帧祖先 noop 透传需隔离）

	const float l = frame.x + props.padding.left;
	const float t = frame.y + props.padding.top;
	const float w = frame.width - props.padding.horizontal();
	const float h = frame.height - props.padding.vertical();
	if (w < 8.0f || h < 8.0f) {
		graphics.restore();
		return;
	}

	// ── 量程与阻尼推进（首帧直落；之后每帧趋近剩余差值的 damping 比例）──
	float minV = gp_.min;
	float maxV = gp_.max;
	if (!(maxV > minV)) maxV = minV + 1.0f;
	float target = std::isfinite(gp_.value) ? gp_.value : minV;
	target = std::clamp(target, minV, maxV);

	if (!visualInit_) {
		visual_ = target;
		visualInit_ = true;
	} else if (gp_.animate) {
		const float k = std::clamp(gp_.damping, 0.02f, 1.0f);
		visual_ += (target - visual_) * k;
		if (std::abs(target - visual_) <= (maxV - minV) * 1e-4f) visual_ = target;
	} else {
		visual_ = target;
	}
	if (visual_ != target) ensurePump();    // 未收敛 → 定时器在绘制外拉起下一帧
	else stopPump();

	// ── 几何：半径预算扣除盘外刻度标签带 ──
	const RingCenter c = ringCenterOf(l, t, w, h);
	const bool labelsOn = gp_.ticks > 0 && gp_.labelEvery > 0;
	const float labelFs = gp_.tickFontSize > 0.0f ? gp_.tickFontSize : std::clamp(c.r * 0.075f, 9.0f, 14.0f);
	float reserve = 6.0f;
	if (labelsOn) reserve = std::max(reserve, gp_.tickLabelOffset + labelFs * 0.62f);
	float r = c.r - reserve;
	if (r < c.r * 0.4f) r = c.r * 0.4f;    // 小尺寸兜底：盘面优先（标签允许出界裁切）
	if (r < 6.0f) {
		graphics.restore();
		return;
	}

	const float rOut = r * gp_.outerRatio;
	const RingBand track = ringBandByRatio(r, gp_.trackRatio, gp_.outerRatio);
	if (track.halfW < 0.5f) {
		graphics.restore();
		return;
	}

	const float aStart = ringAngleOf(minV, minV, maxV, gp_.startAngle, gp_.sweep);
	const float aEnd = ringAngleOf(maxV, minV, maxV, gp_.startAngle, gp_.sweep);
	const float aVal = ringAngleOf(visual_, minV, maxV, gp_.startAngle, gp_.sweep);
	auto angleOf = [&](float v) { return ringAngleOf(v, minV, maxV, gp_.startAngle, gp_.sweep); };

	// ── ① 底槽轨道（全扫角平头，两端径向平切 + 1px 软边 AA）──
	graphics.fillRing(c.cx, c.cy, track.midR, track.halfW, aStart, aEnd, gp_.trackColor, gp_.trackColor, false);

	// ── ② 立体倒角：外缘高光 + 内缘阴影（细弧，上下微偏移模拟单向光）──
	if (gp_.bevel && track.halfW > 2.0f) {
		const Color hi{255, 255, 255, 26};
		graphics.fillRing(c.cx, c.cy - track.halfW * 0.08f, track.midR + track.halfW * 0.58f,
		                  track.halfW * 0.20f, aStart, aEnd, hi, hi, false);
		const Color sh{0, 0, 0, 28};
		graphics.fillRing(c.cx, c.cy + track.halfW * 0.08f, track.midR - track.halfW * 0.60f,
		                  track.halfW * 0.20f, aStart, aEnd, sh, sh, false);
	}

	// ── ③ 阈值分段：轨道外侧 38% 带内铺色（段间共角 → 1px 软边无缝）──
	const bool hasZones = !gp_.segments.empty();
	if (hasZones) {
		float prev = minV;
		for (const auto &seg : gp_.segments) {
			const float cur = std::clamp(seg.value, minV, maxV);
			if (cur > prev && seg.color.isVisible()) {
				graphics.fillRing(c.cx, c.cy, track.midR + track.halfW * 0.55f, track.halfW * 0.38f,
				                  angleOf(prev), angleOf(cur), seg.color, seg.color, false);
			}
			prev = std::max(prev, cur);
		}
	}

	// ── ④ 刻度与标签（盘外：主刻度 2px、次刻度 1px 半长；标签在 rOut+tickLabelOffset 环）──
	if (gp_.ticks > 0) {
		const int minors = std::clamp(gp_.minorTicks, 0, 10);
		const float r1 = rOut + gp_.tickInnerOffset;
		if (minors > 0) {
			const int total = gp_.ticks * (minors + 1);
			const Color mc{gp_.tickColor.r, gp_.tickColor.g, gp_.tickColor.b, 120};
			for (int i = 0; i <= total; ++i) {
				if (i % (minors + 1) == 0) continue;    // 主刻度位跳过
				const float a = aStart + (aEnd - aStart) * static_cast<float>(i) / total;
				const float r2 = r1 + gp_.tickLength * 0.5f;
				Path tick;
				tick.moveTo(c.cx + std::cos(a) * r1, c.cy + std::sin(a) * r1);
				tick.lineTo(c.cx + std::cos(a) * r2, c.cy + std::sin(a) * r2);
				graphics.strokePath(tick, mc, 1.0f);
			}
		}

		const int dec = gp_.labelDecimals >= 0 ? std::clamp(gp_.labelDecimals, 0, 4) : autoDecimals(maxV - minV);
		for (int i = 0; i <= gp_.ticks; ++i) {
			const float a = aStart + (aEnd - aStart) * static_cast<float>(i) / gp_.ticks;
			const float r2 = r1 + gp_.tickLength;
			Path tick;
			tick.moveTo(c.cx + std::cos(a) * r1, c.cy + std::sin(a) * r1);
			tick.lineTo(c.cx + std::cos(a) * r2, c.cy + std::sin(a) * r2);
			graphics.strokePath(tick, gp_.tickColor, 2.0f);

			if (labelsOn && i % gp_.labelEvery == 0) {
				const float v = minV + (maxV - minV) * static_cast<float>(i) / gp_.ticks;
				const float lr = rOut + gp_.tickLabelOffset;
				drawTextAt(graphics, formatNumber(v, dec), c.cx + std::cos(a) * lr, c.cy + std::sin(a) * lr,
				           labelFs, gp_.labelColor);
			}
		}
	}

	// ── ⑤ 指示：指针 或 弧（固定角度渐变：tip 色按值比例预混，色标不随扫入漂移）──
	if (gp_.pointer) {
		drawNeedle(graphics, gp_, c.cx, c.cy, r, rOut, aVal);
	} else if (aVal - aStart > 1e-4f) {
		const float span = aEnd - aStart;
		const float ratio = std::abs(span) > 1e-6f ? (aVal - aStart) / span : 1.0f;
		const Color tip = lerpColor(gp_.indicatorColor, gp_.indicatorColor2, std::clamp(ratio, 0.0f, 1.0f));
		// 有分段 → 指示弧走内侧 42% 带（外带让给分段色区）；无分段 → 居中厚弧
		const float indMid = hasZones ? track.midR - track.halfW * 0.40f : track.midR;
		const float indHalfW = hasZones ? std::min(r * gp_.innerRatio * 0.5f, track.halfW * 0.42f)
		                                : std::min(r * gp_.innerRatio * 0.5f, track.halfW * 0.85f);
		if (indHalfW > 0.5f) {
			graphics.fillRing(c.cx, c.cy, indMid, indHalfW, aStart, aVal, gp_.indicatorColor, tip, true);
		}
	}

	// ── ⑥ 中心读数（值大号 + 单位小号同行）──
	if (gp_.detail) {
		const float fs = gp_.detailFontSize > 0.0f ? gp_.detailFontSize : std::clamp(r * 0.16f, 11.0f, 44.0f);
		const int dec = gp_.detailDecimals >= 0 ? std::clamp(gp_.detailDecimals, 0, 4) : autoDecimals(maxV - minV);
		const Color dc = gp_.detailColor.isVisible() ? gp_.detailColor : gp_.labelColor;
		float dy = c.cy + gp_.detailOffsetY;
		if (gp_.pointer && gp_.detailOffsetY == 0.0f) {
			const float hr = gp_.hubRadius > 0.0f ? gp_.hubRadius : 0.07f * r;
			dy = c.cy + hr + fs * 0.95f;    // 指针模式自动下沉避让针体/hub
		}
		const std::string val = formatNumber(visual_, dec);
		const float unitFs = fs * 0.52f;
		const float vw = measureText(val, fs);
		const float uw = gp_.detailUnit.empty() ? 0.0f : measureText(gp_.detailUnit, unitFs);
		const float gap = uw > 0.0f ? fs * 0.12f : 0.0f;
		const float left = c.cx - (vw + gap + uw) * 0.5f;
		drawTextAt(graphics, val, left + vw * 0.5f, dy, fs, dc);
		if (uw > 0.0f) {
			drawTextAt(graphics, gp_.detailUnit, left + vw + gap + uw * 0.5f, dy + fs * 0.18f, unitFs, dc);
		}
	}

	// ── ⑦ 标题：缺口区（盘心下方；270° 表正落在缺口内缘）──
	if (!gp_.title.empty()) {
		const float tfs = gp_.titleFontSize > 0.0f ? gp_.titleFontSize : std::clamp(r * 0.085f, 9.0f, 18.0f);
		drawTextAt(graphics, gp_.title, c.cx, c.cy + r * 0.72f, tfs, gp_.titleColor);
	}

	graphics.restore();
}

// ============================================================================
// 动画泵 — CoreTimer 绘制外驱动（回调里 markDirty 才能存活 draw 尾部 clearDirty）
// ============================================================================
void Gauge::ensurePump() {
	if (pumpId_ != 0) return;
	pumpId_ = CoreTimer::setInterval(16, [this]() {
		float minV = gp_.min;
		float maxV = gp_.max;
		if (!(maxV > minV)) maxV = minV + 1.0f;
		float target = std::isfinite(gp_.value) ? gp_.value : minV;
		target = std::clamp(target, minV, maxV);
		if (std::abs(target - visual_) <= (maxV - minV) * 1e-4f) {
			stopPump();
			markDirty();    // 收尾帧：把趋近终值画完整
			return;
		}
		markDirty();
	});
}

void Gauge::stopPump() {
	if (pumpId_ != 0) {
		CoreTimer::clear(pumpId_);
		pumpId_ = 0;
	}
}

// ============================================================================
// getProperty — getProp("gaugeId", "value") 支持
// ============================================================================
std::string Gauge::getProperty(const char *name) const {
	if (strcmp(name, "value") == 0) return std::to_string(gp_.value);
	if (strcmp(name, "min") == 0) return std::to_string(gp_.min);
	if (strcmp(name, "max") == 0) return std::to_string(gp_.max);
	if (strcmp(name, "title") == 0) return gp_.title;
	return View::getProperty(name);
}

// ============================================================================
// setPropertyTyped — 类型安全增量更新（ref 绑定链路）
// ============================================================================
bool Gauge::setPropertyTyped(const char *name, const TypedProp &value) {
	if (strcmp(name, "value") == 0) {
		auto v = typedToFloat(value);
		if (!v) return false;
		gp_.value = *v;
		gpParsed_.value = *v;
		if (gp_.animate) ensurePump();    // 视觉值阻尼趋近（不跳变）
		markDirty();
		return true;
	}
	if (strcmp(name, "min") == 0 || strcmp(name, "max") == 0) {
		auto v = typedToFloat(value);
		if (!v) return false;
		if (strcmp(name, "min") == 0) {
			gp_.min = *v;
			gpParsed_.min = *v;
		} else {
			gp_.max = *v;
			gpParsed_.max = *v;
		}
		markDirty();
		return true;
	}
	if (strcmp(name, "trackColor") == 0 || strcmp(name, "indicatorColor") == 0
	    || strcmp(name, "indicatorColor2") == 0 || strcmp(name, "needleColor") == 0) {
		auto *c = std::get_if<Color>(&value);
		if (!c) return false;
		if (strcmp(name, "trackColor") == 0) {
			gp_.trackColor = *c;
			gpParsed_.trackColor = *c;
		} else if (strcmp(name, "indicatorColor") == 0) {
			gp_.indicatorColor = *c;
			gpParsed_.indicatorColor = *c;
		} else if (strcmp(name, "indicatorColor2") == 0) {
			gp_.indicatorColor2 = *c;
			gpParsed_.indicatorColor2 = *c;
		} else {
			gp_.needleColor = *c;
			gpParsed_.needleColor = *c;
		}
		markDirty();
		return true;
	}
	return View::setPropertyTyped(name, value);
}
