// ============================================================================
// line.cpp — Line 线段组件
//
// 水平: 宽 = 父约束，高 = strokeWidth + padding.vertical()
// 垂直: 高 = 父约束，宽 = strokeWidth + padding.horizontal()
// ============================================================================

// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>


#include "kwik/element/line.h"

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"

#include "kwik/std_umbrella.h"

// ============================================================================
// onMeasure — 尺寸测量
// ============================================================================
Size Line::onMeasure(Constraints constraints) {
    if (lp_.direction == "vertical") {
        float h = constraints.maxHeight;
        float w = lp_.strokeWidth + props.padding.horizontal();
        if (props.width.has_value())  w = *props.width;
        if (props.height.has_value()) h = *props.height;
        return constraints.constrain({w, h});
    } else {
        float w = constraints.maxWidth;
        float h = lp_.strokeWidth + props.padding.vertical();
        if (props.width.has_value())  w = *props.width;
        if (props.height.has_value()) h = *props.height;
        return constraints.constrain({w, h});
    }
}

// ============================================================================
// onDraw — 在线段框中绘制填充矩形（细线）
// ============================================================================
void Line::onDraw(Graphics &graphics) {
    View::onDraw(graphics);

    if (lp_.direction == "vertical") {
        float cx = frame.x + props.padding.left + (frame.width - props.padding.horizontal()) * 0.5f;
        float top = frame.y + props.padding.top;
        float bottom = frame.y + frame.height - props.padding.bottom;
        float halfW = lp_.strokeWidth * 0.5f;
        Rect lineRect{cx - halfW, top, lp_.strokeWidth, bottom - top};
        graphics.drawRect(lineRect, lp_.color);
    } else {
        float cy = frame.y + props.padding.top + (frame.height - props.padding.vertical()) * 0.5f;
        float left = frame.x + props.padding.left;
        float right = frame.x + frame.width - props.padding.right;
        float halfH = lp_.strokeWidth * 0.5f;
        Rect lineRect{left, cy - halfH, right - left, lp_.strokeWidth};
        graphics.drawRect(lineRect, lp_.color);
    }
}

// ============================================================================
// resolveThemeDefaults — 颜色主题解析
//   token 优先（@xxx 由 PropsExtractor 记入 ViewProps::themeTokens，字段保持
//   默认透明哨兵）；未给 token 且仍透明 → 主题 divider 回填。字面色非透明，
//   不被默认回填覆盖；reconcile 每轮重置为哨兵后重放，主题切换即跟随。
// ============================================================================
void Line::resolveThemeDefaults() {
    auto &t = theme();
    auto &tokens = props.themeTokens;
    auto c = [&](const char *p, Color &v) {
        auto it = tokens.find(p);
        if (it != tokens.end()) {
            if (auto tv = t.resolveToken(it->second)) {
                v = *tv;
                return true;
            }
        }
        return false;
    };
    if (!c("color", lp_.color))
        if (lp_.color.isTransparent()) lp_.color = t.colors.divider;
}

// ============================================================================
// getProperty
// ============================================================================
std::string Line::getProperty(const char *name) const {
    if (strcmp(name, "direction") == 0) return lp_.direction;
    if (strcmp(name, "strokeWidth") == 0) return std::to_string(lp_.strokeWidth);
    if (strcmp(name, "color") == 0) return "";  // Color 不暴露为字符串
    return View::getProperty(name);
}

// ============================================================================
// setPropertyTyped — 属性写入唯一入口（direction/strokeWidth）
// ============================================================================
bool Line::setPropertyTyped(const char *name, const TypedProp &value) {
	if (strcmp(name, "direction") == 0) {
		auto *s = std::get_if<std::string>(&value);
		if (!s) { return false; }
		lp_.direction = *s;
		markDirty();
		requestLayout();    // 横↔竖改自然尺寸，仅 markDirty 不重排会留旧尺寸
		return true;
	}
	if (strcmp(name, "strokeWidth") == 0) {
		auto v = typedToFloat(value);
		if (!v) { return false; }
		lp_.strokeWidth = *v;
		markDirty();
		requestLayout();    // 粗细即自然尺寸（另一维），同上
		return true;
	}
	return View::setPropertyTyped(name, value);
}
