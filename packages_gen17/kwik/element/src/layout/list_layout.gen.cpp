// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>

#include "kwik/element/layout/list_layout.h"

#include "kwik/element/view.h"
#include "kwik/element/scroll_physics.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/element/layout/out_of_flow.h"
#include "kwik/element/layout/container_props_bus.h"
#include "kwik/render/graphics.h"
#include "kwik/event/event.h"
#include "kwik/core/log.h"

#include "kwik/std_umbrella.h"

namespace {
// List 百分比 padding 解析（基准：父内容宽；布局相缓存约束无界时回退自身 frame 宽）
EdgeInsets listResolvedPadding(const ListLayout &list) {
    const Constraints &lc = list.lastLayoutConstraints();
    float basis = lc.maxWidth < Constraints::INF ? lc.maxWidth : list.frame.width;
    return list.props.padding.resolved(basis);
}
}    // namespace

// ============================================================================
// ListLayout::onMeasure — 测量内容尺寸
// ============================================================================
Size ListLayout::onMeasure(Constraints constraints) {
    // 百分比 padding/margin 基准 = 父内容宽（约束有界取上限；否则显式宽/0）
    float padBasis = constraints.maxWidth < Constraints::INF ? constraints.maxWidth : props.width.value_or(0.0f);
    EdgeInsets pad = props.padding.resolved(padBasis);
    float padH = pad.horizontal();
    float padV = pad.vertical();

    // ① 确定列表自身尺寸（border-box）：显式 px / widthPct-heightPct / 缺省填满约束；
    // resolveEffectiveSize 统一处理百分比基准与 min/max 钳制
    const bool hasExplicitH = props.height.has_value() || props.heightPct.has_value();
    auto [selfW, selfH] = View::resolveEffectiveSize(props, constraints);

    // ② 内容区可用尺寸
    float contentAvailW = selfW - padH;
    if (contentAvailW < 0) contentAvailW = 0;
    float contentAvailH = selfH - padV;
    if (contentAvailH < 0) contentAvailH = 0;

    // ③ header/footer 测量（结果缓存，供 headerHeight/footerHeight 使用）
    if (header) headerMeasured_ = header->measure(Constraints::loose(Size{contentAvailW, constraints.maxHeight}));
    if (footer) footerMeasured_ = footer->measure(Constraints::loose(Size{contentAvailW, constraints.maxHeight}));

    // ④ 子项测量（流内累加；absolute 脱离流，仅按实际 frame 计入滚动范围）
    bool vert = (container_.scrollDir == ScrollDirection::Vertical);
    float childMaxW = 0, childSumH = 0;    // vertical accumulators
    float childSumW = 0, childMaxH = 0;    // horizontal accumulators
    float absExtentW = 0, absExtentH = 0;  // absolute 子项相对内容区原点的最大右/下边界
    float marginBasis = std::max(0.0f, contentAvailW);

    for (auto &child : children) {
        if (!child->props.visible) continue;
        if (child->props.absolute) {
            // absolute：不占流、不贡献父自动宽高；定位相对内容区（onLayout 同口径）
            Size absSize = child->measure(Constraints::loose(Size{contentAvailW, contentAvailH}));
            Rect r = solveOutOfFlow(child->props, absSize, 0.0f, 0.0f, contentAvailW, contentAvailH);
            absExtentW = std::max(absExtentW, r.x + r.width);
            absExtentH = std::max(absExtentH, r.y + r.height);
            continue;
        }
        float cMaxW = vert ? contentAvailW : std::numeric_limits<float>::max();
        float cMaxH = vert ? std::numeric_limits<float>::max() : contentAvailH;
        Size cs = child->measure(Constraints::loose(Size{cMaxW, cMaxH}));
        EdgeInsets cm = child->props.margin.resolved(marginBasis);

        if (vert) {
            childMaxW = std::max(childMaxW, cs.width + cm.horizontal());
            childSumH += cs.height + cm.vertical();
        } else {
            childSumW += cs.width + cm.horizontal();
            childMaxH = std::max(childMaxH, cs.height + cm.vertical());
        }

        if (container_.dividerHeight > 0) {
            if (vert)
                childSumH += container_.dividerHeight;
            else
                childSumW += container_.dividerHeight;
        }
    }

    // ⑤ 内容尺寸（决定滚动范围）：流内累加与 absolute 子项实际范围取并集
    if (vert)
        contentSize = Size{contentAvailW, std::max(childSumH, absExtentH)};
    else
        contentSize = Size{std::max(childSumW, absExtentW), contentAvailH};

    // ⑥ 最终尺寸：宽度显式/百分比/填满父约束；无显式高度时内容自适应 + padding + 首尾栏
    float hdrFtrH = headerHeight() + footerHeight();
    float resultW = selfW;
    float resultH = hasExplicitH ? selfH
                                 : std::min((vert ? childSumH : childMaxH) + padV + hdrFtrH, constraints.maxHeight);
    Size limited = applySizeLimits(props, {resultW, resultH});
    return constraints.constrain(limited);
}

// ============================================================================
// ListLayout::onLayout — 布局子项（含滚动偏移裁剪）
// ============================================================================
void ListLayout::onLayout() {
    const Constraints &lc = lastLayoutConstraints();
    float padBasis = lc.maxWidth < Constraints::INF ? lc.maxWidth : frame.width;
    EdgeInsets pad = props.padding.resolved(padBasis);
    float padH = pad.horizontal();
    float padV = pad.vertical();
    float contentX = frame.x + pad.left;
    float contentY = frame.y + pad.top;
    float availW = frame.width - padH;
    float availH = frame.height - padV;
    bool vert = (container_.scrollDir == ScrollDirection::Vertical);
    float marginBasis = std::max(0.0f, availW);

    // header 固定布局（顶部）
    if (header) {
        header->layout(Rect{contentX, contentY, availW, headerMeasured_.height});
        contentY += headerMeasured_.height;
    }

    // 子项布局（可滚动区域）：absolute 不占流位，连同表格子项一起跳过
    float xCursor = contentX, yCursor = contentY;
    for (std::size_t i = 0; i < children.size(); ++i) {
        auto &child = children[i];
        if (!child->props.visible) continue;
        if (child->props.absolute) continue;
        EdgeInsets cm = child->props.margin.resolved(marginBasis);

        Size cs = child->measure(Constraints::loose(
            Size{vert ? availW - cm.horizontal() : std::numeric_limits<float>::max(),
                 vert ? std::numeric_limits<float>::max() : availH - cm.vertical()}));

        if (vert) {
            float childW = availW - cm.horizontal();
            // x/y 统一为最终位置偏移：叠加在流式排布结果之上
            child->layout(Rect{contentX + cm.left + child->props.x,
                               yCursor + cm.top + child->props.y, childW, cs.height});
            yCursor += cs.height + cm.vertical();
        } else {
            float childH = availH - cm.vertical();
            child->layout(Rect{xCursor + cm.left + child->props.x,
                               contentY + cm.top + child->props.y, cs.width, childH});
            xCursor += cs.width + cm.horizontal();
        }

        if (container_.dividerHeight > 0 && i + 1 < children.size()) {
            if (vert)
                yCursor += container_.dividerHeight;
            else
                xCursor += container_.dividerHeight;
        }
    }

    // absolute 子项：共享定位器相对内容区（header 之后的滚动内容原点）定位，
    // 并计入滚动范围（可定位到流外并滚到可见）
    float absExtentW = 0, absExtentH = 0;
    for (auto &child : children) {
        if (!child->props.visible || !child->props.absolute) continue;
        Size cs = child->measure(Constraints::loose(Size{availW, availH}));
        Rect r = solveOutOfFlow(child->props, cs, contentX, contentY, availW, availH);
        child->layout(r);
        absExtentW = std::max(absExtentW, r.x - contentX + r.width);
        absExtentH = std::max(absExtentH, r.y - contentY + r.height);
    }

    // 更新 contentSize（基于实际布局：流内容 + absolute 实际范围并集）
    if (vert)
        contentSize = Size{availW, std::max(yCursor - contentY, absExtentH)};
    else
        contentSize = Size{std::max(xCursor - contentX, absExtentW), availH};

    // footer 固定布局（底部）
    if (footer) {
        footer->layout(Rect{contentX, frame.y + frame.height - pad.bottom - footerMeasured_.height, availW,
                            footerMeasured_.height});
    }

    // 约束滚动偏移不过界
    float maxScrollX = std::max(0.0f, contentSize.width - availW);
    float maxScrollY = std::max(0.0f, contentSize.height - availH);
    scrollOffset.x = std::clamp(scrollOffset.x, 0.0f, maxScrollX);
    scrollOffset.y = std::clamp(scrollOffset.y, 0.0f, maxScrollY);
}

// ============================================================================
// ListLayout::onDraw — 绘制背景 + header + 可滚动内容区 + footer
// ============================================================================
void ListLayout::onDraw(Graphics &g) {
    if (!props.visible) return;

    g.save();    // transform/opacity 由 View::encodeList 统一应用

    bool vert = (container_.scrollDir == ScrollDirection::Vertical);
    const Constraints &lc = lastLayoutConstraints();
    float padBasis = lc.maxWidth < Constraints::INF ? lc.maxWidth : frame.width;
    EdgeInsets pad = props.padding.resolved(padBasis);
    float marginBasis = std::max(0.0f, frame.width - pad.horizontal());

    // ── 实际可用区域（与 onLayout 保持一致） ──────────
    float contentX = frame.x + pad.left;
    float contentY = frame.y + pad.top;
    float availW = frame.width - pad.horizontal();
    float availH = frame.height - pad.vertical();

    // ① 背景 + 阴影 + 边框（固定坐标系）
    Rect drawRect = frame;
    if (props.shadow.has_value()) g.drawShadow(drawRect, props.borderRadius, *props.shadow);
    if (props.background.isVisible()) g.drawRoundedRect(drawRect, props.borderRadius, props.background);
    if (props.borderWidth > 0 && props.borderStyle != BorderStyle::None) {
        g.drawRoundedRectStroke(drawRect, props.borderRadius, props.borderColor, props.borderWidth);
    }

    // ② header（固定，不滚动）
    if (header) {
        Rect hdrRect = {contentX, contentY, availW, header->frame.height};
        g.save();
        g.clipRoundedRect(hdrRect, 0);
        header->drawForced(g);
        g.restore();
    }

    // ③ 内容区（可滚动，带裁剪）
    float clipX = contentX;
    float clipY = contentY + headerHeight();
    float clipW = availW;
    float clipH = availH - headerHeight() - footerHeight();
    Rect clipRect = {clipX, clipY, clipW, clipH};

    g.save();
    g.clipRoundedRect(clipRect, 0);
    g.translate(-scrollOffset.x, -scrollOffset.y);

    // ↓↓↓ 新增：可视窗口（把裁剪区换算回未滚动的布局坐标系）
    Rect visRect = {clipX + scrollOffset.x, clipY + scrollOffset.y, clipW, clipH};

    // 绘制子项 + 分割线：同级按 z 稳定升序（与 View::iterateChildren 同口径），
    // 分割线跟随对应子项一起绘制，是否绘制仍按原声明索引 i（末项无分割线）
    auto paintChildAt = [&](std::size_t i) {
        if (!children[i]->frame.intersects(visRect)) return;    // 容器自管剔除（滚动感知）
        children[i]->drawForced(g);                             // 跳过全局脏区剔除

        // divider 绘制（margin 百分比按内容宽解析）
        if (container_.dividerColor.isVisible() && container_.dividerHeight > 0 && i + 1 < children.size()) {
            Rect &childFrame = children[i]->frame;
            EdgeInsets cm = children[i]->props.margin.resolved(marginBasis);
            if (vert) {
                float divY = childFrame.y + childFrame.height + cm.bottom;
                Rect divRect = {contentX, divY, availW, container_.dividerHeight};
                g.drawRect(divRect, container_.dividerColor);
            } else {
                float divX = childFrame.x + childFrame.width + cm.right;
                Rect divRect = {divX, contentY, container_.dividerHeight, availH};
                g.drawRect(divRect, container_.dividerColor);
            }
        }
    };
    bool needSort = false;
    for (auto &c : children) {
        if (c->props.z != 0) { needSort = true; break; }
    }
    if (needSort) {
        std::vector<std::size_t> order(children.size());
        for (std::size_t i = 0; i < children.size(); ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
            return children[a]->props.z < children[b]->props.z;
        });
        for (std::size_t i : order) paintChildAt(i);
    } else {
        for (std::size_t i = 0; i < children.size(); ++i) paintChildAt(i);
    }

    g.restore();    // 恢复裁剪 + 变换

    // ④ footer（固定，不滚动）
    if (footer) {
        Rect ftrRect = {contentX, frame.y + frame.height - pad.bottom - footer->frame.height, availW,
                        footer->frame.height};
        g.save();
        g.clipRoundedRect(ftrRect, 0);
        footer->drawForced(g);
        g.restore();
    }

    g.restore();
}

// ============================================================================
// ListLayout::onEvent — Scroll 不在此消费：事件链阶段②（event.cpp）已按
// scrollable/applyScroll 统一接管滚动（含到边界交祖先的嵌套语义）。此处若
// 再应用一次，命中 List 本体时滚速 ×2、边界 consumed 失真——与 ScrollView
// 的"applyScroll 由分发链调用、不消费 onEvent"纪律对齐。
// ============================================================================
bool ListLayout::onEvent(const DispatchEvent &event) {
    return View::onEvent(event);
}

void ListLayout::resolveThemeDefaults() {
    auto &t = theme();
    auto &tokens = props.themeTokens;
    auto c = [&](const char *p, Color &v) {
        auto it = tokens.find(p);
        if (it != tokens.end() && t.resolveToken(it->second)) {
            v = *t.resolveToken(it->second);
            return true;
        }
        return false;
    };
    if (!c("dividerColor", container_.dividerColor))
        if (container_.dividerColor.isTransparent()) container_.dividerColor = t.colors.divider;
}

// ============================================================================
// ListLayout::applyScroll — 平滑滚动 + 方向降级（返回是否完整消费——
// 未被边界打折返回 true；到边界返回 false，事件链交祖先继续）
//
// markAllDirty 必须在事件时（绘制前）调用，不能在 onDraw 里补标：
// 行子树（孙级 Text 等）若不随滚动重编，会把构建期旧快照挂进新清单
// （命令烘焙于旧 scroll 矩阵、包含盒记在未滚动内容系）→ 回放期被屏幕系
// 伤害带整棵剔除或被行裁剪切掉 → 滚动后行内容消失。对齐
// ScrollView::setScroll markAllDirty（scroll_view.cpp）；编码期补标会把
// 已消费的祖先 subtreeDirty_ 重新置位 → 无事件帧级联重建且行在 identity
// 矩阵下重编（rebuild 分支无 translate）→ 幽灵帧。
// ============================================================================
bool ListLayout::applyScroll(float dx, float dy, ScrollDeltaMode mode) {
    if (!isEnabled()) return false;    // disabled 容器不响应滚轮
    EdgeInsets pad = listResolvedPadding(*this);
    // 单位归一：Line=行格×30（既有手感）/ Pixel=像素直滚 / Page=列表视口页
    if (container_.scrollDir == ScrollDirection::Vertical) {
        const float extent = std::max(1.0f, frame.height - pad.vertical() - headerHeight() - footerHeight());
        float factor = -30.0f;
        if (mode == ScrollDeltaMode::Pixel) factor = -1.0f;
        else if (mode == ScrollDeltaMode::Page) factor = -extent;
        const float before = scrollOffset.y;
        const float used = (dy != 0 ? dy : dx) * factor;
        float maxY = std::max(0.0f, contentSize.height - extent);
        scrollOffset.y = std::clamp(before + used, 0.0f, maxY);
        markAllDirty();
        return std::abs(scrollOffset.y - before) >= std::abs(used) - 0.5f;    // 完整消费判定
    }
    const float extent = std::max(1.0f, frame.width - pad.horizontal() - headerWidth() - footerWidth());
    float factor = -30.0f;
    if (mode == ScrollDeltaMode::Pixel) factor = -1.0f;
    else if (mode == ScrollDeltaMode::Page) factor = -extent;
    const float before = scrollOffset.x;
    const float used = (dx != 0 ? dx : dy) * factor;
    float maxX = std::max(0.0f, contentSize.width - extent);
    scrollOffset.x = std::clamp(before + used, 0.0f, maxX);
    markAllDirty();
    return std::abs(scrollOffset.x - before) >= std::abs(used) - 0.5f;
}

// ============================================================================
// ListLayout::dragScrollBy — 拖拽交递入口（内层越界剩余量交给本容器）
// 单轴容器：只消费本轴界内可走段，另一轴原样返回（交递链继续上探）。
// 与 applyScroll 同口径在事件时 markAllDirty（绘制前重编行子树）。
// ============================================================================
Point ListLayout::dragScrollBy(float dx, float dy) {
    EdgeInsets pad = listResolvedPadding(*this);
    if (container_.scrollDir == ScrollDirection::Vertical) {
        const float maxY = std::max(0.0f, contentSize.height
                                                - (frame.height - pad.vertical() - headerHeight()
                                                   - footerHeight()));
        const float used = ScrollPhysics::consumeDragDelta(scrollOffset.y, dy, maxY);
        if (used != 0.0f) {
            scrollOffset.y += used;
            markAllDirty();
        }
        return {0.0f, used};
    }
    const float maxX = std::max(0.0f, contentSize.width
                                            - (frame.width - pad.horizontal() - headerWidth()
                                               - footerWidth()));
    const float used = ScrollPhysics::consumeDragDelta(scrollOffset.x, dx, maxX);
    if (used != 0.0f) {
        scrollOffset.x += used;
        markAllDirty();
    }
    return {used, 0.0f};
}

// ============================================================================
// ListLayout::hitTest — 子 frame 为内容坐标（onDraw 平移 -scrollOffset），
// 命中点先转回内容系；并遵循 pointerEvents（none/box-none）与滚动裁剪区：
// 仅内容裁剪区内的点可命中滚动子项，padding 边带与首尾栏带不穿透到子项。
// ============================================================================
EventTarget *ListLayout::hitTest(Point p) {
    if (!props.visible || !frame.contains(p)) return nullptr;
    if (hitTestNone()) return nullptr;    // pointerEvents:none → 整体放行

    EdgeInsets pad = listResolvedPadding(*this);
    const float contentX = frame.x + pad.left;
    const float contentY = frame.y + pad.top;
    const float availW = std::max(0.0f, frame.width - pad.horizontal());
    const float availH = std::max(0.0f, frame.height - pad.vertical());
    const float hdrH = headerHeight();
    const float ftrH = footerHeight();

    // header/footer 固定在屏幕坐标系，优先命中；各自绘制裁剪在首尾栏带内
    if (header) {
        Rect hdrRect{contentX, contentY, availW, hdrH};
        if (hdrRect.contains(p)) {
            if (auto *h = header->hitTest(p)) return h;
        }
    }
    if (footer) {
        Rect ftrRect{contentX, frame.y + frame.height - pad.bottom - ftrH, availW, ftrH};
        if (ftrRect.contains(p)) {
            if (auto *f = footer->hitTest(p)) return f;
        }
    }

    // 滚动内容区裁剪：与 onDraw 的 clipRect 同域（扣 padding + header/footer）
    const Rect clipRect{contentX, contentY + hdrH, availW, std::max(0.0f, availH - hdrH - ftrH)};
    if (clipRect.contains(p)) {
        const Point content = {p.x + scrollOffset.x, p.y + scrollOffset.y};
        // 同级按 z 稳定降序命中（高 z 在上层优先）；无 z 差异逆序 = 后声明者优先
        bool needSort = false;
        for (auto &c : children) {
            if (c->props.z != 0) { needSort = true; break; }
        }
        if (needSort) {
            std::vector<View *> sorted;
            sorted.reserve(children.size());
            for (auto &c : children) sorted.push_back(c.get());
            std::stable_sort(sorted.begin(), sorted.end(), [](View *a, View *b) { return a->props.z > b->props.z; });
            for (auto *c : sorted) {
                if (auto *h = c->hitTest(content)) return h;
            }
        } else {
            for (auto it = children.rbegin(); it != children.rend(); ++it) {    // 逆序：后添加者在上层
                if (auto *h = (*it)->hitTest(content)) return h;
            }
        }
    }
    // 空白/边带：box-none 放行，auto 命中原容器
    return hitTestSelfAllowed() ? this : nullptr;
}

// ============================================================================
// ListLayout::setPropertyTyped — scrollX/scrollY 命令式通路（定位/贴底/动画）
// markAllDirty 对齐 applyScroll：命令式滚动同样必须重编行子树
// ============================================================================
// ============================================================================
// getProperty / setPropertyTyped — scrollX/scrollY + ContainerProps 运行时总线
// ============================================================================
std::string ListLayout::getProperty(const char *name) const {
    if (strcmp(name, "scrollX") == 0) return std::to_string(scrollOffset.x);
    if (strcmp(name, "scrollY") == 0) return std::to_string(scrollOffset.y);
    if (isContainerPropertyName(name, ContainerPropsKind::List))
        return getContainerProperty(container_, name, ContainerPropsKind::List);
    return View::getProperty(name);
}

bool ListLayout::setPropertyTyped(const char *name, const TypedProp &value) {
    if (strcmp(name, "scrollX") == 0 || strcmp(name, "scrollY") == 0) {
        auto v = typedToFloat(value);
        if (!v) return false;
        EdgeInsets pad = listResolvedPadding(*this);
        if (name[6] == 'X') {
            float maxX = std::max(0.0f, contentSize.width - (frame.width - pad.horizontal() -
                                                             headerWidth() - footerWidth()));
            scrollOffset.x = std::clamp(*v, 0.0f, maxX);
        } else {
            float maxY = std::max(0.0f, contentSize.height - (frame.height - pad.vertical() -
                                                               headerHeight() - footerHeight()));
            scrollOffset.y = std::clamp(*v, 0.0f, maxY);
        }
        markAllDirty();
        return true;
    }
    if (isContainerPropertyName(name, ContainerPropsKind::List)) {
        if (!setContainerProperty(container_, name, value, ContainerPropsKind::List)) return false;
        markDirty();
        requestLayout();
        return true;
    }
    return View::setPropertyTyped(name, value);
}
