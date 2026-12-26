// ============================================================================
// progressbar.cpp — ProgressBar 进度条控件
//
// 视觉: 水平圆角轨道 + 激活填充段
// 交互: 无（只读展示组件）
// ============================================================================

// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>


#include "kwik/element/progressbar.h"

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/props_compare.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"
#include "kwik/render/command.h"
#include "kwik/element/typed_prop.h"
#include "kwik/core/binding.h"

#include "kwik/std_umbrella.h"

// ============================================================================
// onMeasure — 尺寸测量
//
// 高度 = trackHeight + padding.vertical()
// 宽度 = 父布局约束最大值（若无显式 width）
// ============================================================================
Size ProgressBar::onMeasure(Constraints constraints) {
    float w = constraints.maxWidth;
    float h = pp_.trackHeight + props.padding.vertical();
    if (props.width.has_value()) w = *props.width;
    if (props.height.has_value()) h = *props.height;
    return constraints.constrain({w, h});
}

// ============================================================================
// onDraw — 绘制轨道 + 激活填充段
//
// ① 轨道背景 (trackColor 圆角矩形)
// ② 按 ratio 裁剪填充段 (color 圆角矩形)
// ============================================================================
void ProgressBar::onDraw(Graphics &graphics) {
    View::onDraw(graphics);

    float contentTop = props.padding.top;
    float contentH = frame.height - props.padding.vertical();
    float trackY = frame.y + contentTop + (contentH - pp_.trackHeight) * 0.5f;
    float trackL = frame.x + props.padding.left;
    float trackR = frame.x + frame.width - props.padding.right;
    float trackW = trackR - trackL;
    float trackRadius = pp_.trackHeight * 0.5f;

    if (trackW <= 1e-4f) return;

    Rect trackRect{trackL, trackY, trackW, pp_.trackHeight};

    // ① 轨道背景
    graphics.drawRoundedRect(trackRect, trackRadius, pp_.trackColor);

    // ② 激活填充段（按 ratio 裁剪）
    float fillRatio = std::clamp(ratio(), 0.0f, 1.0f);
    if (fillRatio > 1e-4f) {
        float fillW = trackW * fillRatio;
        Rect fillRect{trackL, trackY, fillW, pp_.trackHeight};
        graphics.clipRoundedRect(fillRect, trackRadius);
        graphics.drawRoundedRect(trackRect, trackRadius, pp_.color);
        graphics.resetClip();
    }
}

// ============================================================================
// getProperty — getProp("progressId", "value") 支持
// ============================================================================
std::string ProgressBar::getProperty(const char *name) const {
    if (strcmp(name, "value") == 0) { return std::to_string(pp_.value); }
    if (strcmp(name, "min") == 0) { return std::to_string(pp_.min); }
    if (strcmp(name, "max") == 0) { return std::to_string(pp_.max); }
    return View::getProperty(name);
}



// ============================================================================
// setPropertyTyped — 类型安全增量更新
// ============================================================================
bool ProgressBar::setPropertyTyped(const char *name, const TypedProp &value) {
	if (strcmp(name, "value") == 0) {
		auto v = typedToFloat(value);
		if (!v) { return false; }
		pp_.value = *v;
		markDirty();
		return true;
	}
	// min / max：自旧字符串版平移（typed 原缺失）
	if (strcmp(name, "min") == 0 || strcmp(name, "max") == 0) {
		auto v = typedToFloat(value);
		if (!v) { return false; }
		if (strcmp(name, "min") == 0) { pp_.min = *v; }
		else { pp_.max = *v; }
		markDirty();
		return true;
	}
	return View::setPropertyTyped(name, value);
}

// ============================================================================
// applyProgressBarProps — reconcile 属性覆盖（value 受控回写门）
// ============================================================================
void ProgressBar::applyProgressBarProps(ProgressBarProps pp) {
	// P1a：按上轮解析原件比对——主题回填色不参与零动作判定
	const bool sameParsed = structPropsEqual(pp, lastParsedProps_);
	lastParsedProps_ = pp;
	// 门控判据与基准更新须先于覆盖（基准取本次解析值，运行值取覆盖前 pp_）
	bool valueFresh = (pp.value != lastParsedValue_);
	lastParsedValue_ = pp.value;
	if (sameParsed) {
		// 解析原件未变：还原两色哨兵/字面色供 resolveThemeDefaults 重放，
		// 保留 setProp 的运行 value/min/max
		pp_.color = pp.color;
		pp_.trackColor = pp.trackColor;
		return;
	}
	float runtime = pp_.value;    // 命令式运行值（setProp 写入；须在覆盖前捕获）
	pp_ = std::move(pp);
	if (!valueFresh) { pp_.value = runtime; }    // 未声明新 value：保留运行值（门关路径）
	markDirty();
	requestLayout();
}

void ProgressBar::resolveThemeDefaults() {
    auto& t = theme();
    auto& tokens = props.themeTokens;
    auto c = [&](const std::string& p, Color& v) {
        auto it = tokens.find(p);
        if (it != tokens.end() && t.resolveToken(it->second)) { v = *t.resolveToken(it->second); return true; }
        return false;
    };
    if (!c("color", pp_.color))
        if (pp_.color.isTransparent())
            pp_.color = t.colors.primary;
    if (!c("trackColor", pp_.trackColor))
        if (pp_.trackColor.isTransparent())
            pp_.trackColor = t.colors.surfaceVariant;
}
