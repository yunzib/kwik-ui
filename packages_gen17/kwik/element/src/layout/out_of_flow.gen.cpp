
#include "kwik/element/layout/out_of_flow.h"

#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/std_umbrella.h"

// ============================================================================
// solveOutOfFlowAxis — 单轴绝对定位求解
// 语义见头文件：缺省轴 0（左上）、单边贴边、双边无显式尺寸拉伸、显式尺寸优先。
// ============================================================================
void solveOutOfFlowAxis(float base, float extent, float startInset, float endInset, float measured, bool hasExplicit,
                        float &outPos, float &outSize) {
    const bool hasStart = startInset >= 0.0f;
    const bool hasEnd = endInset >= 0.0f;
    outSize = measured;
    if (hasStart && hasEnd && !hasExplicit) {
        // 同轴双边 inset 且无显式尺寸 → 拉伸到两 inset 之间（负值夹到 0，避免反向溢出）
        outPos = base + startInset;
        outSize = std::max(0.0f, extent - startInset - endInset);
    } else if (hasStart) {
        // 单边起点 inset（显式尺寸/测量尺寸仅贴起点）
        outPos = base + startInset;
    } else if (hasEnd) {
        // 单边末端 inset：按自身尺寸从末端回推
        outPos = base + extent - endInset - outSize;
    } else {
        // 缺省轴：按 0 起（左上角），不再沿用旧 Stack 居中语义
        outPos = base;
    }
}

// ============================================================================
// solveOutOfFlow — 双轴求解并叠加 x/y 最终偏移
// ============================================================================
Rect solveOutOfFlow(const ViewProps &props, Size measured, float contentX, float contentY, float contentW,
                    float contentH) {
    // 显式尺寸判定含百分比：resolveEffectiveSize 已将 widthPct 解析进 measured，
    // 此处置位保证「显式尺寸优先」不把百分比尺寸误判成无尺寸而拉伸出错。
    // 同时显式尺寸直接按 props/父内容区取值（不再沿用可能被父约束上限夹紧的
    // measured）——absolute 子项可越出父内容区，父全 absolute 自适应为 0 时显式尺寸仍生效。
    const bool hasExplicitW = props.width.has_value() || props.widthPct.has_value();
    const bool hasExplicitH = props.height.has_value() || props.heightPct.has_value();
    // 百分比在父内容区有界时按父内容区换算；无界/缺省回退测得尺寸
    const float explicitW =
        props.width.has_value() ? *props.width
                                : (props.widthPct.has_value() && contentW < Constraints::INF ? contentW * *props.widthPct
                                                                                             : measured.width);
    const float explicitH =
        props.height.has_value() ? *props.height
                                 : (props.heightPct.has_value() && contentH < Constraints::INF ? contentH * *props.heightPct
                                                                                               : measured.height);
    float x = 0.0f, w = 0.0f, y = 0.0f, h = 0.0f;
    solveOutOfFlowAxis(contentX, contentW, props.absLeft, props.absRight, hasExplicitW ? explicitW : measured.width,
                       hasExplicitW, x, w);
    solveOutOfFlowAxis(contentY, contentH, props.absTop, props.absBottom, hasExplicitH ? explicitH : measured.height,
                       hasExplicitH, y, h);
    // min/max 宽高限制（显式/内容/拉伸结果统一钳制）
    Size limited = applySizeLimits(props, {w, h});
    w = limited.width;
    h = limited.height;
    // x/y 统一为最终位置偏移：在流式/绝对定位结果之上叠加
    x += props.x;
    y += props.y;
    return Rect{x, y, w, h};
}
