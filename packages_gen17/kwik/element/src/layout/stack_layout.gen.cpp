#include "kwik/element/layout/stack_layout.h"
#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/element/layout/out_of_flow.h"
#include "kwik/std_umbrella.h"

// ============================================================================
// StackLayout::onMeasure — 普通子项按最大尺寸包裹；absolute 脱离流不参与父自动宽高
// ============================================================================
Size StackLayout::onMeasure(Constraints constraints) {
    // padding 百分比基准 = 父内容宽（约束有界取上限；否则显式宽/0）
    float padBasis = constraints.maxWidth < Constraints::INF ? constraints.maxWidth : props.width.value_or(0.0f);
    EdgeInsets pad = props.padding.resolved(padBasis);
    // 子项 margin 百分比基准 = 父内容宽预估
    float marginBasis = constraints.maxWidth < Constraints::INF
                            ? std::max(0.0f, constraints.maxWidth - pad.horizontal())
                            : 0.0f;
    float maxW = 0, maxH = 0;
    for (auto &child : children) {
        if (!child->props.visible) continue;
        // absolute 子项不参与流测量与父自动宽高：全 absolute 时内容尺寸为 0（仅 padding/显式尺寸）
        if (child->props.absolute) continue;
        Size cs = child->measure(constraints);
        EdgeInsets cm = child->props.margin.resolved(marginBasis);
        maxW = std::max(maxW, cs.width + cm.horizontal());
        maxH = std::max(maxH, cs.height + cm.vertical());
    }
    float resultW = props.widthPct.has_value() && constraints.maxWidth < Constraints::INF
                        ? constraints.maxWidth * *props.widthPct
                        : props.width.value_or(maxW + pad.horizontal());
    float resultH = props.heightPct.has_value() && constraints.maxHeight < Constraints::INF
                        ? constraints.maxHeight * *props.heightPct
                        : props.height.value_or(maxH + pad.vertical());
    Size limited = applySizeLimits(props, {resultW, resultH});
    return constraints.constrain(limited);
}
// ============================================================================
// StackLayout::onLayout — 普通子项双向居中；absolute 走共享脱离流定位器
// ============================================================================
void StackLayout::onLayout() {
    const Constraints &lc = lastLayoutConstraints();
    float padBasis = lc.maxWidth < Constraints::INF ? lc.maxWidth : frame.width;
    EdgeInsets pad = props.padding.resolved(padBasis);
    float contentX = frame.x + pad.left;
    float contentY = frame.y + pad.top;
    float contentW = frame.width - pad.horizontal();
    float contentH = frame.height - pad.vertical();
    for (auto &child : children) {
        if (!child->props.visible) continue;
        Size cs = child->measure(Constraints::loose(Size{contentW, contentH}));
        if (child->props.absolute) {
            // 绝对定位：缺省轴 0（左上角）、单边贴边、同轴双边且无显式尺寸拉伸、
            // 显式尺寸优先、末尾叠加 x/y（与所有布局容器共享同一语义）
            child->layout(solveOutOfFlow(child->props, cs, contentX, contentY, contentW, contentH));
        } else {
            // 相对定位：保持默认双向居中；x/y 作为最终位置偏移叠加
            float cx = contentX + (contentW - cs.width) * 0.5f + child->props.x;
            float cy = contentY + (contentH - cs.height) * 0.5f + child->props.y;
            child->layout(Rect{cx, cy, cs.width, cs.height});
        }
    }
}
