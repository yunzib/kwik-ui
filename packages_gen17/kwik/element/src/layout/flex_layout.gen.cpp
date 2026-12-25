
#include "kwik/element/layout/flex_layout.h"

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/element/layout/out_of_flow.h"
#include "kwik/std_umbrella.h"

namespace {
// ── 多行 flex 内部结构 ──
struct FlexItem {                       // 一次测量后的子项
    View *view;
    float mainSz;                       // 主轴尺寸
    float crossSz;                      // 交叉轴尺寸
};
struct FlexLine {                       // 一行
    std::vector<std::size_t> idx;            // 行内子项索引
    float usedMain = 0;                 // 行主轴占用（含 margin/gap）
    float crossSize = 0;                // 行交叉轴高度 = 行内最大 cross
};

// 分行：主轴游标超界即断行（wrap 且有界才换行，无界/NoWrap 恒单行）
// 与 onMeasure/onLayout 共用同一套分行规则，保证测量与定位一致。
std::vector<FlexLine> breakFlexLines(const std::vector<FlexItem> &items, bool isRow,
                                     bool wrap, float lineMain, float gap) {
    std::vector<FlexLine> lines;
    FlexLine cur;
    float used = 0;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto &it = items[i];
        // 主轴/交叉轴方向的 margin 取法随布局方向切换
        float marginMain = isRow ? it.view->props.margin.horizontal() : it.view->props.margin.vertical();
        float marginCross = isRow ? it.view->props.margin.vertical() : it.view->props.margin.horizontal();
        float add = it.mainSz + marginMain;
        // 超界且行内已有内容 → 换新行（第一个子项强制进当前行）
        if (wrap && !cur.idx.empty() && used + gap + add > lineMain) {
            cur.usedMain = used;
            lines.push_back(std::move(cur));
            cur = FlexLine{};
            used = 0;
        }
        cur.idx.push_back(i);
        used += (cur.idx.size() > 1 ? gap : 0) + add;      // 首个间隔后才有 gap
        cur.crossSize = std::max(cur.crossSize, it.crossSz + marginCross);
    }
    cur.usedMain = used;
    lines.push_back(std::move(cur));    // 末行（可能为空，onLayout 会跳过空行）
    return lines;
}
} // namespace

Size FlexLayout::onMeasure(Constraints constraints) {
    // 显式 px / 百分比统一换算（百分比基准 = 父 content，约束有界才解析）
    auto [w, h] = View::resolveEffectiveSize(props, constraints);
    bool isRow = (container_.flexDirection == FlexDirection::Row);
    float contentW = w - props.padding.horizontal();
    float contentH = h - props.padding.vertical();
    // 行主轴容量（换行判定）；父自适应（INF）时不做换行，退化为单行
    float lineMain = isRow ? contentW : contentH;
    bool wrap = (container_.flexWrap == FlexWrap::Wrap && lineMain < Constraints::INF);

    // ── 测量所有流内可见子项（absolute 脱离流：不参与分行与父自动宽高）──
    std::vector<FlexItem> items;
    bool anyGrowAuto = false;    // 有 flexGrow>0 且主轴尺寸未显式指定的子级
    for (auto &child : children) {
        if (!child->props.visible || child->props.absolute) continue;
        bool hasMain = isRow ? (child->props.width.has_value() || child->props.widthPct.has_value())
                             : (child->props.height.has_value() || child->props.heightPct.has_value());
        anyGrowAuto = anyGrowAuto || (child->props.flexGrow > 0 && !hasMain);
        // flexBasis 仅在 flexGrow>0 时作为主轴最小值（沿用旧语义）
        float basis = (child->props.flexGrow > 0 && child->props.flexBasis >= 0) ? child->props.flexBasis : 0;
        Size cs = child->measure(Constraints::loose(Size{contentW, contentH}));
        float mainSz = isRow ? cs.width : cs.height;
        float crossSz = isRow ? cs.height : cs.width;
        if (child->props.flexGrow > 0 && !hasMain) {
            // grow 项未显式定主轴尺寸 → 从 flexBasis 起步：基类"无宽度按约束
            // 填满"会把 grow 项测成整行宽，remaining 恒负、grow 失效且把后续
            // 子级挤出容器（flex demo 蓝条 700 宽、第三项 x826 出界即此）
            mainSz = std::max(0.0f, child->props.flexBasis);
        } else {
            mainSz = std::max(mainSz, basis);
        }
        items.push_back({child.get(), mainSz, crossSz});
    }

    // ── 汇总尺寸 ──
    float totalMain = 0, totalCross = 0;
    if (wrap) {
        // 多行：行宽取最大、行高累加 + 行间 gap
        auto lines = breakFlexLines(items, isRow, wrap, lineMain, container_.gap);
        for (auto &ln : lines) {
            totalMain = std::max(totalMain, ln.usedMain);
            totalCross += ln.crossSize;
        }
        if (lines.size() > 1) totalCross += container_.gap * (lines.size() - 1);   // 行间 gap
    } else {
        // 单行（原有行为，保持兼容）
        for (auto &it : items) {
            float marginMain = isRow ? it.view->props.margin.horizontal() : it.view->props.margin.vertical();
            float marginCross = isRow ? it.view->props.margin.vertical() : it.view->props.margin.horizontal();
            totalMain += it.mainSz + marginMain;
            totalCross = std::max(totalCross, it.crossSz + marginCross);
        }
        if (items.size() > 1) totalMain += container_.gap * (items.size() - 1);
    }

    // 交叉轴方向取内容尺寸；主轴方向显式/百分比用解析值，否则内容自适应；
    // 主轴存在待 grow 的自动尺寸子级时按可用空间填满——grow 需要可分配的
    // 剩余空间，按内容收缩会把容器缩到各项 basis 之和，grow 无空间可分
    bool hasW = props.width.has_value() || props.widthPct.has_value();
    bool hasH = props.height.has_value() || props.heightPct.has_value();
    float resultW = isRow ? (totalMain + props.padding.horizontal()) : (totalCross + props.padding.horizontal());
    float resultH = isRow ? (totalCross + props.padding.vertical()) : (totalMain + props.padding.vertical());
    if (hasW) resultW = w;    // 显式/百分比覆盖计算值
    if (hasH) resultH = h;
    if (isRow && !hasW && anyGrowAuto && constraints.maxWidth < Constraints::INF) resultW = w;
    if (!isRow && !hasH && anyGrowAuto && constraints.maxHeight < Constraints::INF) resultH = h;
    return constraints.constrain(Size{resultW, resultH});
}

void FlexLayout::onLayout() {
    bool isRow = (container_.flexDirection == FlexDirection::Row);
    float contentX = frame.x + props.padding.left;
    float contentY = frame.y + props.padding.top;
    float contentW = frame.width - props.padding.horizontal();
    float contentH = frame.height - props.padding.vertical();
    // 行主轴容量分两个口径：
    //  - wrapMain：断行容量，与测量相同源（按测量相缓存的约束重算
    //    resolveEffectiveSize）——量行与排行必须同一约束，否则行数分叉
    //    （收窄父容器下底部留白/溢出）
    //  - contentMain：grow/shrink/justify 的分布容量，按 frame 实际内容尺寸
    //    ——按内容收缩的 flex（无显式宽度）约束宽 ≠ frame 宽，按约束分布会
    //    把子项摊到容器外（flex demo AlignDemo 三项摊到 x370/x438 出界被裁）
    auto [effW, effH] = View::resolveEffectiveSize(props, lastLayoutConstraints());
    float wrapMain = isRow ? effW - props.padding.horizontal() : effH - props.padding.vertical();
    float contentMain = isRow ? contentW : contentH;
    // 子项测量约束与测量相同源（effW/effH 派生，而非 frame 内容尺寸）：
    // 百分比子项的解析基准在量行/排行两相必须一致——按内容收缩的容器
    // （wrap 后收窄到最大行宽）若按 frame 重解析，百分比子项缩水、断行
    // 结果与测量分叉，行右缘溢出容器被裁（flexwrap MixDemo 60% 项量行
    // 424.8 / 排行 254.9，右缘超出裁剪框 93.5）
    float measureW = effW - props.padding.horizontal();
    float measureH = effH - props.padding.vertical();
    bool wrap = (container_.flexWrap == FlexWrap::Wrap && wrapMain < Constraints::INF);

    // ── 第一遍：测量所有流内可见子项（absolute 单独走脱离流布局，不占行位）──
    std::vector<FlexItem> items;
    for (auto &child : children) {
        if (!child->props.visible || child->props.absolute) continue;
        bool hasMain = isRow ? (child->props.width.has_value() || child->props.widthPct.has_value())
                             : (child->props.height.has_value() || child->props.heightPct.has_value());
        float basis = (child->props.flexGrow > 0 && child->props.flexBasis >= 0) ? child->props.flexBasis : 0;
        Size cs = child->measure(Constraints::loose(Size{measureW, measureH}));
        float mainSz = isRow ? cs.width : cs.height;
        float crossSz = isRow ? cs.height : cs.width;
        // grow 项主轴起步规则与 onMeasure 同源（见彼处注释）——两相不一致
        // 会让断行/分布分叉
        if (child->props.flexGrow > 0 && !hasMain) {
            mainSz = std::max(0.0f, child->props.flexBasis);
        } else {
            mainSz = std::max(mainSz, basis);
        }
        items.push_back({child.get(), mainSz, crossSz});
    }

    // ── 分行（与 onMeasure 同一规则）──
    auto lines = breakFlexLines(items, isRow, wrap, wrapMain, container_.gap);

    // ── 逐行定位 ──
    float crossCursor = isRow ? contentY : contentX;   // 当前行起点（交叉轴坐标）
    for (auto &ln : lines) {
        if (ln.idx.empty()) continue;                  // 跳过空行
        // 单行时交叉轴基准 = 整个 content（保持旧 stretch 语义）；
        // 多行时 = 行区（CSS alignItems:stretch 正确语义）
        float lineCrossSpace = wrap ? ln.crossSize : (isRow ? contentH : contentW);

        // ① 行内 flexGrow/flexShrink：剩余/溢出按"本行"权重分配（不再全局一次）
        float totalGrow = 0, totalShrink = 0;
        for (auto i : ln.idx) {
            if (items[i].view->props.flexGrow > 0) totalGrow += items[i].view->props.flexGrow;
            totalShrink += items[i].view->props.flexShrink;
        }
        float usedMain = 0;
        for (auto i : ln.idx)
            usedMain += items[i].mainSz
                        + (isRow ? items[i].view->props.margin.horizontal() : items[i].view->props.margin.vertical());
        usedMain += container_.gap * (ln.idx.size() - 1);
        float remaining = contentMain - usedMain;
        if (remaining > 0 && totalGrow > 0) {
            for (auto i : ln.idx)
                if (items[i].view->props.flexGrow > 0)
                    items[i].mainSz += remaining * items[i].view->props.flexGrow / totalGrow;
        } else if (remaining < 0 && totalShrink > 0) {
            float over = -remaining;
            for (auto i : ln.idx)
                if (items[i].view->props.flexShrink > 0)
                    items[i].mainSz = std::max(0.0f, items[i].mainSz - over * items[i].view->props.flexShrink / totalShrink);
        }

        // ② 行内主轴对齐（Start/Center/End/SpaceBetween/SpaceAround/SpaceEvenly）
        usedMain = 0;
        for (auto i : ln.idx)
            usedMain += items[i].mainSz
                        + (isRow ? items[i].view->props.margin.horizontal() : items[i].view->props.margin.vertical());
        usedMain += container_.gap * (ln.idx.size() - 1);
        float spaceRemain = contentMain - usedMain;
        // space* 分布的加宽量对"每个"行内间隔生效（整行常量 extraGap）：
        // 折进 betweenGap 再于首个间隔后复位，会退化成只有 1→2 间隔拿到
        // 加宽量（2/3 号子项挤在一起、末项不贴 end）
        float startOffset = 0, extraGap = 0;
        switch (container_.mainAxisAlignment) {
        case LayoutAlign::Center: startOffset = spaceRemain * 0.5f; break;
        case LayoutAlign::End: startOffset = spaceRemain; break;
        case LayoutAlign::SpaceBetween:
            if (ln.idx.size() > 1) extraGap = spaceRemain / (ln.idx.size() - 1);
            break;
        case LayoutAlign::SpaceAround:
            if (!ln.idx.empty()) {
                float half = spaceRemain / ln.idx.size() * 0.5f;
                startOffset = half;
                extraGap = half * 2;
            }
            break;
        case LayoutAlign::SpaceEvenly:
            if (!ln.idx.empty()) {
                float s = spaceRemain / (ln.idx.size() + 1);
                startOffset = s;
                extraGap = s;    // 行内间隔同 s（原 2s：去掉复位后整行溢出内容区）
            }
            break;
        default: break;
        }

        // ③ 行内逐项定位（交叉轴相对本行区域 lineCrossSpace）
        float mainCursor = (isRow ? contentX : contentY) + startOffset;
        for (auto i : ln.idx) {
            auto &it = items[i];
            float crossMargin0 = isRow ? it.view->props.margin.top : it.view->props.margin.left;
            float crossMargin1 =
                isRow ? it.view->props.margin.top + it.view->props.margin.bottom : it.view->props.margin.horizontal();
            float crossSz = it.crossSz + crossMargin1;
            bool isStretch = (container_.crossAxisAlignment == CrossAlign::Stretch);
            if (isStretch) {
                // 拉伸到行交叉轴高度——尺寸只经 layout(Rest) 传入：
                // 预写 frame 会让 moved 检测失效、拉伸子树跳过重排（画面陈旧）
                float stretchSz = lineCrossSpace - crossMargin1;
                if (isRow) {
                    it.view->layout(Rect{mainCursor + it.view->props.margin.left + it.view->props.x,
                                         crossCursor + crossMargin0 + it.view->props.y, it.mainSz, stretchSz});
                } else {
                    it.view->layout(Rect{crossCursor + crossMargin0 + it.view->props.x,
                                         mainCursor + it.view->props.margin.top + it.view->props.y, stretchSz, it.mainSz});
                }
            } else {
                // 普通定位：Start / Center / End
                float crossPos = crossCursor + crossMargin0;   // Start（默认）
                if (container_.crossAxisAlignment == CrossAlign::Center)
                    crossPos = crossCursor + (lineCrossSpace - crossSz) * 0.5f + crossMargin0;
                else if (container_.crossAxisAlignment == CrossAlign::End)
                    crossPos = crossCursor + lineCrossSpace - crossSz + crossMargin0;
                // x/y 统一为最终位置偏移：叠加在流式定位结果之上
                if (isRow)
                    it.view->layout(Rect{mainCursor + it.view->props.margin.left + it.view->props.x,
                                         crossPos + it.view->props.y, it.mainSz, it.crossSz});
                else
                    it.view->layout(Rect{crossPos + it.view->props.x,
                                         mainCursor + it.view->props.margin.top + it.view->props.y, it.crossSz,
                                         it.mainSz});
            }
            // 主轴游标推进（含 margin + 行内间隔；space* 加宽量对每个间隔生效）
            mainCursor += it.mainSz
                          + (isRow ? it.view->props.margin.horizontal() : it.view->props.margin.vertical())
                          + container_.gap + extraGap;
        }

        crossCursor += ln.crossSize + container_.gap;   // 进入下一行（行间 gap）
    }

    // ── 脱离流子项：共享定位器相对 Flex 内容区（frame 减 padding）定位 ──
    for (auto &child : children) {
        if (!child->props.visible || !child->props.absolute) continue;
        Size cs = child->measure(Constraints::loose(Size{contentW, contentH}));
        child->layout(solveOutOfFlow(child->props, cs, contentX, contentY, contentW, contentH));
    }
}
