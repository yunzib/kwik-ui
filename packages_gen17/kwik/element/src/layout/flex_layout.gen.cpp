
#include "kwik/element/layout/flex_layout.h"

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/element/layout/out_of_flow.h"
#include "kwik/element/layout/container_props_bus.h"
#include "kwik/std_umbrella.h"

namespace {
// ── 多行 flex 内部结构 ──
struct FlexItem {                       // 一次测量后的子项
    View *view;
    float mainSz;                       // 主轴尺寸
    float crossSz;                      // 交叉轴尺寸
    EdgeInsets margin;                  // 已按父内容宽解析后的 margin（百分比边距支持）
};

struct FlexLine {                       // 一行
    std::vector<std::size_t> idx;            // 行内子项索引
    float usedMain = 0;                 // 行主轴占用（含 margin/gap）
    float crossSize = 0;                // 行交叉轴高度 = 行内最大 cross
};

// Flex 两轴 gap：columnGap/rowGap 显式（>=0）优先，未单独设置回退通用 gap。
// row 方向：主轴=水平(columnGap)、交叉轴=垂直(rowGap)；column 方向相反。
void flexGaps(const ContainerProps &cp, bool isRow, float &mainGap, float &crossGap) {
    float columnGap = cp.columnGap >= 0.0f ? cp.columnGap : cp.gap;
    float rowGap = cp.rowGap >= 0.0f ? cp.rowGap : cp.gap;
    mainGap = isRow ? columnGap : rowGap;
    crossGap = isRow ? rowGap : columnGap;
}

// 分行：主轴游标超界即断行（wrap 且有界才换行，无界/NoWrap 恒单行）
// 与 onMeasure/onLayout 共用同一套分行规则，保证测量与定位一致。
std::vector<FlexLine> breakFlexLines(const std::vector<FlexItem> &items, bool isRow, bool wrap, float lineMain,
                                     float mainGap) {
    std::vector<FlexLine> lines;
    FlexLine cur;
    float used = 0;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto &it = items[i];
        // 主轴/交叉轴方向的 margin 取法随布局方向切换（已解析 px）
        float marginMain = isRow ? it.margin.horizontal() : it.margin.vertical();
        float marginCross = isRow ? it.margin.vertical() : it.margin.horizontal();
        float add = it.mainSz + marginMain;
        // 超界且行内已有内容 → 换新行（第一个子项强制进当前行）
        if (wrap && !cur.idx.empty() && used + mainGap + add > lineMain) {
            cur.usedMain = used;
            lines.push_back(std::move(cur));
            cur = FlexLine{};
            used = 0;
        }
        cur.idx.push_back(i);
        used += (cur.idx.size() > 1 ? mainGap : 0) + add;      // 首个间隔后才有 gap
        cur.crossSize = std::max(cur.crossSize, it.crossSz + marginCross);
    }
    cur.usedMain = used;
    lines.push_back(std::move(cur));    // 末行（可能为空，onLayout 会跳过空行）
    return lines;
}

// 解析容器 padding：百分比基准 = 父内容宽（约束有界取约束上限，否则显式宽/0）
EdgeInsets flexPadding(const ViewProps &props, const Constraints &c) {
    float basis = c.maxWidth < Constraints::INF ? c.maxWidth
                 : ((props.width.has_value() || props.widthPct.has_value()) ? props.width.value_or(0.0f) : 0.0f);
    return props.padding.resolved(basis);
}

}    // namespace

Size FlexLayout::onMeasure(Constraints constraints) {
    // 显式 px / 百分比统一换算（百分比基准 = 父 content，约束有界才解析）
    auto [w, h] = View::resolveEffectiveSize(props, constraints);
    bool isRow = (container_.flexDirection == FlexDirection::Row);
    EdgeInsets pad = flexPadding(props, constraints);
    float contentW = w - pad.horizontal();
    float contentH = h - pad.vertical();
    // 百分比 margin 基准 = 父内容宽（本容器最终内容宽预估）
    float marginBasis = std::isfinite(contentW) && contentW < Constraints::INF ? std::max(0.0f, contentW) : 0.0f;
    // 行主轴容量（换行判定）；父自适应（INF）时不做换行，退化为单行
    float lineMain = isRow ? contentW : contentH;
    bool wrap = (container_.flexWrap == FlexWrap::Wrap && lineMain < Constraints::INF);
    float mainGap = 0, crossGap = 0;
    flexGaps(container_, isRow, mainGap, crossGap);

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
            // flexBasis:"auto" → 用内容/显式测量自然主轴尺寸起步；
            // 否则沿用旧语义从数字 flexBasis（缺省 0）起步，避免空 View 填满约束溢出
            mainSz = child->props.flexBasisAuto ? mainSz : std::max(0.0f, child->props.flexBasis);
        } else {
            mainSz = std::max(mainSz, basis);
        }
        items.push_back({child.get(), mainSz, crossSz, child->props.margin.resolved(marginBasis)});
    }

    // ── 汇总尺寸 ──
    float totalMain = 0, totalCross = 0;
    if (wrap) {
        // 多行：行宽取最大、行高累加 + 行间 crossGap
        auto lines = breakFlexLines(items, isRow, wrap, lineMain, mainGap);
        for (auto &ln : lines) {
            totalMain = std::max(totalMain, ln.usedMain);
            totalCross += ln.crossSize;
        }
        if (lines.size() > 1) totalCross += crossGap * (lines.size() - 1);   // 行间 gap
    } else {
        // 单行（原有行为，保持兼容）
        for (auto &it : items) {
            float marginMain = isRow ? it.margin.horizontal() : it.margin.vertical();
            float marginCross = isRow ? it.margin.vertical() : it.margin.horizontal();
            totalMain += it.mainSz + marginMain;
            totalCross = std::max(totalCross, it.crossSz + marginCross);
        }
        if (items.size() > 1) totalMain += mainGap * (items.size() - 1);
    }

    // 交叉轴方向取内容尺寸；主轴方向显式/百分比用解析值，否则内容自适应；
    // 主轴存在待 grow 的自动尺寸子级时按可用空间填满——grow 需要可分配的
    // 剩余空间，按内容收缩会把容器缩到各项 basis 之和，grow 无空间可分
    bool hasW = props.width.has_value() || props.widthPct.has_value();
    bool hasH = props.height.has_value() || props.heightPct.has_value();
    float resultW = isRow ? (totalMain + pad.horizontal()) : (totalCross + pad.horizontal());
    float resultH = isRow ? (totalCross + pad.vertical()) : (totalMain + pad.vertical());
    if (hasW) resultW = w;    // 显式/百分比覆盖计算值
    if (hasH) resultH = h;
    if (isRow && !hasW && anyGrowAuto && constraints.maxWidth < Constraints::INF) resultW = w;
    if (!isRow && !hasH && anyGrowAuto && constraints.maxHeight < Constraints::INF) resultH = h;
    // min/max 宽高：最终尺寸钳制（内容自适应/显式同口径）
    Size limited = applySizeLimits(props, {resultW, resultH});
    return constraints.constrain(limited);
}

void FlexLayout::onLayout() {
    bool isRow = (container_.flexDirection == FlexDirection::Row);
    const Constraints &lc = lastLayoutConstraints();
    EdgeInsets pad = flexPadding(props, lc);
    float contentX = frame.x + pad.left;
    float contentY = frame.y + pad.top;
    float contentW = frame.width - pad.horizontal();
    float contentH = frame.height - pad.vertical();
    // 行主轴容量分两个口径：
    //  - wrapMain：断行容量，与测量相同源（按测量相缓存的约束重算
    //    resolveEffectiveSize）——量行与排行必须同一约束，否则行数分叉
    //    （收窄父容器下底部留白/溢出）
    //  - contentMain：grow/shrink/justify 的分布容量，按 frame 实际内容尺寸
    //    ——按内容收缩的 flex（无显式宽度）约束宽 ≠ frame 宽，按约束分布会
    //    把子项摊到容器外（flex demo AlignDemo 三项摊到 x370/x438 出界被裁）
    auto [effW, effH] = View::resolveEffectiveSize(props, lc);
    float wrapMain = isRow ? effW - pad.horizontal() : effH - pad.vertical();
    float contentMain = isRow ? contentW : contentH;
    // 子项测量约束与测量相同源（effW/effH 派生，而非 frame 内容尺寸）：
    // 百分比子项的解析基准在量行/排行两相必须一致——按内容收缩的容器
    // （wrap 后收窄到最大行宽）若按 frame 重解析，百分比子项缩水、断行
    // 结果与测量分叉，行右缘溢出容器被裁（flexwrap MixDemo 60% 项量行
    // 424.8 / 排行 254.9，右缘超出裁剪框 93.5）
    float measureW = effW - pad.horizontal();
    float measureH = effH - pad.vertical();
    float marginBasis = std::isfinite(measureW) && measureW < Constraints::INF ? std::max(0.0f, measureW) : 0.0f;
    bool wrap = (container_.flexWrap == FlexWrap::Wrap && wrapMain < Constraints::INF);
    float mainGap = 0, crossGap = 0;
    flexGaps(container_, isRow, mainGap, crossGap);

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
            mainSz = child->props.flexBasisAuto ? mainSz : std::max(0.0f, child->props.flexBasis);
        } else {
            mainSz = std::max(mainSz, basis);
        }
        items.push_back({child.get(), mainSz, crossSz, child->props.margin.resolved(marginBasis)});
    }

    // ── 分行（与 onMeasure 同一规则）──
    auto lines = breakFlexLines(items, isRow, wrap, wrapMain, mainGap);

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
        for (auto i : ln.idx) {
            float marginMain = isRow ? items[i].margin.horizontal() : items[i].margin.vertical();
            usedMain += items[i].mainSz + marginMain;
        }
        usedMain += mainGap * (ln.idx.size() - 1);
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
        for (auto i : ln.idx) {
            float marginMain = isRow ? items[i].margin.horizontal() : items[i].margin.vertical();
            usedMain += items[i].mainSz + marginMain;
        }
        usedMain += mainGap * (ln.idx.size() - 1);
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
            float crossMargin0 = isRow ? it.margin.top : it.margin.left;
            float crossMargin1 = isRow ? (it.margin.top + it.margin.bottom) : (it.margin.left + it.margin.right);
            float crossSz = it.crossSz + crossMargin1;
            // 子项级 alignSelf 优先；stretch 不覆盖显式交叉轴尺寸（改按起点对齐）
            CrossAlign crossAlign = it.view->props.alignSelf != CrossAlign::Auto
                                        ? it.view->props.alignSelf
                                        : container_.crossAxisAlignment;
            bool hasExplicitCross = isRow ? (it.view->props.height.has_value() || it.view->props.heightPct.has_value())
                                          : (it.view->props.width.has_value() || it.view->props.widthPct.has_value());
            bool isStretch = (crossAlign == CrossAlign::Stretch && !hasExplicitCross);
            if (isStretch) {
                // 拉伸到行交叉轴高度——尺寸只经 layout(Rest) 传入：
                // 预写 frame 会让 moved 检测失效、拉伸子树跳过重排（画面陈旧）
                float stretchSz = lineCrossSpace - crossMargin1;
                if (isRow) {
                    it.view->layout(Rect{mainCursor + it.margin.left + it.view->props.x,
                                         crossCursor + crossMargin0 + it.view->props.y, it.mainSz, stretchSz});
                } else {
                    it.view->layout(Rect{crossCursor + crossMargin0 + it.view->props.x,
                                         mainCursor + it.margin.top + it.view->props.y, stretchSz, it.mainSz});
                }
            } else {
                // 普通定位：Start / Center / End（Stretch 遇显式子尺寸按 Start 处理）
                float crossPos = crossCursor + crossMargin0;   // Start（默认）
                if (crossAlign == CrossAlign::Center)
                    crossPos = crossCursor + (lineCrossSpace - crossSz) * 0.5f + crossMargin0;
                else if (crossAlign == CrossAlign::End)
                    crossPos = crossCursor + lineCrossSpace - crossSz + crossMargin0;
                // x/y 统一为最终位置偏移：叠加在流式定位结果之上
                if (isRow)
                    it.view->layout(Rect{mainCursor + it.margin.left + it.view->props.x,
                                         crossPos + it.view->props.y, it.mainSz, it.crossSz});
                else
                    it.view->layout(Rect{crossPos + it.view->props.x,
                                         mainCursor + it.margin.top + it.view->props.y, it.crossSz, it.mainSz});
            }
            // 主轴游标推进（含 margin + 行内间隔；space* 加宽量对每个间隔生效）
            mainCursor += it.mainSz + (isRow ? it.margin.horizontal() : it.margin.vertical()) + mainGap + extraGap;
        }

        crossCursor += ln.crossSize + crossGap;   // 进入下一行（行间 gap）
    }

    // ── 脱离流子项：共享定位器相对 Flex 内容区（frame 减 padding）定位 ──
    for (auto &child : children) {
        if (!child->props.visible || !child->props.absolute) continue;
        Size cs = child->measure(Constraints::loose(Size{contentW, contentH}));
        child->layout(solveOutOfFlow(child->props, cs, contentX, contentY, contentW, contentH));
    }
}

// ============================================================================
// 容器属性运行时总线（direction / gap / justifyContent / alignItems / rowGap /
// columnGap / flexWrap）：setProp / ref 绑定与 getProp 回显
// ============================================================================
std::string FlexLayout::getProperty(const char *name) const {
    if (isContainerPropertyName(name, ContainerPropsKind::Flex))
        return getContainerProperty(container_, name, ContainerPropsKind::Flex);
    return View::getProperty(name);
}

bool FlexLayout::setPropertyTyped(const char *name, const TypedProp &value) {
    if (isContainerPropertyName(name, ContainerPropsKind::Flex)) {
        if (!setContainerProperty(container_, name, value, ContainerPropsKind::Flex)) return false;
        markDirty();
        requestLayout();
        return true;
    }
    return View::setPropertyTyped(name, value);
}
