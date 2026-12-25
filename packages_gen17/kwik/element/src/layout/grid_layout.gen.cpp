#include "kwik/element/layout/grid_layout.h"
#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/element/layout/out_of_flow.h"
#include "kwik/std_umbrella.h"

namespace {

// 单个子项的有效占位（由 planGrid 统一算出；行/列已夹紧/自动放置）
struct GridItemPlacement {
    int row = 0;
    int col = 0;
    int rowSpan = 1;
    int colSpan = 1;
};

// 排布结果：columns/rows 为含隐式轨道的最终轨道数，items 与 children 平行
struct GridPlan {
    int cols = 1;
    int rows = 1;
    std::vector<GridItemPlacement> items;
};

/**
 * @brief 统一 Grid 放置规划（onMeasure / onLayout 共用同一份规则）
 *
 * ① 双坐标显式项先占格：行列夹紧到 columns×rows 内，span 夹紧到剩余轨道（越界不溢出）
 * ② 仅写 gridRow 或仅写 gridColumn：锁定轴定位，自动轴扫首个连续空位，满则沿自动轴扩轨道
 * ③ 两轴都未写：按 gridAutoFlow 行优先/列优先填空——流轴可扩隐式轨道（行流扩行、
 *    列流扩列）；sparse 游标接着上一项往下扫，dense 每项从 (0,0) 回填前面空洞
 * ④ span 按矩形占位（跨过的每个格都标记占用），隐藏与 absolute 子项不参与占格
 */
GridPlan planGrid(const std::vector<std::unique_ptr<View>> &children, const ContainerProps &cp) {
    GridPlan plan;
    plan.items.resize(children.size());
    const int baseCols = std::max(1, cp.gridCols);
    const int baseRows = std::max(1, cp.gridRows);
    const bool columnFlow =
        cp.gridAutoFlow == GridAutoFlow::Column || cp.gridAutoFlow == GridAutoFlow::ColumnDense;
    const bool dense = cp.gridAutoFlow == GridAutoFlow::RowDense || cp.gridAutoFlow == GridAutoFlow::ColumnDense;

    // 占用矩阵（按需扩容；未分配区域视为空）
    std::vector<std::vector<unsigned char>> occ;
    auto ensureCell = [&](int r, int c) {
        if (r < 0 || c < 0) return;
        if (static_cast<int>(occ.size()) <= r) occ.resize(static_cast<std::size_t>(r) + 1);
        for (auto &row : occ) {
            if (static_cast<int>(row.size()) <= c) row.resize(static_cast<std::size_t>(c) + 1, 0);
        }
    };
    auto isFree = [&](int r, int c, int rs, int cs) {
        if (r < 0 || c < 0 || rs < 1 || cs < 1) return false;
        for (int rr = r; rr < r + rs; ++rr) {
            if (rr >= static_cast<int>(occ.size())) break;
            for (int cc = c; cc < c + cs; ++cc) {
                if (cc >= static_cast<int>(occ[rr].size())) break;
                if (occ[rr][cc]) return false;
            }
        }
        return true;
    };
    int curCols = baseCols;
    int curRows = baseRows;
    auto occupy = [&](int r, int c, int rs, int cs) {
        ensureCell(r + rs - 1, c + cs - 1);
        for (int rr = r; rr < r + rs; ++rr)
            for (int cc = c; cc < c + cs; ++cc) occ[rr][cc] = 1;
        curCols = std::max(curCols, c + cs);
        curRows = std::max(curRows, r + rs);
    };

    std::vector<bool> placed(children.size(), false);

    // ① 双坐标显式项优先占格（声明顺序不影响显式保留；越界坐标/span 夹紧）
    for (std::size_t i = 0; i < children.size(); ++i) {
        const auto &child = children[i];
        if (!child->props.visible || child->props.absolute) continue;
        int gr = child->props.gridRow;
        int gc = child->props.gridColumn;
        if (gr < 0 || gc < 0) continue;
        int r = std::clamp(gr, 0, baseRows - 1);
        int c = std::clamp(gc, 0, baseCols - 1);
        int rs = std::clamp(std::max(1, child->props.gridRowSpan), 1, baseRows - r);
        int cs = std::clamp(std::max(1, child->props.gridColumnSpan), 1, baseCols - c);
        plan.items[i] = {r, c, rs, cs};
        occupy(r, c, rs, cs);
        placed[i] = true;
    }

    // 稀疏游标（行流按行推进 / 列流按列推进；dense 每项重置回 (0,0)）
    int cursorRow = 0;
    int cursorCol = 0;

    // ② 其余可见项按声明顺序自动放置
    for (std::size_t i = 0; i < children.size(); ++i) {
        if (placed[i]) continue;
        const auto &child = children[i];
        if (!child->props.visible || child->props.absolute) continue;
        int gr = child->props.gridRow;
        int gc = child->props.gridColumn;
        int rowSpan = std::max(1, child->props.gridRowSpan);
        int colSpan = std::max(1, child->props.gridColumnSpan);

        if (gr >= 0 && gc < 0) {
            // 锁定行：列自动，行内找首个连续空位；行/行跨度为显式轴夹紧，列满则扩列
            int r = std::clamp(gr, 0, baseRows - 1);
            int rs = std::clamp(rowSpan, 1, baseRows - r);
            int cs = std::clamp(colSpan, 1, baseCols);
            int c = 0;
            for (; c + cs <= curCols; ++c) {
                if (isFree(r, c, rs, cs)) break;
            }
            if (c + cs > curCols) c = curCols;
            plan.items[i] = {r, c, rs, cs};
            occupy(r, c, rs, cs);
            placed[i] = true;
            continue;
        }
        if (gr < 0 && gc >= 0) {
            // 锁定列：行自动，列内找首个连续空位；列/列跨度为显式轴夹紧，行满则扩行
            int c = std::clamp(gc, 0, baseCols - 1);
            int cs = std::clamp(colSpan, 1, baseCols - c);
            int rs = std::clamp(rowSpan, 1, baseRows);
            int r = 0;
            for (; r + rs <= curRows; ++r) {
                if (isFree(r, c, rs, cs)) break;
            }
            if (r + rs > curRows) r = curRows;
            plan.items[i] = {r, c, rs, cs};
            occupy(r, c, rs, cs);
            placed[i] = true;
            continue;
        }

        // ③ 双轴自动：流轴 span 可扩隐式轨道，换行轴 span 夹紧在显式轨道数内；
        //    换行边界始终取显式 columns / rows（其它项扩出的隐式轨道不改变自动流折行口径）
        if (!columnFlow) {
            int cs = std::clamp(colSpan, 1, baseCols);
            int rs = rowSpan;
            int r = dense ? 0 : cursorRow;
            int c = dense ? 0 : cursorCol;
            while (true) {
                if (c + cs > baseCols) {    // 行尾放不下 → 换下一行行首
                    ++r;
                    c = 0;
                    continue;
                }
                if (isFree(r, c, rs, cs)) break;
                if (++c + cs > baseCols) {
                    ++r;
                    c = 0;
                }
            }
            plan.items[i] = {r, c, rs, cs};
            occupy(r, c, rs, cs);
            if (c + cs >= baseCols) {    // 游标推进到本项右侧；贴行尾则下一行行首
                cursorRow = r + 1;
                cursorCol = 0;
            } else {
                cursorRow = r;
                cursorCol = c + cs;
            }
        } else {
            int rs = std::clamp(rowSpan, 1, baseRows);
            int cs = colSpan;
            int r = dense ? 0 : cursorRow;
            int c = dense ? 0 : cursorCol;
            while (true) {
                if (r + rs > baseRows) {    // 列尾放不下 → 换下一列列首
                    ++c;
                    r = 0;
                    continue;
                }
                if (isFree(r, c, rs, cs)) break;
                if (++r + rs > baseRows) {
                    ++c;
                    r = 0;
                }
            }
            plan.items[i] = {r, c, rs, cs};
            occupy(r, c, rs, cs);
            if (r + rs >= baseRows) {    // 游标推进到本项下方；贴列尾则下一列列首
                cursorRow = 0;
                cursorCol = c + 1;
            } else {
                cursorRow = r + rs;
                cursorCol = c;
            }
        }
        placed[i] = true;
    }
    plan.cols = curCols;
    plan.rows = curRows;
    return plan;
}

/**
 * @brief 测量所有可见子项并生成自然行高（内容驱动，含跨行 span 占位）
 *
 * - 子项宽度约束 = 跨列矩形宽 - 水平 margin（修正旧实现误用 rowSpan 作宽度）
 * - 单行项直接并入所在行包络；跨行项按跨度升序补齐跨区高度缺口到末行
 *   （保留其它行自然高，跨行矩形 = 各行高之和 + 内部 rowGap ≥ 子项需求）
 * @param rowHeights 输出：长度 plan.rows 的行高数组
 */
void measureGridChildren(const std::vector<std::unique_ptr<View>> &children, const GridPlan &plan, float cellW,
                         float columnGap, float rowGap, std::vector<float> &rowHeights) {
    rowHeights.assign(static_cast<std::size_t>(plan.rows), 0.0f);
    struct SpanNeed {
        int row;
        int span;
        float needed;
    };
    std::vector<SpanNeed> spanNeeds;
    for (std::size_t i = 0; i < children.size(); ++i) {
        const auto &child = children[i];
        if (!child->props.visible || child->props.absolute) continue;    // absolute 不占格、不参与行高
        const GridItemPlacement &p = plan.items[i];
        float spanW = cellW * p.colSpan + columnGap * (p.colSpan - 1);
        float innerW = std::max(0.0f, spanW - child->props.margin.horizontal());
        Size cs = child->measure(Constraints::loose(Size{innerW, Constraints::INF}));
        // 无显式高度且高度无界的空 View 会把"填满可用高"量成 INF；自动行高按 0 贡献，
        // 避免整行/整表被一个自适应占位撑成无穷高（有界高度/显式高度不受影响）
        float measuredH = std::isfinite(cs.height) ? cs.height : 0.0f;
        float totalH = measuredH + child->props.margin.vertical();
        if (p.rowSpan <= 1) {
            rowHeights[p.row] = std::max(rowHeights[p.row], totalH);
        } else {
            spanNeeds.push_back({p.row, p.rowSpan, totalH});
        }
    }
    std::sort(spanNeeds.begin(), spanNeeds.end(), [](const SpanNeed &a, const SpanNeed &b) {
        return a.span < b.span;
    });
    for (const auto &s : spanNeeds) {
        float have = rowGap * (s.span - 1);
        for (int k = 0; k < s.span; ++k) have += rowHeights[s.row + k];
        float deficit = s.needed - have;
        if (deficit > 0) rowHeights[s.row + s.span - 1] += deficit;
    }
}

}    // namespace

Size GridLayout::onMeasure(Constraints constraints) {
    // 显式 px / 百分比统一换算（与基类同源；显式高度优先，绝不被内容高顶掉）
    auto [w, h] = View::resolveEffectiveSize(props, constraints);
    const GridPlan plan = planGrid(children, container_);
    const int cols = plan.cols;
    const int rows = plan.rows;
    float contentW = w - props.padding.horizontal();
    float cellW = (contentW - container_.columnGap * (cols - 1)) / cols;
    if (cellW < 0) cellW = 0;

    // 测各子项 → 自动行高（跨行项补齐）→ 内容高包络
    std::vector<float> rowHeights;
    measureGridChildren(children, plan, cellW, container_.columnGap, container_.rowGap, rowHeights);
    float contentH = container_.rowGap * (rows - 1);
    for (float m : rowHeights) contentH += m;

    // 无界父且无显式高度 → 内容高（有界）；显式 px/百分比保持换算值
    heightContentSized_ =
        !props.height.has_value() && !props.heightPct.has_value() && constraints.maxHeight >= Constraints::INF;
    float resultH = heightContentSized_ ? contentH + props.padding.vertical() : h;
    return constraints.constrain(Size{w, resultH});
}

void GridLayout::onLayout() {
    const GridPlan plan = planGrid(children, container_);
    const int cols = plan.cols;
    const int rows = plan.rows;
    const float contentX = frame.x + props.padding.left;
    const float contentY = frame.y + props.padding.top;
    const float contentW = frame.width - props.padding.horizontal();
    const float contentH = frame.height - props.padding.vertical();
    float cellW = (contentW - container_.columnGap * (cols - 1)) / cols;
    if (cellW < 0) cellW = 0;

    // 行高：先按实际成帧宽度重算内容包络（与 onMeasure 子项约束同源）
    std::vector<float> rowHeights;
    measureGridChildren(children, plan, cellW, container_.columnGap, container_.rowGap, rowHeights);
    float naturalH = container_.rowGap * (rows - 1);
    for (float m : rowHeights) naturalH += m;

    // 高度语义：
    // - 自适应高度（上次测量按内容高：无显式 height 且父无界，成帧内容高 = 自然包络）：
    //   各行按自身内容高排，不再被总高均分抹平（自动行高，跨行项内部 rowGap 含在跨度高度内）
    // - 显式 height/百分比 或被父约束撑高/压缩：维持旧"格子等高"均分语义
    const bool contentSized = heightContentSized_ && std::abs(contentH - naturalH) <= 0.5f;
    if (!contentSized) {
        float cellH = (contentH - container_.rowGap * (rows - 1)) / rows;
        if (cellH < 0) cellH = 0;
        rowHeights.assign(static_cast<std::size_t>(rows), cellH);
    }

    // 各行起点前缀和（行高可不等）
    std::vector<float> rowY(static_cast<std::size_t>(rows), contentY);
    float y = contentY;
    for (int r = 0; r < rows; ++r) {
        rowY[r] = y;
        y += rowHeights[r] + container_.rowGap;
    }
    auto spanHeight = [&](int r, int rs) {
        float sum = container_.rowGap * (rs - 1);
        for (int k = 0; k < rs; ++k) sum += rowHeights[r + k];
        return sum;
    };

    for (std::size_t i = 0; i < children.size(); ++i) {
        auto &child = children[i];
        if (!child->props.visible || child->props.absolute) continue;    // absolute 另行脱离流定位
        const GridItemPlacement &p = plan.items[i];
        // 跨格矩形（含中间 gap），margin 在格内内缩得到可用区
        float cellX = contentX + p.col * (cellW + container_.columnGap);
        float cellRectW = cellW * p.colSpan + container_.columnGap * (p.colSpan - 1);
        float cellY = rowY[p.row];
        float cellRectH = spanHeight(p.row, p.rowSpan);
        float ix = cellX + child->props.margin.left;
        float iy = cellY + child->props.margin.top;
        float iw = std::max(0.0f, cellRectW - child->props.margin.horizontal());
        float ih = std::max(0.0f, cellRectH - child->props.margin.vertical());

        // 在格内可用区重新测量（百分比子项以格内尺寸为基准）
        Size ms = child->measure(Constraints::loose(Size{iw, ih}));
        // 格内对齐：stretch 占满可用区（默认，旧行为）；start/center/end 按子项
        // 自身测量尺寸摆放（横轴 justifyItems / 纵轴 alignItems）
        const CrossAlign hAlign = container_.gridJustifyItems;
        const CrossAlign vAlign = container_.gridAlignItems;
        float fw = hAlign == CrossAlign::Stretch ? iw : std::min(ms.width, iw);
        float fh = vAlign == CrossAlign::Stretch ? ih : std::min(ms.height, ih);
        float fx = ix;
        if (hAlign == CrossAlign::Center) fx += (iw - fw) * 0.5f;
        else if (hAlign == CrossAlign::End) fx += iw - fw;
        float fy = iy;
        if (vAlign == CrossAlign::Center) fy += (ih - fh) * 0.5f;
        else if (vAlign == CrossAlign::End) fy += ih - fh;
        // x/y 统一为最终位置偏移：叠加在格内对齐结果之上
        child->layout(Rect{fx + child->props.x, fy + child->props.y, fw, fh});
    }

    // ── 脱离流子项：共享定位器相对 Grid 内容区（frame 减 padding）定位 ──
    for (auto &child : children) {
        if (!child->props.visible || !child->props.absolute) continue;
        Size cs = child->measure(Constraints::loose(Size{contentW, contentH}));
        child->layout(solveOutOfFlow(child->props, cs, contentX, contentY, contentW, contentH));
    }
}
