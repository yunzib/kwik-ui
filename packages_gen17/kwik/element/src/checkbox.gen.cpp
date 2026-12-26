// ============================================================================
// checkbox.cpp — Checkbox 控件实现
//
// 视觉: 圆角方框 + 选中时填充主题色 + onPrimary ✓ 号 + 右侧文字标签
// 交互: Tap 切换 checked → 触发绑定回调 → 触发 onChange 回调
// 文字: 通过 TextRenderPipeline 排版渲染
// 事件: 通过 DispatchEvent 统一事件系统
// ============================================================================

// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>
#include "kwik/element/checkbox.h"

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/core/binding.h"
#include "kwik/element/typed_prop.h"
#include "kwik/event/event.h"
#include "kwik/core/log.h"

#include "kwik/std_umbrella.h"

// ============================================================================
// onMeasure — 测量尺寸（TextRenderPipeline 排版）
// ============================================================================
Size Checkbox::onMeasure(Constraints constraints) {
    float w = check_.boxSize + check_.textSpacing;
    float h = check_.boxSize;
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
// setChecked — 设置选中状态
// ============================================================================
void Checkbox::setChecked(bool val) {
    check_.checked = val;
    markDirty();
}

// ============================================================================
// getProperty — getProp("chkId", "checked") 支持
// ============================================================================
std::string Checkbox::getProperty(const char *name) const {
    if (strcmp(name, "checked") == 0) { return check_.checked ? "true" : "false"; }
    if (strcmp(name, "fontFamily") == 0) return text_.fontFamily;
    if (strcmp(name, "fontWeight") == 0) return fontWeightName(text_.fontWeight);
    if (strcmp(name, "fontStyle") == 0) return fontStyleName(text_.fontStyle);
    return View::getProperty(name);
}

// ============================================================================
// toggle — 勾选翻转（Tap 与键盘激活共用；绑定回写 + onChange）
// ============================================================================
bool Checkbox::toggle() {
    bool newVal = !check_.checked;
    setChecked(newVal);

    // ① 双向绑定：自动更新 State（纯 C++ 接口，无 JS 依赖）
    if (binding_) { binding_->setBool(bindKey_, newVal); }

    // ② 显式 onChange 回调（向下兼容）, JS 侧收到 { checked: bool }
    if (handlers.onChange) { handlers.onChange(ChangeArgs{TypedProp{check_.checked}}); }
    // 状态已切换 = 已消费：不再冒泡（此前返回 false，祖先容器 onClick
    // 被连带触发——点一下 Checkbox 祖先 Tap 双触发）
    return true;
}

// ============================================================================
// onEvent — Tap 切换选中 + 自动更新绑定 + 触发 onChange
// ============================================================================
bool Checkbox::onEvent(const DispatchEvent &event) {
    if (!isEnabled() && event.type != DispatchEvent::Type::FocusLost) return false;
    updateInteractionState(event);    // 统一 hover/pressed（Tap 提前返回不丢状态）
    if (event.type == DispatchEvent::Type::Tap) return toggle();
    return View::onEvent(event);
}

/// 键盘激活（Enter/Space）：与点击同语义
bool Checkbox::keyboardActivate() { return toggle(); }

// ============================================================================
// onDraw — 绘制方框 + 选中填充 + ✓ 号 + 文字
//
// 使用 TextRenderPipeline 排版文字并通过 submitGlyphBatch 提交字形批次。
// 外层 save/restore 保证变换/透明度不影响兄弟控件。
// ============================================================================
void Checkbox::onDraw(Graphics &graphics) {
    // Log::info("[Checkbox] onDraw text='{}' checked={}", text_.text, check_.checked);
    graphics.save();    // transform/opacity 由 View::encodeList 统一应用

    // 基类背景 + 统一交互态（显式 hover/pressed 背景覆盖 + 默认态层）
    Color baseBg = interactionBackground(props.background);
    if (baseBg.isVisible()) { graphics.drawRoundedRect(frame, props.borderRadius, baseBg); }
    drawStateLayer(graphics);

    float contentH = frame.height - props.padding.vertical();
    float boxX = frame.x + props.padding.left;
    float boxY = frame.y + props.padding.top + (contentH - check_.boxSize) * 0.5f;
    Rect boxRect{boxX, boxY, check_.boxSize, check_.boxSize};

    // 方框填充（未选中取主题表面色，选中取 checkedFillColor）
    Color fillColor = check_.checked ? check_.checkedFillColor : theme().colors.surface;
    graphics.drawRoundedRect(boxRect, check_.borderRadius, fillColor);

    // 方框边框
    Color borderColor = check_.checked ? check_.checkedColor : check_.uncheckedColor;
    graphics.drawRoundedRectStroke(boxRect, check_.borderRadius, borderColor, check_.ringWidth);

    // ✓ 号（仅选中时，通过 TextRenderPipeline 渲染）
    if (check_.checked) {
        auto &pipe = TextRenderPipeline::instance();
        float markSize = std::round(check_.boxSize * 0.75f);
        FontId fid = pipe.activeFont();
        TextLayoutConfig cfg;
        cfg.maxWidth = check_.boxSize;
        // [改] token → shared_ptr
        auto markResult = pipe.layoutText("\xE2\x9C\x93", fid, markSize, cfg);
        pipe.ensureGlyphs(*markResult);
        if (markResult && !markResult->glyphs.empty()) {
            float markX = boxX + (check_.boxSize - markResult->totalWidth) * 0.5f;
            float markY = boxY + check_.boxSize * 0.5f - markResult->totalHeight * 0.5f;
            // [改] GlyphDrawData batch → drawTextCached
            graphics.save();
            graphics.translate(markX, markY);
            graphics.drawTextCached(markResult->glyphs, check_.checkMarkColor);
            graphics.restore();
        }
    }

    // 文字标签（通过 TextRenderPipeline 排版 + 字形批次提交）
    if (!text_.text.empty() && layoutResult_ && !layoutResult_->glyphs.empty()) {
        auto &pipe = TextRenderPipeline::instance();
        pipe.ensureGlyphs(*layoutResult_);
        float textX = boxX + check_.boxSize + check_.textSpacing;
        float textY = boxY + check_.boxSize * 0.5f - layoutResult_->totalHeight * 0.5f;
        // [改] GlyphDrawData batch → drawTextCached
        graphics.save();
        graphics.translate(textX, textY);
        graphics.drawTextCached(layoutResult_->glyphs, text_.textColor);
        graphics.restore();
    }

    // 绘制子控件
    for (auto &child : children) { child->draw(graphics); }

    graphics.restore();
}

// ============================================================================
// setPropertyTyped — 类型安全属性写入
// ============================================================================
bool Checkbox::setPropertyTyped(const char *name, const TypedProp &value) {
	if (strcmp(name, "checked") == 0) {
		auto b = typedToBool(value);      // 增量=bool；命令式="true"/"false"/"1"/"0"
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

void Checkbox::resolveThemeDefaults() {
    auto& t = theme();
    auto& tokens = props.themeTokens;
    auto c = [&](const std::string& p, Color& v) {
        auto it = tokens.find(p);
        if (it != tokens.end() && t.resolveToken(it->second)) { v = *t.resolveToken(it->second); return true; }
        return false;
    };
    if (!c("checkedColor", check_.checkedColor))
        if (check_.checkedColor.isTransparent())
            check_.checkedColor = t.colors.primary;
    if (!c("uncheckedColor", check_.uncheckedColor))
        if (check_.uncheckedColor.isTransparent())
            check_.uncheckedColor = t.colors.outline;
    if (!c("checkedFillColor", check_.checkedFillColor))
        if (check_.checkedFillColor.isTransparent())
            check_.checkedFillColor = t.colors.primary;
    if (!c("checkMarkColor", check_.checkMarkColor))
        if (check_.checkMarkColor.isTransparent())
            check_.checkMarkColor = t.colors.onPrimary;
    if (!c("color", text_.textColor) && !c("textColor", text_.textColor))
        if (text_.textColor.isTransparent())
            text_.textColor = t.colors.onSurface;
    auto f = [&](const std::string& p, float& v) {
        auto it = tokens.find(p);
        if (it != tokens.end() && t.resolveFloat(it->second)) { v = *t.resolveFloat(it->second); return true; }
        return false;
    };
    f("borderRadius", check_.borderRadius);
}
