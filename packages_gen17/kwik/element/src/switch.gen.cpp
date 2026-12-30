// ============================================================================
// switch.cpp — Switch 切换开关控件
//
// 视觉: 水平圆角轨道 + 圆形滑块，选中 / 未选中两种状态
// 交互: Tap 切换 checked，不响应拖拽 / 键盘
// 事件: 通过 DispatchEvent 统一事件系统
// ============================================================================

// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>


#include "kwik/element/switch.h"

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/props_compare.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"
#include "kwik/render/command.h"
#include "kwik/core/binding.h"
#include "kwik/element/typed_prop.h"
#include "kwik/event/event.h"
#include "kwik/core/log.h"

#include "kwik/std_umbrella.h"

// ============================================================================
// thumbCenterX — 计算滑块中心 x 坐标（相对 frame.x）
// ============================================================================
float Switch::thumbCenterX() const {
    float thumbR = sp_.thumbSize * 0.5f;
    // 滑块内缩 = 轨道与滑块半径差：滑块圆与胶囊端部同心，端部圆弧可见；
    // 此前 0 内缩让滑块边缘与轨道边缘重合，白滑块盖住端部 + AA 呈"右侧被裁"
    float thumbPad = std::max(0.0f, (sp_.trackHeight - sp_.thumbSize) * 0.5f);
    float leftBound  = props.padding.left + thumbR + thumbPad;
    float rightBound = frame.width - props.padding.right - thumbR - thumbPad;
    if (rightBound <= leftBound) return (leftBound + rightBound) * 0.5f;
    return sp_.checked ? rightBound : leftBound;
}

// ============================================================================
// onMeasure — 尺寸测量
//
// 高度 = max(trackHeight, thumbSize) + padding.vertical()
// 宽度 = 父布局约束最大值（若无显式 width）
// 自然宽度 = 固定 48px（主流 UI 惯例）
// ============================================================================
Size Switch::onMeasure(Constraints constraints) {
    float naturalW = 48.0f;
    float w = std::min(constraints.maxWidth, naturalW);
    float h = std::max(sp_.trackHeight, sp_.thumbSize) + props.padding.vertical();
    if (props.width.has_value()) w = *props.width;
    if (props.height.has_value()) h = *props.height;
    return constraints.constrain({w, h});
}

// ============================================================================
// setChecked — 设置选中状态 + 标记重绘
// ============================================================================
void Switch::setChecked(bool val) {
    if (sp_.checked == val) return;
    sp_.checked = val;
    markDirty();
}

// ============================================================================
// applySwitchProps — reconcile 属性覆盖（checked 受控回写门）
// ============================================================================
void Switch::applySwitchProps(SwitchProps sp) {
	// P1a：按上轮解析原件比对——主题回填色不参与零动作判定
	const bool sameParsed = structPropsEqual(sp, lastParsedProps_);
	lastParsedProps_ = sp;
	// 门控判据与基准更新须先于覆盖（基准取本次解析值，运行值取覆盖前 sp_）
	bool checkedFresh = (sp.checked != lastParsedChecked_);
	lastParsedChecked_ = sp.checked;
	if (sameParsed) {
		// 解析原件未变：还原三色哨兵/字面色供 resolveThemeDefaults 重放，
		// 保留点击/setProp 的运行 checked
		sp_.checkedColor = sp.checkedColor;
		sp_.uncheckedColor = sp.uncheckedColor;
		sp_.thumbColor = sp.thumbColor;
		return;
	}
	bool runtime = sp_.checked;       // 命令式运行值（点击/setProp 写入；须在覆盖前捕获）
	sp_ = std::move(sp);
	if (!checkedFresh) { sp_.checked = runtime; }    // 未声明新 checked：保留运行值（门关路径）
	markDirty();
	requestLayout();
}

// ============================================================================
// onDraw — 绘制轨道 + 滑块
//
// ① 轨道背景 (checkedColor / uncheckedColor 圆角矩形)
// ② 滑块 (thumbColor 圆形)
// ③ 滑块阴影
// ============================================================================
void Switch::onDraw(Graphics &graphics) {
    View::onDraw(graphics);

    float contentH = frame.height - props.padding.vertical();
    float trackH = sp_.trackHeight;
    float trackY = frame.y + props.padding.top + (contentH - trackH) * 0.5f;
    float trackL = frame.x + props.padding.left;
    float trackR = frame.x + frame.width - props.padding.right;
    float trackW = trackR - trackL;
    float trackRadius = trackH * 0.5f;

    Rect trackRect{trackL, trackY, trackW, trackH};

    // ① 胶囊形轨道背景（默认 hover/pressed 色阶反馈；通用样式由 View::onDraw 叠加）
    Color trackColor = sp_.checked ? sp_.checkedColor : sp_.uncheckedColor;
    if (isInteractionPressed())
        trackColor = interactionTone(trackColor, 0.80f);
    else if (isInteractionHovered())
        trackColor = interactionTone(trackColor, 0.90f);
    graphics.drawRoundedRect(trackRect, trackRadius, trackColor);

    // ② 滑块（圆形，在轨道内滑动）
    float thumbR = sp_.thumbSize * 0.5f;
    float cx = frame.x + thumbCenterX();
    float cy = frame.y + props.padding.top + contentH * 0.5f;
    Rect thumbRect{cx - thumbR, cy - thumbR, sp_.thumbSize, sp_.thumbSize};

    // 滑块阴影
    graphics.drawShadow(thumbRect, thumbR, {0.0f, 1.0f, 3.0f, Color{0, 0, 0, 50}});

    // 滑块填充：显式 thumbColor 直用；未显式指定时按状态/主题推导：
    // 选中态 onPrimary（亮色白/暗色深）；未选中态亮色 surface（白）/暗色 onSurface（浅）。
    Color thumbColor = sp_.thumbColor;
    if (thumbColorAuto_) {
        const auto &t = theme();
        thumbColor = sp_.checked ? t.colors.onPrimary : (t.isDark ? t.colors.onSurface : t.colors.surface);
    }
    graphics.drawRoundedRect(thumbRect, thumbR, thumbColor);
}

// ============================================================================
// toggle — 开关翻转（Tap 与键盘激活共用；绑定回写 + onChange）
// ============================================================================
bool Switch::toggle() {
    setChecked(!sp_.checked);

    // ① 双向绑定：自动更新 State
    if (binding_) binding_->setBool(bindKey_, sp_.checked);

    // ② 显式 onChange 回调（向下兼容）, JS 侧收到 { checked: bool }
    if (handlers.onChange) { handlers.onChange(ChangeArgs{TypedProp{sp_.checked}}); }
    return true;
}

// ============================================================================
// onEvent — Tap 切换 checked + 双向绑定 + 触发 onChange
//
// 事件通过 DispatchEvent 统一事件系统分发。
// ============================================================================
bool Switch::onEvent(const DispatchEvent &event) {
    if (!isEnabled() && event.type != DispatchEvent::Type::FocusLost) return false;
    updateInteractionState(event);    // 统一 hover/pressed（Tap 提前返回不丢状态）
    if (event.type == DispatchEvent::Type::Tap) return toggle();
    return View::onEvent(event);
}

/// 键盘激活（Enter/Space）：与点击同语义
bool Switch::keyboardActivate() { return toggle(); }

/// 统一焦点环贴胶囊轨道外缘（默认 borderRadius=0 会画成矩形框）
float Switch::focusRingRadius() const {
    return std::max(0.0f, std::min(frame.width - 2.0f, frame.height - 2.0f) * 0.5f);
}

// ============================================================================
// getProperty — getProp("switchId", "checked") 支持
// ============================================================================
std::string Switch::getProperty(const char *name) const {
    if (strcmp(name, "checked") == 0) { return sp_.checked ? "true" : "false"; }
    return View::getProperty(name);
}



// ============================================================================
// setPropertyTyped — 类型安全增量更新
// ============================================================================
bool Switch::setPropertyTyped(const char *name, const TypedProp &value) {
	if (strcmp(name, "checked") == 0) {
		auto b = typedToBool(value);      // 兼容 "1"/"0"（原字符串版语义）
		if (!b) { return false; }
		setChecked(*b);
		return true;
	}
	return View::setPropertyTyped(name, value);
}


void Switch::resolveThemeDefaults() {
    auto& t = theme();
    auto& tokens = props.themeTokens;
    auto c = [&](const std::string& p, Color& v) {
        auto it = tokens.find(p);
        if (it != tokens.end() && t.resolveToken(it->second)) { v = *t.resolveToken(it->second); return true; }
        return false;
    };
    if (!c("checkedColor", sp_.checkedColor))
        if (sp_.checkedColor.isTransparent())
            sp_.checkedColor = t.colors.primary;
    if (!c("uncheckedColor", sp_.uncheckedColor))
        if (sp_.uncheckedColor.isTransparent())
            sp_.uncheckedColor = t.colors.outline;    // 亮色主题不再用近白 surfaceVariant（关态轨道可见）
    if (!c("thumbColor", sp_.thumbColor)) {
        if (sp_.thumbColor.isTransparent()) {
            sp_.thumbColor = t.colors.onSurface;
            thumbColorAuto_ = true;
        } else {
            thumbColorAuto_ = false;
        }
    } else {
        thumbColorAuto_ = false;
    }
}
