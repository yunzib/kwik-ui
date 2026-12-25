
#include "kwik/element/layout/grid_layout.h"

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/element/layout/out_of_flow.h"
#include "kwik/element/layout/container_props_bus.h"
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
    const int baseCols = containerGridColumns(cp);
    const int baseRows = containerGridRows(cp);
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

// 有效轴间距：显式 columnGap/rowGap >= 0 优先；未设默认 -1 → 0
float gridColumnGap(const ContainerProps &cp) { return cp.columnGap >= 0.0f ? cp.columnGap : 0.0f; }
float gridRowGap(const ContainerProps &cp) { return cp.rowGap >= 0.0f ? cp.rowGap : 0.0f; }

// 轨道规格：显式轨道列表优先；未设则按 count 生成 count 条 1fr（等价旧等分语义；
// 高度无界时 fr 按内容自适应，等价旧自动行高）。显式轨道不足 count 时补隐形 auto。
std::vector<GridTrack> buildTrackSpecs(const std::vector<GridTrack> &explicitTracks, int count,
                                       GridTrackUnit defaultUnit, float defaultValue) {
    if (!explicitTracks.empty()) {
        std::vector<GridTrack> out = explicitTracks;
        while (static_cast<int>(out.size()) < count) out.push_back(GridTrack::autoSize());
        if (static_cast<int>(out.size()) > count) out.resize(static_cast<std::size_t>(count));
        return out;
    }
    GridTrack def = (defaultUnit == GridTrackUnit::Fr) ? GridTrack::fr(defaultValue) : GridTrack::fixed(defaultValue);
    return std::vector<GridTrack>(static_cast<std::size_t>(std::max(1, count)), def);
}

// 解析轨道尺寸（自动/百分比/固定/fr/minmax 统一求解）
// available：父内容轴尺寸；definite=false（无界/内容自适应）时 fr/percent 回退 autoNeed。
std::vector<float> resolveTracks(const std::vector<GridTrack> &specs, float available,
                                 const std::vector<float> &autoNeed, float gap, bool definite) {
    const int n = static_cast<int>(specs.size());
    std::vector<float> sizes(static_cast<std::size_t>(n), 0.0f);
    std::vector<float> frWeights(static_cast<std::size_t>(n), 0.0f);
    const bool availFinite = std::isfinite(available) && available < Constraints::INF;
    const bool pctUsable = definite && availFinite && available >= 0.0f;
    auto needAt = [&](int i) { return i >= 0 && i < static_cast<int>(autoNeed.size()) ? autoNeed[i] : 0.0f; };
    auto resolveMin = [&](const GridTrackSize &s, int i) {
        switch (s.unit) {
        case GridTrackUnit::Fixed: return std::max(0.0f, s.value);
        case GridTrackUnit::Percent: return pctUsable ? std::max(0.0f, available * s.value) : needAt(i);
        case GridTrackUnit::Auto: return needAt(i);
        case GridTrackUnit::Fr: default: return 0.0f;
        }
    };
    for (int i = 0; i < n; ++i) {
        const GridTrack &tr = specs[i];
        float minSz = resolveMin(tr.min, i);
        float sz = minSz;
        switch (tr.max.unit) {
        case GridTrackUnit::Fr:
            frWeights[i] = std::max(0.0f, tr.max.value);
            if (definite) sz = minSz;    // 参与下方 fr 分配；min 作基础尺寸
            else sz = std::max(minSz, needAt(i));    // 无界：fr 回退内容尺寸
            break;
        case GridTrackUnit::Auto:
            sz = std::max(minSz, needAt(i));
            break;
        case GridTrackUnit::Percent: {
            float p = pctUsable ? std::max(0.0f, available * tr.max.value) : needAt(i);
            sz = std::max(minSz, p);
            break;
        }
        case GridTrackUnit::Fixed: default:
            sz = std::max(minSz, std::max(0.0f, tr.max.value));
            break;
        }
        sizes[i] = sz;
    }
    float frSum = 0;
    for (float w : frWeights) frSum += w;
    if (definite && availFinite && frSum > 0.0f) {
        float used = gap * static_cast<float>(std::max(0, n - 1));
        for (float s : sizes) used += s;
        float remain = available - used;
        if (remain > 0.0f) {
            for (int i = 0; i < n; ++i)
                if (frWeights[i] > 0.0f) sizes[i] += remain * frWeights[i] / frSum;
        }
    }
    return sizes;
}

// 子项 margin/父 padding 百分比基准 = 父内容宽（实际布局相用 frame 内容宽）
EdgeInsets gridPadding(const ViewProps &props, const Constraints &c) {
    float basis = c.maxWidth < Constraints::INF ? c.maxWidth
                 : ((props.width || props.widthPct) ? props.width.value_or(0.0f) : 0.0f);
    return props.padding.resolved(basis);
}

// 列 auto 轨道需求：测量流内子项自然内容宽（按跨度均摊近似）
std::vector<float> computeColumnAutoNeeds(const std::vector<std::unique_ptr<View>> &children, const GridPlan &plan,
                                          float contentW) {
    std::vector<float> need(static_cast<std::size_t>(plan.cols), 0.0f);
    const bool boundedW = std::isfinite(contentW) && contentW < Constraints::INF && contentW > 0.0f;
    float marginBasis = boundedW ? contentW : 0.0f;
    float measureMaxW = boundedW ? contentW : Constraints::INF;
    for (std::size_t i = 0; i < children.size(); ++i) {
        const auto &child = children[i];
        if (!child->props.visible || child->props.absolute) continue;
        const GridItemPlacement &p = plan.items[i];
        EdgeInsets margin = child->props.margin.resolved(marginBasis);
        Size cs = child->measure(Constraints::loose(Size{measureMaxW, Constraints::INF}));
        float natW = std::isfinite(cs.width) ? cs.width : (boundedW ? contentW : 0.0f);
        float totalW = natW + margin.horizontal();
        if (p.colSpan <= 1) {
            if (p.col >= 0 && p.col < plan.cols) need[p.col] = std::max(need[p.col], totalW);
        } else {
            float share = totalW / static_cast<float>(p.colSpan);
            for (int k = 0; k < p.colSpan; ++k) {
                int c = p.col + k;
                if (c >= 0 && c < plan.cols) need[c] = std::max(need[c], share);
            }
        }
    }
    return need;
}

// 行自然高：按最终列轨尺寸测量流内子项，跨行项按跨度升序补缺口到末跨行
std::vector<float> computeRowNeeds(const std::vector<std::unique_ptr<View>> &children, const GridPlan &plan,
                                   const std::vector<float> &colSizes, float colGap, float rowGap, float marginBasis) {
    std::vector<float> rowNeed(static_cast<std::size_t>(plan.rows), 0.0f);
    struct SpanNeed {
        int row;
        int span;
        float needed;
    };
    std::vector<SpanNeed> spanNeeds;
    auto spanWidth = [&](int col, int colSpan) {
        float w = colGap * static_cast<float>(std::max(0, colSpan - 1));
        for (int k = 0; k < colSpan; ++k) {
            int c = col + k;
            if (c >= 0 && c < static_cast<int>(colSizes.size())) w += colSizes[c];
        }
        return w;
    };
    for (std::size_t i = 0; i < children.size(); ++i) {
        const auto &child = children[i];
        if (!child->props.visible || child->props.absolute) continue;
        const GridItemPlacement &p = plan.items[i];
        EdgeInsets margin = child->props.margin.resolved(marginBasis);
        float spanW = spanWidth(p.col, p.colSpan);
        float innerW = std::max(0.0f, spanW - margin.horizontal());
        Size cs = child->measure(Constraints::loose(Size{innerW, Constraints::INF}));
        // 无显式高度且高度无界的空 View 会把"填满可用高"量成 INF；自动行高按 0 贡献，
        // 避免整行/整表被一个自适应占位撑成无穷高（有界高度/显式高度不受影响）
        float measuredH = std::isfinite(cs.height) ? cs.height : 0.0f;
        float totalH = measuredH + margin.vertical();
        if (p.rowSpan <= 1) {
            if (p.row >= 0 && p.row < plan.rows) rowNeed[p.row] = std::max(rowNeed[p.row], totalH);
        } else {
            spanNeeds.push_back({p.row, p.rowSpan, totalH});
        }
    }
    std::sort(spanNeeds.begin(), spanNeeds.end(), [](const SpanNeed &a, const SpanNeed &b) {
        return a.span < b.span;
    });
    for (const auto &s : spanNeeds) {
        float have = rowGap * static_cast<float>(std::max(0, s.span - 1));
        for (int k = 0; k < s.span; ++k) {
            int r = s.row + k;
            if (r >= 0 && r < plan.rows) have += rowNeed[r];
        }
        float deficit = s.needed - have;
        if (deficit > 0.0f) {
            int last = s.row + s.span - 1;
            if (last >= 0 && last < plan.rows) rowNeed[last] += deficit;
        }
    }
    return rowNeed;
}

std::vector<float> trackOffsets(const std::vector<float> &sizes, float gap, float start) {
    std::vector<float> off(sizes.size(), start);
    float cur = start;
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        off[i] = cur;
        cur += sizes[i] + (i + 1 < sizes.size() ? gap : 0.0f);
    }
    return off;
}

float trackTotal(const std::vector<float> &sizes, float gap) {
    float total = gap * static_cast<float>(std::max<int>(0, static_cast<int>(sizes.size()) - 1));
    for (float s : sizes) total += s;
    return total;
}

float spanMain(const std::vector<float> &sizes, int start, int span, float gap) {
    float total = gap * static_cast<float>(std::max(0, span - 1));
    for (int k = 0; k < span; ++k) {
        int idx = start + k;
        if (idx >= 0 && idx < static_cast<int>(sizes.size())) total += sizes[idx];
    }
    return total;
}

}    // namespace

Size GridLayout::onMeasure(Constraints constraints) {
    // 显式 px / 百分比统一换算（与基类同源；显式高度优先，绝不被内容高顶掉）
    auto [w, h] = View::resolveEffectiveSize(props, constraints);
    EdgeInsets pad = gridPadding(props, constraints);
    const GridPlan plan = planGrid(children, container_);
    const int cols = plan.cols;
    const int rows = plan.rows;
    const float colGap = gridColumnGap(container_);
    const float rowGap = gridRowGap(container_);
    float contentW = w - pad.horizontal();
    if (!std::isfinite(contentW) || contentW < 0.0f) contentW = 0.0f;

    // 列轨道求解（auto 轨道先按自然内容宽估算；fr/percent 按内容区宽）
    auto colSpecs = buildTrackSpecs(container_.columnTracks, cols, GridTrackUnit::Fr, 1.0f);
    auto colAutoNeed = computeColumnAutoNeeds(children, plan, contentW);
    bool widthDefinite = std::isfinite(contentW) && contentW < Constraints::INF && contentW > 0.0f;
    auto colSizes = resolveTracks(colSpecs, contentW, colAutoNeed, colGap, widthDefinite);

    // 行自然高（按最终列宽测子项）→ 行轨道求解
    float marginBasis = widthDefinite ? contentW : 0.0f;
    auto rowNeed = computeRowNeeds(children, plan, colSizes, colGap, rowGap, marginBasis);
    auto rowSpecs = buildTrackSpecs(container_.rowTracks, rows, GridTrackUnit::Fr, 1.0f);

    bool hasExplicitH = props.height.has_value() || props.heightPct.has_value();
    heightContentSized_ = !hasExplicitH && constraints.maxHeight >= Constraints::INF;
    float resultW = w;
    float resultH = h;
    if (heightContentSized_) {
        bool rowDefinite = false;    // 高度无界：fr/percent 回退行自然高（旧自动行高语义）
        auto rowSizes = resolveTracks(rowSpecs, Constraints::INF, rowNeed, rowGap, rowDefinite);
        resultH = trackTotal(rowSizes, rowGap) + pad.vertical();
    }
    Size limited = applySizeLimits(props, {resultW, resultH});
    return constraints.constrain(limited);
}

void GridLayout::onLayout() {
    const GridPlan plan = planGrid(children, container_);
    const int cols = plan.cols;
    const int rows = plan.rows;
    const Constraints &lc = lastLayoutConstraints();
    EdgeInsets pad = gridPadding(props, lc);
    const float contentX = frame.x + pad.left;
    const float contentY = frame.y + pad.top;
    const float contentW = std::max(0.0f, frame.width - pad.horizontal());
    const float contentH = std::max(0.0f, frame.height - pad.vertical());
    const float colGap = gridColumnGap(container_);
    const float rowGap = gridRowGap(container_);
    const bool widthDefinite = std::isfinite(contentW) && contentW < Constraints::INF && contentW > 0.0f;
    const float marginBasis = widthDefinite ? contentW : 0.0f;

    // 列轨道最终尺寸（与 onMeasure 同口径；frame 宽为准，百分比/auto 按实际内容区）
    auto colSpecs = buildTrackSpecs(container_.columnTracks, cols, GridTrackUnit::Fr, 1.0f);
    auto colAutoNeed = computeColumnAutoNeeds(children, plan, contentW);
    auto colSizes = resolveTracks(colSpecs, contentW, colAutoNeed, colGap, widthDefinite);
    auto colOffsets = trackOffsets(colSizes, colGap, contentX);

    // 行自然高与行轨道：
    // - 无界高（上次测量按内容高）且帧内容高 ≈ 自然总高 → 行按内容高（fr 亦回退内容）
    // - 有界/显式高度 → fixed/percent 按值、auto 保持内容高、fr 分剩余空间
    auto rowNeed = computeRowNeeds(children, plan, colSizes, colGap, rowGap, marginBasis);
    float naturalH = trackTotal(rowNeed, rowGap);
    bool rowDefinite = !heightContentSized_ || std::abs(contentH - naturalH) > 0.5f;
    auto rowSpecs = buildTrackSpecs(container_.rowTracks, rows, GridTrackUnit::Fr, 1.0f);
    auto rowSizes = resolveTracks(rowSpecs, contentH, rowNeed, rowGap, rowDefinite);
    auto rowOffsets = trackOffsets(rowSizes, rowGap, contentY);

    for (std::size_t i = 0; i < children.size(); ++i) {
        auto &child = children[i];
        if (!child->props.visible || child->props.absolute) continue;    // absolute 另行脱离流定位
        const GridItemPlacement &p = plan.items[i];
        float cellX = colOffsets[p.col];
        float cellRectW = spanMain(colSizes, p.col, p.colSpan, colGap);
        float cellY = rowOffsets[p.row];
        float cellRectH = spanMain(rowSizes, p.row, p.rowSpan, rowGap);
        EdgeInsets margin = child->props.margin.resolved(marginBasis);
        float ix = cellX + margin.left;
        float iy = cellY + margin.top;
        float iw = std::max(0.0f, cellRectW - margin.horizontal());
        float ih = std::max(0.0f, cellRectH - margin.vertical());

        // 在格内可用区重新测量（百分比子项以格内尺寸为基准）
        Size ms = child->measure(Constraints::loose(Size{iw, ih}));
        // 子项级 justifySelf/alignSelf 优先，否则继承容器 justifyItems/alignItems；
        // stretch 占满可用区（默认），start/center/end 按自身测量尺寸摆放
        const CrossAlign hAlign = child->props.justifySelf != CrossAlign::Auto ? child->props.justifySelf
                                                                               : container_.gridJustifyItems;
        const CrossAlign vAlign = child->props.alignSelf != CrossAlign::Auto ? child->props.alignSelf
                                                                              : container_.gridAlignItems;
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

// ============================================================================
// 容器属性运行时总线（columns/rows/columnGap/rowGap/gridAutoFlow/justifyItems/
// alignItems）：setProp / ref 绑定与 getProp 回显
// ============================================================================
std::string GridLayout::getProperty(const char *name) const {
    if (isContainerPropertyName(name, ContainerPropsKind::Grid))
        return getContainerProperty(container_, name, ContainerPropsKind::Grid);
    return View::getProperty(name);
}

bool GridLayout::setPropertyTyped(const char *name, const TypedProp &value) {
    if (isContainerPropertyName(name, ContainerPropsKind::Grid)) {
        if (!setContainerProperty(container_, name, value, ContainerPropsKind::Grid)) return false;
        markDirty();
        requestLayout();
        return true;
    }
    return View::setPropertyTyped(name, value);
}
