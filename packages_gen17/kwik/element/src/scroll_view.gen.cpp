// ============================================================================
// scroll_view.cpp — ScrollView 通用滚动视口实现
//
// 三块核心：
//   ① onMeasure/onLayout   — 子节点不干预布局：普通子项按内容原点 + x/y 摆放，
//                            position:"absolute" 走共享脱离流定位器（inset 相对内容区）；
//                            内容总尺寸按实际 frame 包围盒计算
//   ② onDraw               — 裁剪视口 + translate(-scrollOffset) + 可视剔除 + drawForced
//   ③ onEvent/hitTest      — 滚动条拖拽（PointerDown/Pan*）+ 点轨道跳转 + 视口内命中
// ============================================================================

// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>


#include "kwik/element/scroll_view.h"

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/element/layout/out_of_flow.h"
#include "kwik/render/graphics.h"
#include "kwik/event/event.h"
#include "kwik/element/scroll_physics.h"

#include "kwik/std_umbrella.h"

namespace {
// 拖拽速度 EMA 平滑系数（新采样权重——偏重最近位移，跟手；与 Table 同源）
constexpr float kVelEma = 0.6f;
}    // namespace

// ============================================================================
// 视口 / 轨道几何
// ============================================================================

// 解析 padding（百分比基准 = 父内容宽；布局相缓存约束无界时回退自身 frame 宽）
EdgeInsets ScrollView::layoutPadding() const {
    const Constraints &lc = lastLayoutConstraints();
    float basis = lc.maxWidth < Constraints::INF ? lc.maxWidth : frame.width;
    return props.padding.resolved(basis);
}

Rect ScrollView::viewport() const {
    // 滚动条条带常驻保留（无论是否溢出），保证布局稳定（与 showScrollbar 开关联动）
    float barW = hasVBar() ? sp_.scrollbarThickness : 0.0f;
    float barH = hasHBar() ? sp_.scrollbarThickness : 0.0f;
    EdgeInsets pad = layoutPadding();
    return {frame.x + pad.left, frame.y + pad.top, std::max(0.0f, frame.width - pad.horizontal() - barW),
            std::max(0.0f, frame.height - pad.vertical() - barH)};
}

Rect ScrollView::vTrack() const {
    Rect vp = viewport();
    EdgeInsets pad = layoutPadding();
    return {frame.right() - pad.right - sp_.scrollbarThickness, vp.y, sp_.scrollbarThickness, vp.height};
}

Rect ScrollView::hTrack() const {
    Rect vp = viewport();
    EdgeInsets pad = layoutPadding();
    return {vp.x, frame.bottom() - pad.bottom - sp_.scrollbarThickness, vp.width, sp_.scrollbarThickness};
}

// ============================================================================
// 子节点测量约束 — 按滚动方向决定有界轴
// ============================================================================
Constraints ScrollView::childConstraints(float availW, float availH) const {
    switch (sp_.direction) {
    case ScrollDirection::Horizontal: return Constraints::loose(Size{Constraints::INF, availH});    // 宽无界，高=视口
    case ScrollDirection::Both: return Constraints::expansive();      // 双轴无界（大画布）
    default:                                                          // Vertical
        return Constraints::loose(Size{availW, Constraints::INF});    // 宽=视口，高无界
    }
}

// ============================================================================
// 子节点目标 frame — 自由摆放 / absolute 统一入口
// 普通子项：内容原点 + x/y + margin；absolute：共享定位器相对内容区（x/y 由定位器叠加）
// 返回相对内容区坐标系的矩形（contentX/contentY 传 0 时用于测量预算）
// ============================================================================
static Rect scrollChildRect(const ViewProps &p, const EdgeInsets &margin, Size cs, float contentX, float contentY,
                            float areaW, float areaH) {
    if (p.absolute) return solveOutOfFlow(p, cs, contentX, contentY, areaW, areaH);
    return Rect{contentX + p.x + margin.left, contentY + p.y + margin.top, cs.width, cs.height};
}

// 内容总尺寸（相对内容区原点）：按子项实际 frame 的右/下边界取并集
static Size scrollContentExtent(const std::vector<std::unique_ptr<View>> &children, float originX, float originY,
                                float marginBasis) {
    float maxW = 0.0f, maxH = 0.0f;
    for (const auto &child : children) {
        if (!child->props.visible) continue;
        const Rect &f = child->frame;
        EdgeInsets m = child->props.absolute ? EdgeInsets{} : child->props.margin.resolved(marginBasis);
        maxW = std::max(maxW, f.x - originX + f.width + m.right);
        maxH = std::max(maxH, f.y - originY + f.height + m.bottom);
    }
    return {maxW, maxH};
}

// ============================================================================
// onMeasure — 视口尺寸固定；内容尺寸按子项预测 frame 计算（onLayout 再按实际 frame 刷新）
// ============================================================================
Size ScrollView::onMeasure(Constraints constraints) {
    // ① 视口尺寸：显式 px / widthPct-heightPct（基准父 content）/ 缺省填满父约束，
    // min/max 宽高统一钳制（resolveEffectiveSize 含 border-box 尺寸解析）
    auto [selfW, selfH] = View::resolveEffectiveSize(props, constraints);
    // padding 百分比基准 = 父内容宽
    float padBasis = constraints.maxWidth < Constraints::INF ? constraints.maxWidth : props.width.value_or(0.0f);
    EdgeInsets pad = props.padding.resolved(padBasis);

    // ② 可用内容区 = 视口 - padding - 滚动条占位
    float barW = hasVBar() ? sp_.scrollbarThickness : 0.0f;
    float barH = hasHBar() ? sp_.scrollbarThickness : 0.0f;
    float availW = std::max(0.0f, selfW - pad.horizontal() - barW);
    float availH = std::max(0.0f, selfH - pad.vertical() - barH);
    float marginBasis = std::max(0.0f, availW);

    // ③ 测量子节点并按最终摆放规则预算内容包围盒（absolute 相对内容区，普通子项内容原点 + x/y）
    float maxW = 0.0f, maxH = 0.0f;
    for (auto &child : children) {
        if (!child->props.visible) continue;
        Size cs = child->measure(childConstraints(availW, availH));
        EdgeInsets margin = child->props.absolute ? EdgeInsets{} : child->props.margin.resolved(marginBasis);
        Rect r = scrollChildRect(child->props, margin, cs, 0.0f, 0.0f, availW, availH);
        maxW = std::max(maxW, r.x + r.width + (child->props.absolute ? 0.0f : margin.right));
        maxH = std::max(maxH, r.y + r.height + (child->props.absolute ? 0.0f : margin.bottom));
    }
    contentSize_ = {maxW, maxH};

    // ④ 自身尺寸固定（显式/百分比/填满约束已含 min/max；末尾服从父约束）
    return constraints.constrain({selfW, selfH});
}

// ============================================================================
// onLayout — 普通子项内容原点 + x/y；absolute 共享定位器；contentSize_ 按实际 frame 包围盒刷新
// ============================================================================
void ScrollView::onLayout() {
    EdgeInsets pad = layoutPadding();
    float contentX = frame.x + pad.left;
    float contentY = frame.y + pad.top;
    Rect vp = viewport();
    float marginBasis = std::max(0.0f, frame.width - pad.horizontal());

    for (auto &child : children) {
        if (!child->props.visible) continue;
        Size cs = child->measure(childConstraints(vp.width, vp.height));
        EdgeInsets margin = child->props.absolute ? EdgeInsets{} : child->props.margin.resolved(marginBasis);
        // 子节点 frame 使用"未滚动坐标系"（与 onDraw 的 translate(-scrollOffset) 对应）
        child->layout(scrollChildRect(child->props, margin, cs, contentX, contentY, vp.width, vp.height));
    }
    // 内容总尺寸由实际 frame 包围盒计算（含 absolute 定位/拉伸与 x/y 偏移后的真实范围）
    contentSize_ = scrollContentExtent(children, contentX, contentY, marginBasis);

    clampScroll();
}

// ============================================================================
// onDraw — 背景 + 裁剪视口滚动内容 + 滚动条
// ============================================================================
void ScrollView::onDraw(Graphics &g) {
    if (!props.visible) return;

    g.save();    // transform/opacity 由 View::encodeList 统一应用

    // ① 背景 + 阴影 + 边框（固定坐标系，同 ListLayout；统一交互态样式覆盖）
    Rect drawRect = frame;
    if (auto shadow = interactionShadow(props.shadow); shadow.has_value())
        g.drawShadow(drawRect, props.borderRadius, *shadow);
    Color baseBg = interactionBackground(props.background);
    if (baseBg.isVisible()) g.drawRoundedRect(drawRect, props.borderRadius, baseBg);
    drawStateLayer(g);
    if (props.borderWidth > 0 && props.borderStyle != BorderStyle::None) {
        g.drawRoundedRectStroke(drawRect, props.borderRadius, interactionBorderColor(props.borderColor),
                                props.borderWidth);
    }

    // ② 内容区：裁剪视口 → 平移 -scrollOffset → 可视剔除 → drawForced
    //    镜像 list_layout.cpp:188-215 的成熟模式（滚动容器通用）
    Rect vp = viewport();
    g.save();
    g.clipRoundedRect(vp, 0);
    g.translate(-scrollOffset_.x, -scrollOffset_.y);

    // 可视窗口：把裁剪区换算回未滚动坐标系，供子节点剔除（滚动感知）
    Rect visRect = {vp.x + scrollOffset_.x, vp.y + scrollOffset_.y, vp.width, vp.height};

    // 同级 z 序：与 View::iterateChildren 同口径（稳定升序，同 z 保持声明序）；
    // 无 z 差异走原声明序遍历，避免每帧分配排序数组
    auto paintChild = [&](View *c) {
        if (!c->frame.intersects(visRect)) return;    // 容器自管剔除（滚动感知）
        c->drawForced(g);                             // 跳过全局脏区剔除（恒录制）
    };
    bool needSort = false;
    for (auto &c : children) {
        if (c->props.z != 0) { needSort = true; break; }
    }
    if (needSort) {
        std::vector<View *> sorted;
        sorted.reserve(children.size());
        for (auto &c : children) sorted.push_back(c.get());
        std::stable_sort(sorted.begin(), sorted.end(), [](View *a, View *b) { return a->props.z < b->props.z; });
        for (auto *c : sorted) paintChild(c);
    } else {
        for (auto &c : children) paintChild(c.get());
    }
    g.restore();    // 恢复裁剪 + 变换

    // ③ 滚动条（仅内容溢出时绘制）
    updateThumbs();
    if (sp_.showScrollbar) {
        float overflowV = contentSize_.height - vp.height;
        float overflowH = contentSize_.width - vp.width;
        // 滚动条拖拽是特殊子区域 pressed 态：拖拽中滑块压暗（不走组件级状态）
        Color thumbColor = (draggingV_ || draggingH_) ? interactionTone(sp_.scrollbarColor, 0.78f)
                                                      : sp_.scrollbarColor;
        if (hasVBar() && overflowV > 0.5f) {
            if (sp_.scrollbarTrackColor.isVisible()) g.drawRect(vTrack(), sp_.scrollbarTrackColor);
            g.drawRoundedRect(vThumb_, sp_.scrollbarThickness * 0.5f, thumbColor);    // 胶囊滑块
        }
        if (hasHBar() && overflowH > 0.5f) {
            if (sp_.scrollbarTrackColor.isVisible()) g.drawRect(hTrack(), sp_.scrollbarTrackColor);
            g.drawRoundedRect(hThumb_, sp_.scrollbarThickness * 0.5f, thumbColor);
        }
    }

    g.restore();
}

// ============================================================================
// hitTest — 滚动条接管 + 视口内内容命中（滚动偏移换算）
// ============================================================================
EventTarget *ScrollView::hitTest(Point p) {
    if (!props.visible) return nullptr;
    if (hitTestNone()) return nullptr;    // pointerEvents:none → 整体放行
    if (!frame.contains(p)) return nullptr;

    // ① 滚动条条带（滑块 + 轨道）→ 自身接管（拖拽 / 点轨道跳转）
    //    box-none：自身不参与命中，滚动条一并放行
    if (sp_.showScrollbar && hitTestSelfAllowed()) {
        if ((hasVBar() && vThumb_.contains(p)) || (hasHBar() && hThumb_.contains(p))) return this;
        if ((hasVBar() && vTrack().contains(p)) || (hasHBar() && hTrack().contains(p))) return this;
    }

    // ② 视口外（滚动条留白 / frame 边角）不命中
    if (!viewport().contains(p)) return nullptr;

    // ③ 内容区：把滚动偏移加回，换算到未滚动坐标系后再逐子命中
    //    （子节点 frame 是未滚动坐标，屏幕位置 = frame - scrollOffset）
    Point eff = {p.x + scrollOffset_.x, p.y + scrollOffset_.y};
    bool needSort = false;
    for (auto &c : children) {
        if (c->props.z != 0) {
            needSort = true;
            break;
        }
    }
    if (needSort) {
        std::vector<View *> sorted;
        for (auto &c : children) sorted.push_back(c.get());
        std::stable_sort(sorted.begin(), sorted.end(), [](View *a, View *b) { return a->props.z > b->props.z; });
        for (auto *c : sorted) {
            if (auto *hit = c->hitTest(eff)) return hit;
        }
    } else {
        for (auto it = children.rbegin(); it != children.rend(); ++it) {    // 逆序 = 后添加在上层
            if (auto *hit = (*it)->hitTest(eff)) return hit;
        }
    }
    return hitTestSelfAllowed() ? this : nullptr;    // 视口内空白 → 自身（box-none 放行）
}

// ============================================================================
// onEvent — 滚动条拖拽（PointerDown 开始 / PanMove 跟随 / PanEnd 释放）
//         + 内容拖拽平移（PanBegin/Move/End，越界橡皮筋，释放 fling/回弹）
// ============================================================================
bool ScrollView::onEvent(const DispatchEvent &event) {
    updateInteractionState(event);    // 通用 hover/pressed 状态跟踪（显式样式可用）
    switch (event.type) {
    case DispatchEvent::Type::PointerDown: {
        if (!sp_.showScrollbar) return View::onEvent(event);
        Point p{event.globalX, event.globalY};

        // 命中滑块 → 开始拖拽（PanMove 用比例公式让滑块跟随指针 1:1）
        if (hasVBar() && vThumb_.contains(p)) {
            draggingV_ = true;
            dragGrabY_ = p.y - vThumb_.y;
            return true;
        }
        if (hasHBar() && hThumb_.contains(p)) {
            draggingH_ = true;
            dragGrabX_ = p.x - hThumb_.x;
            return true;
        }

        // 命中轨道空白 → 滑块跳到指针处并继续拖拽
        Rect vp = viewport();
        if (hasVBar() && vTrack().contains(p) && !vThumb_.contains(p)) {
            float maxY = std::max(0.0f, contentSize_.height - vp.height);
            float maxTravel = std::max(0.0f, vp.height - vThumb_.height);
            float ratio = maxTravel > 0 ? (p.y - vp.y - vThumb_.height * 0.5f) / maxTravel : 0.0f;
            setScroll(scrollOffset_.x, std::clamp(ratio * maxY, 0.0f, maxY));
            draggingV_ = true;
            dragGrabY_ = vThumb_.height * 0.5f;    // 滑块居中，后续 1:1 一致
            return true;
        }
        if (hasHBar() && hTrack().contains(p) && !hThumb_.contains(p)) {
            float maxX = std::max(0.0f, contentSize_.width - vp.width);
            float maxTravel = std::max(0.0f, vp.width - hThumb_.width);
            float ratio = maxTravel > 0 ? (p.x - vp.x - hThumb_.width * 0.5f) / maxTravel : 0.0f;
            setScroll(std::clamp(ratio * maxX, 0.0f, maxX), scrollOffset_.y);
            draggingH_ = true;
            dragGrabX_ = hThumb_.width * 0.5f;
            return true;
        }
        return View::onEvent(event);
    }

    case DispatchEvent::Type::PanBegin: {
        if (draggingV_ || draggingH_) return true;    // 滚动条拖拽在途，不重置
        // 无可滚轴（内容不溢出）时不接管——事件继续上溯外层可滚容器
        //（嵌套滚动：内层撑不下内容才吃拖拽）
        Rect vp = viewport();
        bool anyAxis = (canScrollX() && contentSize_.width > vp.width + 0.5f) ||
                       (canScrollY() && contentSize_.height > vp.height + 0.5f);
        if (!anyAxis) return View::onEvent(event);
        // 内容拖拽平移开始：打断物理动画，原始偏移累加器从当前显示值起步
        contentDragging_ = true;
        handoffTargetX_ = nullptr;    // 新手势：交递归属复位
        handoffTargetY_ = nullptr;
        physX_.stop();
        physY_.stop();
        // 后代手势接管：停掉祖先惯性/回弹，避免外容器在本手势期间继续写偏移
        for (EventTarget *v = parent(); v; v = v->parent()) v->stopScrollAnimation();
        dragRaw_ = scrollOffset_;
        dragLastPan_ = {event.panDx, event.panDy};    // 契约：Begin 恒 0
        dragLastT_ = event.timestamp;
        dragVelX_ = dragVelY_ = 0;
        return true;
    }

    case DispatchEvent::Type::PanMove: {
        // ① 滚动条拖拽：滑块 1:1 跟随指针
        if (draggingV_ || draggingH_) {
            Rect vp = viewport();
            if (draggingV_) {
                if (event.globalY >= vp.y && event.globalY <= vp.bottom()) {
                    float maxY = std::max(0.0f, contentSize_.height - vp.height);
                    float maxTravel = std::max(0.0f, vp.height - vThumb_.height);
                    float ratio = maxTravel > 0 ? (event.globalY - dragGrabY_ - vp.y) / maxTravel : 0.0f;
                    setScroll(scrollOffset_.x, std::clamp(ratio * maxY, 0.0f, maxY));
                }
            }
            if (draggingH_) {
                if (event.globalX >= vp.x && event.globalX <= vp.right()) {
                    float maxX = std::max(0.0f, contentSize_.width - vp.width);
                    float maxTravel = std::max(0.0f, vp.width - hThumb_.width);
                    float ratio = maxTravel > 0 ? (event.globalX - dragGrabX_ - vp.x) / maxTravel : 0.0f;
                    setScroll(std::clamp(ratio * maxX, 0.0f, maxX), scrollOffset_.y);
                }
            }
            return true;
        }
        // ② 内容拖拽平移：原始偏移累加（不夹紧），越界显示值过橡皮筋阻尼
        if (contentDragging_) {
            float dx = event.panDx - dragLastPan_.x;    // 本帧指针位移（右/下为正）
            float dy = event.panDy - dragLastPan_.y;

            // 指针速度采样（EMA 平滑，dt 毫秒级抖动防护）
            std::uint64_t dt = event.timestamp - dragLastT_;
            if (dt > 0) {
                float k = 1000.0f / static_cast<float>(dt);    // px → px/s
                dragVelX_ = dragVelX_ * (1.0f - kVelEma) + dx * k * kVelEma;
                dragVelY_ = dragVelY_ * (1.0f - kVelEma) + dy * k * kVelEma;
            }
            dragLastPan_ = {event.panDx, event.panDy};
            dragLastT_ = event.timestamp;

            // 指针右/下移 → 内容左/上滚（偏移增大）
            Rect vp = viewport();
            const float maxX = canScrollX() ? std::max(0.0f, contentSize_.width - vp.width) : 0.0f;
            const float maxY = canScrollY() ? std::max(0.0f, contentSize_.height - vp.height) : 0.0f;

            // 内层先消费“界内→边界”段；越界橡皮筋态只允许回界，不回交
            // 祖先（否则越界显示与祖先滚动互相拉扯）。非本容器轴的位移
            // 直接进入交递链（横向内层可带动纵向外层）。
            const float wantX = -dx;
            const float wantY = -dy;
            const float usedX = canScrollX() ? ScrollPhysics::consumeDragDelta(dragRaw_.x, wantX, maxX) : 0.0f;
            const float usedY = canScrollY() ? ScrollPhysics::consumeDragDelta(dragRaw_.y, wantY, maxY) : 0.0f;
            dragRaw_.x += usedX;
            dragRaw_.y += usedY;

            float remX = wantX - usedX;
            float remY = wantY - usedY;
            // 自吞该轴 → 惯性归内层；只有越界交递的轴改归最后消费的祖先
            if (usedX != 0.0f) handoffTargetX_ = nullptr;
            if (usedY != 0.0f) handoffTargetY_ = nullptr;
            if (remX != 0.0f || remY != 0.0f) {
                EventTarget *consumerX = nullptr, *consumerY = nullptr;
                const Point handed = handoffDragScroll(remX, remY, &consumerX, &consumerY);
                if (handed.x != 0.0f) {
                    handoffTargetX_ = consumerX;
                    remX -= handed.x;
                } else if (remX != 0.0f) {
                    handoffTargetX_ = nullptr;    // 无人接：尾部归内层橡皮筋
                }
                if (handed.y != 0.0f) {
                    handoffTargetY_ = consumerY;
                    remY -= handed.y;
                } else if (remY != 0.0f) {
                    handoffTargetY_ = nullptr;
                }
            }
            // 无人接的尾部留在内层原始偏移（仅本容器可滚轴允许橡皮筋）
            if (canScrollX()) dragRaw_.x += remX;
            if (canScrollY()) dragRaw_.y += remY;

            float shownX = dragRaw_.x, shownY = dragRaw_.y;
            if (canScrollX()) {
                if (shownX < 0) shownX = -ScrollPhysics::rubberBandDelta(-shownX, vp.width);
                else if (shownX > maxX) shownX = maxX + ScrollPhysics::rubberBandDelta(shownX - maxX, vp.width);
            }
            if (canScrollY()) {
                if (shownY < 0) shownY = -ScrollPhysics::rubberBandDelta(-shownY, vp.height);
                else if (shownY > maxY) shownY = maxY + ScrollPhysics::rubberBandDelta(shownY - maxY, vp.height);
            }
            setScrollRaw(shownX, shownY);
            return true;
        }
        return View::onEvent(event);
    }

    case DispatchEvent::Type::PointerUp:
    case DispatchEvent::Type::PointerCancel:
    case DispatchEvent::Type::PanEnd: {
        // ① 滚动条释放
        if (draggingV_ || draggingH_) {
            draggingV_ = draggingH_ = false;
            markAllDirty();    // 释放帧底图会擦整片，干净子孙须一并重录，否则白屏
            return true;
        }
        // ② 内容拖拽释放 → fling / 回弹（Up/Cancel 双路收尾，防 PanEnd 缺席）
        if (contentDragging_) {
            contentDragging_ = false;
            endContentDrag();
            return true;
        }
        return View::onEvent(event);
    }

    default: return View::onEvent(event);
    }
}

// ============================================================================
// applyScroll — 滚轮滚动（EventDispatcher 阶段②调用，单次应用，不消费 onEvent）
// 返回是否完整消费：clamp 后位移未被边界打折为 true；到边界返回 false，
// 事件链交祖先继续（嵌套滚动到边界的最小修复）
// ============================================================================
bool ScrollView::applyScroll(float dx, float dy, ScrollDeltaMode mode) {
    if (!isEnabled()) return false;    // disabled 容器不响应滚轮
    physX_.stop();          // 滚轮打断动画
    physY_.stop();
    contentDragging_ = false;    // 亦终止拖拽态（滚轮期间指针拖拽已被系统打断）
    const float oldX = scrollOffset_.x, oldY = scrollOffset_.y;
    const Rect vp = viewport();
    // deltaMode 归一：Pixel 直接像素、Line 乘 scrollStep、Page 乘视口页尺寸
    // （符号沿用既有轮询语义：增量正=视窗上/左滑→偏移减小）
    auto axisUsed = [&](float delta, bool vertical) -> float {
        switch (mode) {
        case ScrollDeltaMode::Pixel: return -delta;
        case ScrollDeltaMode::Page: return -delta * (vertical ? vp.height : vp.width);
        default: return -delta * sp_.scrollStep;
        }
    };
    float usedX = 0, usedY = 0;    // 期望位移（含单位因子）
    switch (sp_.direction) {
    case ScrollDirection::Horizontal: {
        // 单轴横向：优先 dx；无水平滚轮的平台（dx 恒 0）→ 回退 dy，对齐 ListLayout
        usedX = axisUsed(dx != 0 ? dx : dy, false);
        setScroll(scrollOffset_.x + usedX, scrollOffset_.y);
        break;
    }
    case ScrollDirection::Both:
        // 双轴：dx→X、dy→Y 各自独立应用
        usedX = axisUsed(dx, false);
        usedY = axisUsed(dy, true);
        setScroll(scrollOffset_.x + usedX, scrollOffset_.y + usedY);
        break;
    default:    // Vertical
        usedY = axisUsed(dy != 0 ? dy : dx, true);
        setScroll(scrollOffset_.x, scrollOffset_.y + usedY);
        break;
    }
    const bool consumedX = std::abs(scrollOffset_.x - oldX) >= std::abs(usedX) - 0.5f;
    const bool consumedY = std::abs(scrollOffset_.y - oldY) >= std::abs(usedY) - 0.5f;
    return consumedX && consumedY;
}

// ============================================================================
// dragScrollBy — 拖拽交递入口（内层越界后的剩余量交给本容器）
// 只消费界内可走段；本容器自身越界态不存在（滚动偏移恒 clamp），物理
// 动画在接管瞬间停止，避免旧 fling 与拖拽轮流写同一偏移。
// ============================================================================
Point ScrollView::dragScrollBy(float dx, float dy) {
    physX_.stop();
    physY_.stop();
    Rect vp = viewport();
    float usedX = 0.0f, usedY = 0.0f;
    if (canScrollX()) {
        const float maxX = std::max(0.0f, contentSize_.width - vp.width);
        usedX = ScrollPhysics::consumeDragDelta(scrollOffset_.x, dx, maxX);
    }
    if (canScrollY()) {
        const float maxY = std::max(0.0f, contentSize_.height - vp.height);
        usedY = ScrollPhysics::consumeDragDelta(scrollOffset_.y, dy, maxY);
    }
    if (usedX != 0.0f || usedY != 0.0f) setScroll(scrollOffset_.x + usedX, scrollOffset_.y + usedY);
    return {usedX, usedY};
}

// ============================================================================
// flingScrollBy — 交递惯性入口（内层松手后把剩余速度交给本容器）
// 速度单位/方向与 ScrollPhysics::fling 一致（正 = 偏移增大），不做额外
// 衰减：松手瞬间内容速度就是指针速度，摩擦交给 fling 统一收敛。
// 只启动可滚轴且达阈值的轴；返回是否至少一轴接管。
// ============================================================================
bool ScrollView::flingScrollBy(float vx, float vy) {
    Rect vp = viewport();
    bool any = false;
    if (canScrollX() && std::abs(vx) >= ScrollPhysics::kMinFlingVelocity) {
        const float maxX = std::max(0.0f, contentSize_.width - vp.width);
        physX_.fling(vx, scrollOffset_.x, 0.0f, maxX,
                     [this](float x) { setScrollRaw(x, scrollOffset_.y, true); });
        any = true;
    }
    if (canScrollY() && std::abs(vy) >= ScrollPhysics::kMinFlingVelocity) {
        const float maxY = std::max(0.0f, contentSize_.height - vp.height);
        physY_.fling(vy, scrollOffset_.y, 0.0f, maxY,
                     [this](float y) { setScrollRaw(scrollOffset_.x, y, true); });
        any = true;
    }
    return any;
}

// ============================================================================
// 内部工具
// ============================================================================

/// @brief 是否已进入末尾阈值（无溢出内容恒 false——列表不足以滚动时不报"触底"）
bool ScrollView::atScrollEnd() const {
    Rect vp = viewport();
    const float th = std::max(0.0f, sp_.reachEndThreshold);
    const float maxX = std::max(0.0f, contentSize_.width - vp.width);
    const float maxY = std::max(0.0f, contentSize_.height - vp.height);
    return (canScrollY() && maxY > 0.5f && scrollOffset_.y >= maxY - th) ||
           (canScrollX() && maxX > 0.5f && scrollOffset_.x >= maxX - th);
}

/**
 * @brief 滚动位置通报（onScroll / onReachEnd）
 *
 * onScroll 每次偏移变化通报（同位置去重；惯性/回弹逐帧变化自然逐帧通报）。
 * onReachEnd 在"进入末尾阈值"瞬间通报一次，离开阈值（回滚或内容增长）后
 * 重新武装。布局期 clamp 引起的偏移变化不通报（避免在排版过程中回调 JS），
 * clamp 只负责重新武装。
 */
void ScrollView::notifyScroll(bool inertia) {
    if (!handlers.onScroll && !handlers.onReachEnd) return;
    if (hasNotif_ && scrollOffset_.x == notifX_ && scrollOffset_.y == notifY_) return;    // 同位置不重复
    notifX_ = scrollOffset_.x;
    notifY_ = scrollOffset_.y;
    hasNotif_ = true;

    Rect vp = viewport();
    ScrollArgs a;
    a.offsetX = scrollOffset_.x;
    a.offsetY = scrollOffset_.y;
    a.contentWidth = contentSize_.width;
    a.contentHeight = contentSize_.height;
    a.viewportWidth = vp.width;
    a.viewportHeight = vp.height;
    a.atEnd = atScrollEnd();
    a.inertia = inertia;

    if (handlers.onScroll) handlers.onScroll(a);
    if (a.atEnd) {
        if (reachEndArmed_) {
            reachEndArmed_ = false;
            if (handlers.onReachEnd) handlers.onReachEnd(a);
        }
    } else {
        reachEndArmed_ = true;
    }
}

/// @brief 约束滚动偏移不过界（实际收紧才标脏）
void ScrollView::clampScroll() {
    // 内容增长/回滚离开末尾 → 重新武装（进入阈值的那次通报机会恢复）
    if (!atScrollEnd()) reachEndArmed_ = true;
    Rect vp = viewport();
    float maxX = std::max(0.0f, contentSize_.width - vp.width);
    float maxY = std::max(0.0f, contentSize_.height - vp.height);
    float nx = std::clamp(scrollOffset_.x, 0.0f, maxX);
    float ny = std::clamp(scrollOffset_.y, 0.0f, maxY);
    if (nx == scrollOffset_.x && ny == scrollOffset_.y) return;
    scrollOffset_.x = nx;
    scrollOffset_.y = ny;
    // 静默改 offset 的缺陷：resize 缩短内容后 onLayout 末尾 clamp 砍掉
    // 偏移，滚动子树快照停留旧偏移位置——后续小伤害帧重放陈旧清单，
    // 内容按旧偏移画出溢出视口、覆盖视口外元素（缩放后 hover 顶栏按钮
    // 被内容区覆盖的根因）。对齐 setScroll 的 markAllDirty 口径
    markAllDirty();
}

/// @brief 设置偏移 + clamp + markDirty（scrollOffset 变更的统一入口）
void ScrollView::setScroll(float x, float y) {
    scrollOffset_.x = x;
    scrollOffset_.y = y;
    clampScroll();
    markAllDirty();    // ③态底图擦除 frame 后，干净子孙需一并重录，否则内容白屏（对齐 view.cpp:69-72）
    notifyScroll();
}

/**
 * @brief 滚动到矩形可见（ensureVisible）
 *
 * 可见带 = 视口在未滚动坐标系的投影 [vp.y + scrollOffset.y, +vh]；
 * 矩形在带外时取最小位移（上方露出/下方露出），保证定位不越滚。
 * 已可见则零位移（幂等，不打断现行滚动位置）。
 */
void ScrollView::ensureVisible(Rect rect) {
    float tx = scrollOffset_.x, ty = scrollOffset_.y;
    Rect vp = viewport();
    if (canScrollY()) {
        float top = vp.y + ty;
        float bottom = top + vp.height;
        if (rect.y < top) ty -= top - rect.y;
        else if (rect.y + rect.height > bottom) ty += rect.y + rect.height - bottom;
    }
    if (canScrollX()) {
        float left = vp.x + tx;
        float right = left + vp.width;
        if (rect.x < left) tx -= left - rect.x;
        else if (rect.x + rect.width > right) tx += rect.x + rect.width - right;
    }
    // 定位语义须确定：打断 fling/回弹物理（其逐帧写回会覆盖定位结果）
    physX_.stop();
    physY_.stop();
    setScroll(tx, ty);    // 内部 clamp 到内容边界
}

/**
 * @brief 拖选边缘自动滚动 — 单步滚动（scroll_view.cppm 声明处有完整契约）
 *
 * 仅纵向（横向拖选场景日志/文档类容器不存在横滚需求，保持最小面）：
 * 指针与视口上下边缘的距离落入边缘带时，按带深线性比例向上/下滚一步。
 * dtMs=0 为探测模式（不滚动，仅报告"在带内且仍有滚动空间"）。
 */
bool ScrollView::dragAutoScroll(const Point &global, float dtMs) {
    Rect vp = viewport();
    // 边缘带/满速常量：40px 带、满速 720px/s（16ms 步 ≈ 11.5px，行高 ~22px
    // 时约每 2 步走 1 行起，带底加速到 32 行/秒——慢速可控又不失效率）
    constexpr float kBand = 40.0f;
    constexpr float kFullSpeed = 720.0f;
    // global 是事件域坐标（与 onEvent globalX/Y 同域），与 viewport（frame
    // 域投影）直接比——同 hitTest（:177-186）口径，不做祖先补偿
    const float dTop = global.y - vp.y;                  // 距视口顶
    const float dBottom = vp.y + vp.height - global.y;   // 距视口底
    float dir = 0.0f;       // -1 = 向上滚（露下行），0 = 不在带内，+1 = 向下滚
    float depth = 0.0f;     // 带深 [0,1)：0=刚入带 1=贴边（速度线性比例）
    if (!canScrollY()) return false;                     // 横向容器不参与
    if (dTop < kBand && dTop >= 0.0f) { dir = -1.0f; depth = 1.0f - dTop / kBand; }
    else if (dBottom < kBand && dBottom >= 0.0f) { dir = +1.0f; depth = 1.0f - dBottom / kBand; }
    if (dir == 0.0f) return false;                       // 指针不在边缘带
    if (dtMs > 0.0f) {
        // 步进模式：滚一步并报"本步有位移"——clamp 到内容边界后无位移
        // （已到顶/底）即返回 false，调用方停止驱动，避免空转
        const float before = scrollOffset_.y;
        setScroll(scrollOffset_.x, before + dir * kFullSpeed * depth * dtMs / 1000.0f);
        return scrollOffset_.y != before;
    }
    // 探测模式：不滚动，只报告"在带内且仍有滚动空间"（决定是否启动定时器）
    const float maxY = std::max(0.0f, contentSize_.height - vp.height);
    return dir < 0.0f ? scrollOffset_.y > 0.5f : scrollOffset_.y < maxY - 0.5f;
}

/// @brief 设置偏移（不夹紧）+ markDirty——拖拽橡皮筋/物理回弹写回通路
/// （物理自身维护边界语义：fling 越界转 spring 收敛，界外值只在此两途出现）
void ScrollView::setScrollRaw(float x, float y, bool inertia) {
    scrollOffset_.x = x;
    scrollOffset_.y = y;
    markAllDirty();
    notifyScroll(inertia);    // 拖拽/惯性/回弹逐帧写回：观察面同步（惯性帧标 inertia）
}

/// @brief 内容拖拽释放收尾：越界→spring 回弹；速度达阈值→fling 惯性（逐轴
/// 独立判定；单轴方向容器只处理该轴）
void ScrollView::endContentDrag() {
    Rect vp = viewport();
    const float maxX = std::max(0.0f, contentSize_.width - vp.width);
    const float maxY = std::max(0.0f, contentSize_.height - vp.height);
    bool anyActive = false;

    if (canScrollX()) {
        if (scrollOffset_.x < -0.5f || scrollOffset_.x > maxX + 0.5f) {
            // 越界 → 弹簧回收到最近边界（从阻尼后的显示值起步，视觉连续）
            physX_.spring(scrollOffset_.x, std::clamp(scrollOffset_.x, 0.0f, maxX), 0.0f, maxX,
                          [this](float x) { setScrollRaw(x, scrollOffset_.y, true); });
            anyActive = true;
        } else if (handoffTargetX_) {
            // 内层落点在边界：水平惯性交给最后消费的祖先，自身不 fling
            //（树重建可能换掉祖先：跨帧裸指针按 L4 存活表校验）
            if (TargetLiveness::instance().isAlive(handoffTargetX_)
                && std::abs(dragVelX_) >= ScrollPhysics::kMinFlingVelocity) {
                handoffTargetX_->flingScrollBy(-dragVelX_, 0.0f);
            }
        } else if (std::abs(dragVelX_) >= ScrollPhysics::kMinFlingVelocity) {
            // 速度达阈值 → 惯性 fling（指针速度方向取反 = 偏移速度方向）
            physX_.fling(-dragVelX_, scrollOffset_.x, 0.0f, maxX,
                         [this](float x) { setScrollRaw(x, scrollOffset_.y, true); });
            anyActive = true;
        }
    }
    if (canScrollY()) {
        if (scrollOffset_.y < -0.5f || scrollOffset_.y > maxY + 0.5f) {
            physY_.spring(scrollOffset_.y, std::clamp(scrollOffset_.y, 0.0f, maxY), 0.0f, maxY,
                          [this](float y) { setScrollRaw(scrollOffset_.x, y, true); });
            anyActive = true;
        } else if (handoffTargetY_) {
            // 内层落点在边界：垂直惯性交给最后消费的祖先，自身不 fling
            if (TargetLiveness::instance().isAlive(handoffTargetY_)
                && std::abs(dragVelY_) >= ScrollPhysics::kMinFlingVelocity) {
                handoffTargetY_->flingScrollBy(0.0f, -dragVelY_);
            }
        } else if (std::abs(dragVelY_) >= ScrollPhysics::kMinFlingVelocity) {
            // 速度达阈值 → 惯性 fling（指针速度方向取反 = 偏移速度方向）
            physY_.fling(-dragVelY_, scrollOffset_.y, 0.0f, maxY,
                         [this](float y) { setScrollRaw(scrollOffset_.x, y, true); });
            anyActive = true;
        }
    }
    if (!anyActive) markAllDirty();    // 无物理接管也要整树重录一次（拖拽尾帧收口）
}

/// @brief 依据 contentSize_/viewport 计算滑块矩形（长度按比例，最小 24px）
void ScrollView::updateThumbs() {
    Rect vp = viewport();
    float thickness = sp_.scrollbarThickness;
    const float kMinLen = 24.0f;

    if (hasVBar() && contentSize_.height > vp.height) {
        float trackH = vp.height;
        float thumbH = std::max(kMinLen, trackH * vp.height / contentSize_.height);
        float maxTravel = std::max(0.0f, trackH - thumbH);
        float maxY = std::max(0.0f, contentSize_.height - vp.height);
        // 拖拽橡皮筋期偏移可越界（<0 或 >maxY），比例必须夹回 [0,1]，
        // 否则滑块会被推到轨道外（上托过界时探出视口底部）
        float ratio = maxY > 0 ? std::clamp(scrollOffset_.y / maxY, 0.0f, 1.0f) : 0.0f;
        vThumb_ = {vTrack().x, vp.y + ratio * maxTravel, thickness, thumbH};
    } else {
        vThumb_ = {};
    }

    if (hasHBar() && contentSize_.width > vp.width) {
        float trackW = vp.width;
        float thumbW = std::max(kMinLen, trackW * vp.width / contentSize_.width);
        float maxTravel = std::max(0.0f, trackW - thumbW);
        float maxX = std::max(0.0f, contentSize_.width - vp.width);
        // 同上：横向橡皮筋越界时滑块同样停在轨道两端
        float ratio = maxX > 0 ? std::clamp(scrollOffset_.x / maxX, 0.0f, 1.0f) : 0.0f;
        hThumb_ = {vp.x + ratio * maxTravel, hTrack().y, thumbW, thickness};
    } else {
        hThumb_ = {};
    }
}

void ScrollView::resolveThemeDefaults() {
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
    if (!c("scrollbarColor", sp_.scrollbarColor))
        if (sp_.scrollbarColor.isTransparent()) {
            Color bar = t.colors.onSurfaceVariant;
            bar.a = 190;    // 半透明滚动条滑块（暗色主题自动跟随）
            sp_.scrollbarColor = bar;
        }
    // 轨道默认透明 = 不绘制；仅显式 @token/字面色覆盖
    c("scrollbarTrackColor", sp_.scrollbarTrackColor);
}

// ============================================================================
// getProperty / setProperty / setPropertyTyped
// ============================================================================
std::string ScrollView::getProperty(const char *name) const {
    if (strcmp(name, "scrollX") == 0) return std::to_string(scrollOffset_.x);
    if (strcmp(name, "scrollY") == 0) return std::to_string(scrollOffset_.y);
    if (strcmp(name, "direction") == 0) {
        switch (sp_.direction) {
        case ScrollDirection::Horizontal: return "horizontal";
        case ScrollDirection::Both: return "both";
        default: return "vertical";
        }
    }
    return View::getProperty(name);
}



// ============================================================================
// setPropertyTyped — 属性写入唯一入口（scrollX/scrollY/direction）
// ============================================================================
bool ScrollView::setPropertyTyped(const char *name, const TypedProp &value) {
	if (strcmp(name, "scrollX") == 0) {
		auto v = typedToFloat(value);     // 修复原实现类型不符仍返回 true 的隐患
		if (!v) { return false; }
		physX_.stop();    // 命令式滚动打断物理动画
		setScroll(*v, scrollOffset_.y);
		return true;
	}
	if (strcmp(name, "scrollY") == 0) {
		auto v = typedToFloat(value);
		if (!v) { return false; }
		physY_.stop();
		setScroll(scrollOffset_.x, *v);
		return true;
	}
	// direction：自旧字符串版平移（typed 原缺失）
	if (strcmp(name, "direction") == 0) {
		auto *s = std::get_if<std::string>(&value);
		if (!s) { return false; }
		if (*s == "horizontal") { sp_.direction = ScrollDirection::Horizontal; }
		else if (*s == "both") { sp_.direction = ScrollDirection::Both; }
		else { sp_.direction = ScrollDirection::Vertical; }
		requestLayout();    // 方向变化影响子节点测量约束 → 重排
		return true;
	}
	return View::setPropertyTyped(name, value);
}
