// ============================================================================
// radiobutton.cpp — RadioButton 控件实现
//
// 视觉: 外圆圈 + 选中时内圆点 + 右侧文字标签
// 交互: Tap 切换 checked → 触发 onChange 回调
// 文字: 通过 TextRenderPipeline 排版渲染
// 事件: 通过 DispatchEvent 统一事件系统
// ============================================================================

// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>
#include "kwik/element/radiobutton.h"

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/event/event.h"

#include "kwik/std_umbrella.h"

// ============================================================================
// onMeasure — 测量尺寸（TextRenderPipeline 排版）
// ============================================================================
Size RadioButton::onMeasure(Constraints constraints) {
    float w = radio_.radioSize + radio_.textSpacing;
    float h = radio_.radioSize;
    if (!text_.text.empty()) {
        auto &pipe = TextRenderPipeline::instance();
        FontId fid = pipe.loadFont(text_.fontFamily);
        if (fid == kInvalidFontId) fid = pipe.activeFont();
        TextLayoutConfig cfg;
        cfg.maxWidth = constraints.maxWidth;
        cfg.fontWeight = static_cast<int>(text_.fontWeight);    // 真实字重/样式选面
        cfg.fontStyle = static_cast<int>(text_.fontStyle);

        if (!layoutResult_ || !layoutResult_->matchesKey(text_.text, fid, text_.fontSize, cfg)) {
            layoutResult_ = pipe.layoutText(text_.text, fid, text_.fontSize, cfg);
        }

        if (layoutResult_) {
            w += layoutResult_->totalWidth;
            h = std::max(h, layoutResult_->totalHeight);
        }
    }
    w += props.padding.horizontal();
    h += props.padding.vertical();
    if (props.width.has_value()) w = *props.width;
    if (props.height.has_value()) h = *props.height;
    return constraints.constrain({w, h});
}

// ============================================================================
// setChecked — 选中状态切换 (含同组互斥)
// ============================================================================
void RadioButton::setChecked(bool val) {
    if (radio_.checked == val) return;
    radio_.checked = val;
    markDirty();
    if (val && !radio_.group.empty() && parent()) {
        for (auto &child : parent()->children) {
            if (child.get() == this) continue;
            if (child->type() != ElementType::RadioButton) continue;
            auto *other = static_cast<RadioButton *>(child.get());
            if (other->radio_.group == radio_.group && other->radio_.checked) {
                other->radio_.checked = false;
                other->markDirty();
            }
        }
    }
}

// ============================================================================
// select — 选中（Tap 与键盘激活共用；已选中保持，不可取消）
// ============================================================================
bool RadioButton::select() {
    // radio 语义：点击已选中项保持选中（不可取消——否则组内全空，
    // 且与 RadioGroup::selected 回填互相打架）
    if (!radio_.checked) {
        setChecked(true);
        // JS 侧收到 { checked: bool }（此时必为 true）
        if (handlers.onChange) {
            handlers.onChange(ChangeArgs{TypedProp{radio_.checked}});
        }
    }
    // 已消费不冒泡（祖先 onClick 不再双触发）；所属 RadioGroup 经
    // onDescendantTapConsumed 通知同步组选中（不再依赖 Tap 冒泡）
    return true;
}

// ============================================================================
// onEvent — Tap 切换选中 + 触发 onChange
// ============================================================================
bool RadioButton::onEvent(const DispatchEvent &event) {
    if (!isEnabled() && event.type != DispatchEvent::Type::FocusLost) return false;
    updateInteractionState(event);    // 统一 hover/pressed（Tap 提前返回不丢状态）
    if (event.type == DispatchEvent::Type::Tap) return select();
    return View::onEvent(event);
}

/// 键盘激活（Enter/Space）：与点击同语义
bool RadioButton::keyboardActivate() { return select(); }

// ============================================================================
// onDraw — 绘制外圈 + 内圆点 + 文字
//
// 使用 TextRenderPipeline 排版文字并通过 submitGlyphBatch 提交字形批次。
// 外层 save/restore 保证变换/透明度不影响兄弟控件。
// ============================================================================
void RadioButton::onDraw(Graphics &graphics) {
    graphics.save();    // transform/opacity 由 View::encodeList 统一应用

    // 基类背景 + 统一交互态（显式 hover/pressed 背景覆盖 + 默认态层）
    Color baseBg = interactionBackground(props.background);
    if (baseBg.isVisible()) { graphics.drawRoundedRect(frame, props.borderRadius, baseBg); }
    drawStateLayer(graphics);

    float contentH = frame.height - props.padding.vertical();
    float circleX = frame.x + props.padding.left;
    float circleY = frame.y + props.padding.top + (contentH - radio_.radioSize) * 0.5f;

    // ① 外圈填充（主题表面色，暗色主题不刺眼）
    Rect outerRect{circleX, circleY, radio_.radioSize, radio_.radioSize};
    graphics.drawRoundedRect(outerRect, radio_.radioSize * 0.5f, theme().colors.surface);
    // ② 外圈 stroke
    Color ringColor = radio_.checked ? radio_.checkedColor : radio_.uncheckedColor;
    graphics.drawRoundedRectStroke(outerRect, radio_.radioSize * 0.5f, ringColor, radio_.ringWidth);
    // ③ 内圆点 (仅选中)
    if (radio_.checked) {
        float dotOffset = (radio_.radioSize - radio_.dotSize) * 0.5f;
        Rect dotRect{circleX + dotOffset, circleY + dotOffset, radio_.dotSize, radio_.dotSize};
        graphics.drawRoundedRect(dotRect, radio_.dotSize * 0.5f, radio_.dotColor);
    }

    // ④ 文字标签（TextRenderPipeline）
    if (!text_.text.empty() && layoutResult_ && !layoutResult_->glyphs.empty()) {
        auto &pipe = TextRenderPipeline::instance();
        pipe.ensureGlyphs(*layoutResult_);
        float textX = circleX + radio_.radioSize + radio_.textSpacing;
        float textY = circleY + radio_.radioSize * 0.5f - layoutResult_->totalHeight * 0.5f;
        // [改] GlyphDrawData batch → drawTextCached
        graphics.save();
        graphics.translate(textX, textY);
        graphics.drawTextCached(layoutResult_->glyphs, text_.textColor);
        graphics.restore();
    }

    // 子控件
    for (auto &child : children) { child->draw(graphics); }
    graphics.restore();
}

// ============================================================================
// getProperty — 供 RadioGroup::onEvent 跨模块访问子项属性
//
// RadioGroup 通过 View::getProperty 读取 RadioButton 的
// checked 和 value，无需打破模块边界进行 static_cast。
// ============================================================================
std::string RadioButton::getProperty(const char *name) const {
    if (strcmp(name, "checked") == 0) { return radio_.checked ? "true" : "false"; }
    if (strcmp(name, "value") == 0) { return radio_.value; }
    if (strcmp(name, "fontFamily") == 0) return text_.fontFamily;
    if (strcmp(name, "fontWeight") == 0) return fontWeightName(text_.fontWeight);
    if (strcmp(name, "fontStyle") == 0) return fontStyleName(text_.fontStyle);
    return View::getProperty(name);
}

// ============================================================================
// setPropertyTyped — 属性写入唯一入口（checked）
// RadioGroup 联动经 View::setProperty 包装到达此处（radio_group.cpp:30/86/111）
// ============================================================================
bool RadioButton::setPropertyTyped(const char *name, const TypedProp &value) {
	if (strcmp(name, "checked") == 0) {
		auto b = typedToBool(value);
		if (!b) { return false; }
		setChecked(*b);
		return true;
	}
	// 字体运行时映射：fontFamily / fontWeight 9 档 / fontStyle
	if (strcmp(name, "fontFamily") == 0) {
		if (auto *s = std::get_if<std::string>(&value)) {
			text_.fontFamily = *s;
			layoutResult_.reset();
			markDirty();
			requestLayout();
			return true;
		}
		return false;
	}
	if (strcmp(name, "fontWeight") == 0) {
		FontWeight nw = FontWeight::Normal;
		bool ok = false;
		if (auto *s = std::get_if<std::string>(&value)) {
			ok = parseFontWeight(*s, nw);
		} else if (auto *d = std::get_if<double>(&value)) {
			if (std::isfinite(*d)) ok = parseFontWeight(std::to_string(std::lround(*d)), nw);
		} else if (auto *i = std::get_if<std::int64_t>(&value)) {
			ok = parseFontWeight(std::to_string(*i), nw);
		}
		if (!ok) return false;
		text_.fontWeight = nw;
		layoutResult_.reset();
		markDirty();
		requestLayout();
		return true;
	}
	if (strcmp(name, "fontStyle") == 0) {
		if (auto *s = std::get_if<std::string>(&value)) {
			FontStyle ns = FontStyle::Normal;
			if (!parseFontStyle(*s, ns)) return false;
			text_.fontStyle = ns;
			layoutResult_.reset();
			markDirty();
			requestLayout();
			return true;
		}
		return false;
	}
	return View::setPropertyTyped(name, value);
}

void RadioButton::resolveThemeDefaults() {
    auto& t = theme();
    auto& tokens = props.themeTokens;
    auto c = [&](const std::string& p, Color& v) {
        auto it = tokens.find(p);
        if (it != tokens.end() && t.resolveToken(it->second)) { v = *t.resolveToken(it->second); return true; }
        return false;
    };
    if (!c("checkedColor", radio_.checkedColor))
        if (radio_.checkedColor.isTransparent())
            radio_.checkedColor = t.colors.primary;
    if (!c("uncheckedColor", radio_.uncheckedColor))
        if (radio_.uncheckedColor.isTransparent())
            radio_.uncheckedColor = t.colors.outline;
    if (!c("dotColor", radio_.dotColor))
        if (radio_.dotColor.isTransparent())
            radio_.dotColor = t.colors.primary;
    if (!c("color", text_.textColor) && !c("textColor", text_.textColor))
        if (text_.textColor.isTransparent())
            text_.textColor = t.colors.onSurface;
}
