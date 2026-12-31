module;
// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>

module kwik.element.view;
import kwik.render.graphics;
import kwik.core.types;
import kwik.core.props;    // ViewProps（writeProperty 容错辅助的形参类型）
import kwik.core.prop_meta;    // PropMeta / kPropCount（dumpTreeText 属性行）
import kwik.core.constraints;
import kwik.event;
import kwik.core.input_session;    // TextInputTraits 完整类型（focusArgsOf 解引用 mode）
import kwik.core.keys;
import kwik.core.log;
import kwik.core.color_parser;
import kwik.layout.out_of_flow;    // solveOutOfFlow — 共享脱离流定位器
import kwik.animation.engine;    // ~View 反注册动画（AnimationEngine）

import std;

#include "kwik/compat.h"    // kwik::format（须在 import std 之后）

bool View::sLayoutPhase = false;

// ============================================================================
// ViewEventHandlers 实现
// ============================================================================
bool ViewEventHandlers::dispatch(int code, float localX, float localY, float globalX, float globalY,
                                 float panDx, float panDy, std::int32_t pointerId, std::uint8_t button,
                                 float scale, float rotation) {
    // 事件码 → 槽位映射 (与 dispatchEventTypeToCode 约定一致)
    std::function<bool(const PointerArgs &)> *slot = nullptr;
    switch (code) {
    case 0: slot = &onClick; break;         // Tap
    case 1: slot = &onLongPress; break;     // LongPress
    case 11: slot = &onDoubleTap; break;    // DoubleTap（同目标双击；第二击 Tap 后补发）
    case 2: slot = &onHoverEnter; break;    // HoverEnter
    case 3: slot = &onHoverLeave; break;    // HoverLeave
    case 4: slot = &onHoverMove; break;     // HoverMove（悬停移动）
    case 5: slot = &onPanBegin; break;      // PanBegin（拖动开始）
    case 6: slot = &onPanMove; break;       // PanMove（拖动中）
    case 7: slot = &onPanEnd; break;        // PanEnd（拖动结束）
    case 13: slot = &onPinchBegin; break;   // PinchBegin（双指缩放开始）
    case 14: slot = &onPinchMove; break;    // PinchMove（双指缩放中）
    case 15: slot = &onPinchEnd; break;     // PinchEnd（双指缩放结束）
    case 16: slot = &onRotateBegin; break;  // RotateBegin（双指旋转开始）
    case 17: slot = &onRotateMove; break;   // RotateMove（双指旋转中）
    case 18: slot = &onRotateEnd; break;    // RotateEnd（双指旋转结束）
    case 8: slot = &onPointerDown; break;   // PointerDown（原始指针）
    case 9: slot = &onPointerUp; break;     // PointerUp（原始指针）
    case 22: slot = &onPointerCancel; break; // PointerCancel（原始指针取消）
    case 12: slot = &onPointerMove; break;  // PointerMove（原始指针）
    case 28: slot = &onContextMenu; break;  // ContextMenu（与 dispatchEventTypeToCode 码 28 同源）
    case 20: slot = &onKeyDown; break;      // KeyAction（x=keyCode / y=modifiers；焦点未消费沿祖先冒泡）
    case 31: slot = &onKeyUp; break;        // KeyUp（载荷同 KeyAction）
    case 26: slot = &onWindowResize; break; // WindowResize（载荷=尺寸，X/Y 传递统一位置参数约定）
    case 29: slot = &onWindowStateChange; break; // WindowStateChanged（x=0/1/2 普通/最大化/最小化）
    case 30: slot = &onBack; break;         // WindowBack（系统返回；根声明消费防系统默认）
    default: return false;
    }
    if (!*slot) return false;    // 未绑定 → 不消费, 继续冒泡
    // 调用回调; 返回值为 consumed 语义 (JS 适配层调用成功恒返回 true, 异常返回 false)
    // 键盘/resize 路径 globalX/Y 传 0（载荷语义在 x/y 通道）；pan/双指手势
    // dx/dy 为相对起点累计位移，scale/rotation 仅 Pinch/Rotate 族有效
    return (*slot)(PointerArgs{localX, localY, globalX, globalY, panDx, panDy, pointerId, button, scale, rotation});
}

/** @brief 布局控件（增量：frame 未动 且 子节点无测量变更 → 跳过子树重排） */
void View::layout(Rect bounds) {
    bool moved =
        frame.x != bounds.x || frame.y != bounds.y || frame.width != bounds.width || frame.height != bounds.height;
    bool sizeChanged = frame.width != bounds.width || frame.height != bounds.height;
    frame = bounds;
    if (moved) { markDirty(); }
    bool childChanged = false;
    for (auto &c : children) {
        if (c->needsMeasure_ || c->subtreeMeasure_) {
            childChanged = true;
            break;
        }
    }
    // 自身 requestLayout（needsMeasure_ 置位）即使 frame 未动也须执行 onLayout：
    // 例：Flex/Grid 固定尺寸下改 justifyContent / 轨道 / 布局属性，测量尺寸不变
    // 但子项位置必须重排。此前仅看 moved || childChanged 会跳过自身 onLayout
    // 并在末尾清掉标记，导致重排永久丢失。
    const bool selfLayoutDirty = needsMeasure_ || subtreeMeasure_;
    if (moved || childChanged || selfLayoutDirty) {
        // 快照子视图旧 frame, onLayout 后比对, 检测"布局位移"
        // (子视图位置/尺寸变化 → 相邻区域重叠 → 各自底图会互洗,
        //  须由父级整片重绘; 纯内容变更不位移则不触发)
        std::vector<Rect> oldChildFrames;
        oldChildFrames.reserve(children.size());
        for (auto &c : children) { oldChildFrames.push_back(c->frame); }

        onLayout();

        // onLayout 可能增删子节点（如 LazyList 窗口 diff），旧快照按 min 上限对比防越界；
        // 数量变化一律视为位移 → 触发整区重绘，保证新出窗行首帧可见
        bool anyChildMoved = (children.size() != oldChildFrames.size());
        std::size_t cmpN = std::min(children.size(), oldChildFrames.size());
        for (std::size_t i = 0; i < cmpN; ++i) {
            // Rect 无 operator!=, 逐字段比较
            auto &f = children[i]->frame;
            auto &o = oldChildFrames[i];
            if (f.x != o.x || f.y != o.y || f.width != o.width || f.height != o.height) {
                anyChildMoved = true;
                break;
            }
        }
        if (anyChildMoved || sizeChanged) {
                    markAllDirty();                // 带内所有视图(含原本干净的)全部重绘, 避免被底图擦后空白
        }
    }
    needsMeasure_ = false;    // ← 末段才清，childChanged 判据真实
    subtreeMeasure_ = false;
}

// ═══════════════════════════════════════════════════════════════════════════
// View::resolveEffectiveSize — 显式 px / 百分比 尺寸换算
//
// 优先级：显式 px > 百分比 > 约束上限。
// 百分比基准 = 父容器 content 尺寸（约束 maxWidth/maxHeight）：
//   有界才解析（CSS 同款：父为自适应时百分比无基准 → 回退自适应，不报错）。
// 尺寸口径 border-box：显式值即"含 padding 的总尺寸"，调用点不再叠加
// padding（与 FlexLayout/GridLayout/Text/Checkbox 等全库统一；base View/
// Button 旧"显式值另加 padding"的 content-box 口径已废弃）。
// ═══════════════════════════════════════════════════════════════════════════
Size View::resolveEffectiveSize(const ViewProps &p, const Constraints &c) {
    float w = p.width.value_or(c.maxWidth);    // 显式 px 优先，否则约束上限
    float h = p.height.value_or(c.maxHeight);
    // 防御：NaN（历史数据/异常解析）回退约束上限，避免污染布局链
    if (!std::isfinite(w)) w = c.maxWidth;
    if (!std::isfinite(h)) h = c.maxHeight;
    if (p.widthPct.has_value() && c.maxWidth < Constraints::INF)
        w = c.maxWidth * *p.widthPct;    // "50%" → maxWidth * 0.5
    if (p.heightPct.has_value() && c.maxHeight < Constraints::INF) h = c.maxHeight * *p.heightPct;
    // min/max 宽高在尺寸解析出口统一钳制（内容自适应路径在各自 onMeasure 末尾再钳一次）
    return applySizeLimits(p, {w, h});
}

// ============================================================================
// View 布局实现
// ============================================================================
Size View::onMeasure(Constraints constraints) {
    // 显式 px / 百分比统一换算（百分比基准 = 父 content，约束有界才解析）。
    // 尺寸口径 border-box：显式 width/height = 含 padding 的总尺寸（与
    // FlexLayout 等全库统一）；无显式尺寸时走内容自适应 = 内容 + padding
    auto [w, h] = View::resolveEffectiveSize(props, constraints);
    // 百分比 padding 基准 = 父内容宽（约束有界取约束上限；否则无界回退显式宽/0）
    float padBasis = constraints.maxWidth < Constraints::INF
                         ? constraints.maxWidth
                         : ((props.width.has_value() || props.widthPct.has_value()) ? w : 0.0f);
    EdgeInsets pad = props.padding.resolved(padBasis);
    if (!children.empty()) {
        Constraints childConstraints = constraints.inset(pad);
        // 父有显式尺寸（px/百分比）时，子约束上限收敛到自身有效内容尺寸——
        // 否则上游宽松约束直透子级，自适应子级（wordWrap 文本）按错误宽度
        // 测量、绘制期再按 frame 实宽重排，两套排版宽行数不一致 → 盒高不足
        // 尾部行被裁（纵向截断）。有效尺寸取 min(显式值, 上限)：上游比显式
        // 更紧时父自身也会被 constrain 收紧，子级须同口径。显式尺寸的子级
        // 不受影响（resolveEffectiveSize 显式值优先于约束上限）
        if (props.width.has_value() || props.widthPct.has_value()) {
            float effW = std::min(w, constraints.maxWidth);    // w 已含 padding
            childConstraints.maxWidth = std::min(childConstraints.maxWidth, effW - pad.horizontal());
            childConstraints.minWidth = std::min(childConstraints.minWidth, childConstraints.maxWidth);
        }
        if (props.height.has_value() || props.heightPct.has_value()) {
            float effH = std::min(h, constraints.maxHeight);
            childConstraints.maxHeight = std::min(childConstraints.maxHeight, effH - pad.vertical());
            childConstraints.minHeight = std::min(childConstraints.minHeight, childConstraints.maxHeight);
        }
        // 子项 margin 百分比基准 = 父内容宽（本容器最终内容宽预估；有界 max 兜底）
        float marginBasis = std::isfinite(w) && w < Constraints::INF ? std::max(0.0f, w - pad.horizontal()) : 0.0f;
        float maxChildWidth = 0;
        float totalChildHeight = 0;
        for (auto &child : children) {
            // 隐藏子级不测不占位（与 onLayout 跳过镜像；visible 现带
            // Layout 标志，显隐切换会触发重排）
            if (!child->props.visible) continue;
            Size childSize = child->measure(childConstraints);
            // absolute 子项脱离流：仍需测量（onLayout 使用）但不参与父自动宽高；
            // 统一只认 position:"absolute"，旧 align 不再脱流
            if (child->props.absolute) continue;
            EdgeInsets cm = child->props.margin.resolved(marginBasis);
            float cw = childSize.width + cm.horizontal();
            float ch = childSize.height + cm.vertical();
            maxChildWidth = std::max(maxChildWidth, cw);
            totalChildHeight += ch;
        }
        // 百分比口径优先：widthPct/heightPct 已在 resolveEffectiveSize 定尺寸，
        // 不再被内容自适应覆写（"50%" 挂 View 流式父下且带子级时被吞成
        // 内容宽——仅无任何显式尺寸声明时才回退内容自适应）
        if (!props.width.has_value() && !props.widthPct.has_value()) w = maxChildWidth + pad.horizontal();
        if (!props.height.has_value() && !props.heightPct.has_value()) h = totalChildHeight + pad.vertical();
        // 内容自适应后再次钳 min/max（resolveEffectiveSize 出口只覆盖初始/显式值）
        Size limited = applySizeLimits(props, {w, h});
        w = limited.width;
        h = limited.height;
    }
    return constraints.constrain({w, h});
}
void View::onLayout() {
    // 百分比 padding 基准 = 父内容宽（布局相缓存约束上限；无界回退自身 frame 宽）
    const Constraints &lc = lastLayoutConstraints();
    float padBasis = lc.maxWidth < Constraints::INF ? lc.maxWidth : frame.width;
    EdgeInsets pad = props.padding.resolved(padBasis);
    float contentX = frame.x + pad.left;
    float contentY = frame.y + pad.top;
    float contentW = frame.width - pad.horizontal();
    float contentH = frame.height - pad.vertical();
    float yCursor = contentY;
    for (auto &child : children) {
        // 隐藏子级不布局不占位（与 onMeasure 跳过镜像）
        if (!child->props.visible) continue;
        Size childSize = child->measure(Constraints::loose(Size{contentW, contentH}));
        if (child->props.absolute) {
            // 脱离流：共享定位器相对父内容区求解（缺省轴 0、双边拉伸、显式尺寸优先、末尾 x/y）
            child->layout(solveOutOfFlow(child->props, childSize, contentX, contentY, contentW, contentH));
            continue;
        }
        // 流式子项：垂直堆叠，x/y 作为最终位置偏移叠加（不占流、不改变父测高）
        EdgeInsets cm = child->props.margin.resolved(std::max(0.0f, contentW));
        float ch = childSize.height + cm.vertical();
        float px = contentX + cm.left + child->props.x;
        float py = yCursor + cm.top + child->props.y;
        yCursor += ch;
        child->layout(Rect{px, py, childSize.width, childSize.height});
    }
}

// ============================================================================
// View::draw — 保留式清单路径（唯一渲染路径）
//
//   自身脏/首帧   → encodeList：三明治内跑完整 onDraw（自身图元 + 子级引用
//                  挂入本清单），发布不可变快照，伤害 = lastPaintBounds_∪新bounds
//   仅子树脏      → 复用编码草稿，只重建子级引用段（自身图元不动）后重发布
//   全干净       → 零操作（快照即缓存；画布由渲染线程按伤害带重放清单维护）
// 末尾：把本节点快照引用挂入上级 sink（父级重建引用段时；根级无 sink 零操作）。
// 子级重编发布新快照 → 父级引用段重建时自动取新（快照一经发布只读）。
// ============================================================================
void View::draw(Graphics &graphics) {
    if (!props.visible) {
        // 不可见：清脏防帧门空转（重新可见时 setProperty → markDirty 再进）
        listDirty_ = subtreeDirty_ = false;
        if (publishedList_) {
            // 首次经过：父级重建引用段时本节点从清单消失，最近绘制区域
            // 无人重画 → 报为伤害由带内重放填补，并摘除残留快照。
            // 伤害并集取发布清单 bounds（含子级越界——hitTest 明文
            // overflow:visible 语义下子级可画在 frame 外，仅报自身
            // lastPaintBounds_ 会漏掉越界子级区域留残影）∪ lastPaintBounds_
            Rect stale = publishedList_->bounds();
            if (!lastPaintBounds_.isEmpty()) stale = stale.unionRect(lastPaintBounds_);
            if (!stale.isEmpty()) graphics.accumulateDirtyRect(stale);
            lastPaintBounds_ = {};
            publishedList_.reset();
        }
        return;
    }

    // 烘焙型容器（bakesChildrenDraw，如滚动容器）子树脏必须整体重编：
    // 引用段重建域无 onDraw 内的裁剪/平移状态，子级引用会挂错位置。
    // 同理：父级自身带 transform/opacity/disabled/按压缩放时（非命令流
    // 状态，子级编码矩阵/颜色受其影响），也必须走完整 onDraw 重编。
    const bool parentDrawState = props.transform.has_value() || props.opacity < 1.0f || !isEnabled()
                                 || activeScale() != 1.0f;
    if (listDirty_ || !pendingList_ || (subtreeDirty_ && (bakesChildrenDraw() || parentDrawState))) {
        encodeList(graphics);
    } else if (subtreeDirty_) {
        // 仅重建引用的安全前提：保留旧引用段在命令流中的插入位（裁剪
        // PushClip/PopClip 之间、父级自定义图元之前），否则新引用会挂到
        // PopClip 之后脱裁剪/改 z 序。旧引用位不统一或父级有绘制状态时
        // 退回完整重编。
        const auto &oldSubs = pendingList_->subtrees();
        std::optional<std::size_t> oldPos;
        bool uniformPos = true;
        if (!oldSubs.empty()) {
            oldPos = oldSubs.front().first;
            for (const auto &sub : oldSubs) {
                if (sub.first != *oldPos) {
                    uniformPos = false;
                    break;
                }
            }
        }
        if (!uniformPos || (oldSubs.empty() && pendingList_->hasClipCommands())) {
            encodeList(graphics);
        } else {
            subtreeDirty_ = false;
            graphics.save();                     // 引用段重建域：本分支自平衡
            graphics.pushSink(pendingList_.get());
            pendingList_->clearSubtreeRefs();    // 只重建引用段，自身图元保留
            pendingList_->setSubtreeInsertPos(oldPos);
            iterateChildren(graphics);           // 子级自行编码/挂接
            pendingList_->setSubtreeInsertPos(std::nullopt);
            graphics.popSink();
            graphics.restore();                  // 配对上面的 save（本分支自平衡）
            // 引用段已变（子级新快照挂入）：快照一经发布只读 → 重拷贝固化
            publishedList_ = std::make_shared<DisplayList>(*pendingList_);
        }
    }
    // 无论脏净都挂引用：父级重编码时干净子级的清单必须留在父清单里，
    // 否则该子级从父清单消失 → 区域不刷新（"父脏子净"洞）
    graphics.attachList(publishedList_);
}

Rect View::paintBounds() const {
    Rect b = frame;
    if (props.transform.has_value()) {
        auto &t = *props.transform;
        float cx = frame.x + frame.width * 0.5f;
        float cy = frame.y + frame.height * 0.5f;
        float a = t.rotate * (std::acos(-1.0f) / 180.0f);
        float c = std::cos(a), s = std::sin(a);
        float hw = frame.width * 0.5f * t.scale;
        float hh = frame.height * 0.5f * t.scale;
        // 旋转后 AABB 半宽高
        float rw = std::abs(hw * c) + std::abs(hh * s);
        float rh = std::abs(hw * s) + std::abs(hh * c);
        Rect rot{cx + t.translateX - rw, cy + t.translateY - rh, rw * 2.0f, rh * 2.0f};
        b = b.unionRect(rot);
    }
    return b;
}

// ============================================================================
// effectBounds — 绘制影响范围（paintBounds + 特效外延，契约 #7）
// 基线外延 1px：fill/gradient/stroke 的绘制 quad 恒向四侧外扩 kSdfPad=1
// 逻辑 px（vulkan_rect_renderer，shader SDF 加回偏移后 alpha≈0.5 落在
// 原始几何边上，AA 过渡带外半幅 ~0.6px 画在 bounds 外）——伤害域不含
// 外扩环时，增量重绘帧该环无人重画，旧色 AA 边缘残留为发丝竖线。
// 阴影 quad = 本体偏移 (offsetX,offsetY) 再四向扩 1.5·blurRadius+
// max(spread,0)+1（真实画在
// 体外，必须外延）；描边压在本体外 borderWidth。玻璃 backdropBlur 不外延：
// 合成被 SDF 蒙版限制在元素圆角矩形内（模糊变化只影响体内像素），捕获域
// ceil(3σ) 外扩只是"读"画布余量不写像素——外延进伤害带会把补间期间每帧
// 伤害扩大成 126px 环带，环带内容无谓重放（重绘痕迹超出面板 + 结束跳变）。
// ============================================================================
Rect View::effectBounds() const {
    Rect b = paintBounds();
    float padL = 1.0f, padT = 1.0f, padR = 1.0f, padB = 1.0f;    // AA 外扩基线（见函数头注释）
    auto applyShadow = [&](const Shadow &sh) {
        // 与 RectRenderer::drawShadow 的 quad 扩边量对齐（1.5·blur +
        // max(spread,0) + 1，覆盖 3σ 高斯尾与正 spread 外扩轮廓）：
        // 伤害域小于绘制 quad 会在增量重绘时剪掉阴影边缘留残迹
        float blur = std::max(0.0f, sh.blurRadius);
        float shadowPad = blur * 1.5f + std::max(sh.spread, 0.0f) + 1.0f;
        padL = std::max(padL, shadowPad - sh.offsetX);
        padT = std::max(padT, shadowPad - sh.offsetY);
        padR = std::max(padR, shadowPad + sh.offsetX);
        padB = std::max(padB, shadowPad + sh.offsetY);
    };
    if (props.shadow.has_value()) applyShadow(*props.shadow);
    // 通用 hover/pressed 样式阴影（Button 旧 hoverShadow/pressedShadow 经
    // interactionStyleFor 并入；三态并集保障伤害带覆盖完整外延防截断残影）
    if (auto hs = interactionStyleFor(false).shadow) applyShadow(*hs);
    if (auto ps = interactionStyleFor(true).shadow) applyShadow(*ps);
    if (props.borderWidth > 0.0f) {
        padL = std::max(padL, props.borderWidth);
        padT = std::max(padT, props.borderWidth);
        padR = std::max(padR, props.borderWidth);
        padB = std::max(padB, props.borderWidth);
    }
    return {b.x - padL, b.y - padT, b.width + padL + padR, b.height + padT + padB};
}

// ============================================================================
// 通用交互态（hover / pressed）—— 状态跟踪 + 样式解析 + 默认状态层
//
// 语义契约：
//   - 状态：HoverEnter/Leave、PointerDown 置 pressed、PointerUp/Cancel 清 pressed；
//     PointerUp 时按滚差补偿后的指针位置重算 hovered（与 Button 旧语义一致）；
//     cancelled/disabled 一律清态。仅状态变化 markDirty。
//   - 样式：ViewProps.hover / pressed 嵌套对象（独立命名空间，不抢组件子区域
//     hoverBackground 等键）；字段显式配置才覆盖基础样式，默认空样式对普通
//     容器/文本输入零视觉影响。
//   - 默认反馈：交互控件覆写 defaultStateAccent 提供轻量状态层（hover 8% /
//     pressed 16% 强调色），未显式配样式时由 drawSelfContent 或自绘组件手动
//     调用 drawStateLayer 叠加；普通容器/文本输入/Button 保持透明不叠。
// ============================================================================
InteractionState View::interactionState() const {
    if (interactionPressed_) return InteractionState::Pressed;
    if (interactionHovered_) return InteractionState::Hovered;
    return InteractionState::Idle;
}

InteractionStyle View::interactionStyleFor(bool pressed) const {
    return pressed ? props.pressed : props.hover;
}

std::optional<InteractionStyle> View::activeInteractionStyle() const {
    if (interactionPressed_) return interactionStyleFor(true);
    if (interactionHovered_) return interactionStyleFor(false);
    return std::nullopt;
}

Color View::interactionBackground(const Color &fallback) const {
    if (auto st = activeInteractionStyle(); st && st->hasBackground) return st->background;
    return fallback;
}

Color View::interactionBorderColor(const Color &fallback) const {
    if (auto st = activeInteractionStyle(); st && st->hasBorderColor) return st->borderColor;
    return fallback;
}

std::optional<Shadow> View::interactionShadow(const std::optional<Shadow> &fallback) const {
    if (auto st = activeInteractionStyle(); st && st->shadow.has_value()) return st->shadow;
    return fallback;
}

bool View::updateInteractionState(const DispatchEvent &event) {
    const bool wasHovered = interactionHovered_;
    const bool wasPressed = interactionPressed_;
    if (!isEnabled()) {
        interactionHovered_ = false;
        interactionPressed_ = false;
    } else {
        switch (event.type) {
        case DispatchEvent::Type::HoverEnter: interactionHovered_ = true; break;
        case DispatchEvent::Type::HoverLeave: interactionHovered_ = false; break;
        case DispatchEvent::Type::PointerDown: interactionPressed_ = true; break;
        case DispatchEvent::Type::PointerUp: {
            interactionPressed_ = false;
            Point comp = scrollCompensationOf(*this);
            float x = event.globalX + comp.x;
            float y = event.globalY + comp.y;
            interactionHovered_ =
                x >= frame.x && x <= frame.x + frame.width && y >= frame.y && y <= frame.y + frame.height;
            break;
        }
        case DispatchEvent::Type::PointerCancel:
            // 捕获被夺/系统取消：清按下态并兜底清悬停，防悬空按压视觉
            interactionPressed_ = false;
            interactionHovered_ = false;
            break;
        default: break;
        }
    }
    if (wasHovered != interactionHovered_ || wasPressed != interactionPressed_) {
        markDirty();
        return true;
    }
    return false;
}

float View::stateLayerRadius() const {
    return std::max(0.0f, props.borderRadius);
}

void View::drawStateLayer(Graphics &graphics) const {
    if (!interactionHovered_ && !interactionPressed_) return;
    if (!isEnabled()) return;
    if (auto st = activeInteractionStyle(); st && (st->hasBackground || st->hasBorderColor || st->shadow.has_value()))
        return;    // 显式态样式优先：不再叠默认状态层
    Color accent = defaultStateAccent();
    if (!accent.isVisible()) return;
    // Material 风格轻量态层：hover ≈8%、pressed ≈16% 强调色
    float a = static_cast<float>(accent.a) * (interactionPressed_ ? 0.16f : 0.08f);
    accent.a = static_cast<std::uint8_t>(std::clamp(a, 0.0f, 255.0f));
    if (accent.a == 0) return;
    graphics.drawRoundedRect(frame, stateLayerRadius(), accent);
}

float View::activeScale() const {
    if (!interactionPressed_) return 1.0f;
    InteractionStyle st = interactionStyleFor(true);
    return (st.scale > 0.0f && std::isfinite(st.scale)) ? st.scale : 1.0f;
}

// ============================================================================
// drawBackdropStage — 液态玻璃 backdrop 阶段
// 仅 backdropBlur>0 时发命令；否则零成本直接返回。
// 元素 frame 原样传入：外扩边距 ceil(3σ) 与折射 clamp 由 Graphics 统一烘焙；
// 圆角/折射/高光随命令下发，合成端按 SDF 蒙版。
// ============================================================================
void View::drawBackdropStage(Graphics &graphics) {
    if (props.backdropBlur <= 0.0f) return;
    graphics.beginBackdropBlur(frame, props.backdropBlur, props.borderRadius,
                               props.backdropRefraction, props.backdropSpecular);
}

// ============================================================================
// drawSelfContent — 自身装饰层（纯装饰应用，零状态操作）
// 在调用方（onDraw 的装饰域）已设好的状态域内应用变换/透明度/阴影/背景/
// 边框，并按内容区圆角裁剪（子节点继承该裁剪——该 clip 的 PopClip 由
// onDraw 末尾的 restore 清算，见 onDraw）。
// ============================================================================
void View::drawSelfContent(Graphics &graphics) {
    // transform / opacity 由 encodeList 统一作用于整个 onDraw 域（含自绘内容），
    // 此处不再重复应用，避免双倍变换/覆盖透明度
    Rect drawRect = frame;

    drawBackdropStage(graphics);    // 液态玻璃：就地捕获下层（置于 transform 之后，matrix 含自身变换）

    // 当前交互态（hover/pressed）样式：显式态背景/边框/阴影覆盖基础值
    auto activeStyle = activeInteractionStyle();
    auto shadow = (activeStyle && activeStyle->shadow.has_value()) ? activeStyle->shadow : props.shadow;
    if (shadow.has_value()) { graphics.drawShadow(drawRect, props.borderRadius, *shadow); }
    if (activeStyle && activeStyle->hasBackground) {
        if (activeStyle->background.isVisible())
            graphics.drawRoundedRect(drawRect, props.borderRadius, activeStyle->background);
    } else if (props.gradient && props.gradient->type != GradientType::None) {
        // 渐变背景优先于纯色 background；border 由下一条 stroke 叠加
        graphics.drawRoundedRectGradient(drawRect, props.borderRadius, *props.gradient);
    } else if (props.background.isVisible()) {
        graphics.drawRoundedRect(drawRect, props.borderRadius, props.background);
    }
    drawStateLayer(graphics);    // 默认交互态层（显式态样式/普通容器/文本输入自动让位）
    if (props.borderWidth > 0 && props.borderStyle != BorderStyle::None) {
        Color borderColor = (activeStyle && activeStyle->hasBorderColor) ? activeStyle->borderColor : props.borderColor;
        graphics.drawRoundedRectStroke(drawRect, props.borderRadius, borderColor, props.borderWidth);
    }
    // overflow 裁剪控制：仅显式 overflow:"hidden" 才裁剪子级（替代旧 borderRadius
    // 隐式裁剪）；内容区 = padding 内可用区，圆角半径随 padding 内缩。
    if (props.overflow == Overflow::Hidden) {
        const Constraints &lc = lastLayoutConstraints();
        float padBasis = lc.maxWidth < Constraints::INF ? lc.maxWidth : frame.width;
        EdgeInsets pad = props.padding.resolved(padBasis);
        Rect contentRect = {frame.x + pad.left, frame.y + pad.top, frame.width - pad.horizontal(),
                            frame.height - pad.vertical()};
        float inset = std::max({pad.left, pad.top, pad.right, pad.bottom});
        graphics.clipRoundedRect(contentRect, std::max(0.0f, props.borderRadius - inset));
    }
}

// ============================================================================
// iterateChildren — 子节点清单挂接迭代（唯一渲染路径，纯遍历零状态操作）
// 纯 z 序遍历：每个子级经 View::draw 自行"按需编码 + 挂接引用"，
// 无脏门/晋升/豁免（带内正确性由渲染线程"伤害带内全 z 序重放清单"保证）。
// 加固：零面积/借根（drawnElsewhere_）子树跳过（原语义保留）。
// ============================================================================
void View::iterateChildren(Graphics &graphics) {
    auto visit = [&](View *c) {
        if (c->frame.isEmpty()) return;    // 零面积子树无可画内容（StackIndex 幽灵面板防泄漏）
        if (c->drawnElsewhere_) return;    // 借根：base 不画，由 LayerStack 绘
        c->draw(graphics);                 // 子级：脏则编码，随后挂引用入当前 sink
    };
    bool needSort = false;
    for (auto &c : children) {
        if (c->props.z != 0) { needSort = true; break; }
    }
    if (needSort) {
        std::vector<View *> sorted;
        for (auto &c : children) sorted.push_back(c.get());
        std::stable_sort(sorted.begin(), sorted.end(), [](View *a, View *b) { return a->props.z < b->props.z; });
        for (auto *c : sorted) visit(c);
    } else {
        for (auto &c : children) visit(c.get());
    }
}

// ============================================================================
// onDraw — 标准绘制 = 装饰域内的（自身装饰 + z 序子级迭代）
// 自平衡三段式：save 开装饰域（transform/opacity/内容区 clip 对子级生效）
// → drawSelfContent（纯装饰）→ iterateChildren（纯遍历）→ restore 收口
// （含内容区 clip 的 PopClip 清算）。配对全部同函数内可见。
// 组件覆写 onDraw 的心智模型：你 save 的你自己 restore。
// ============================================================================
void View::onDraw(Graphics &graphics) {
    graphics.save();                   // 装饰域：本函数自平衡
    drawSelfContent(graphics);         // 纯装饰应用（零状态操作）
    iterateChildren(graphics);         // 纯 z 序遍历
    graphics.restore();                // 收装饰域（含内容区 clip 清算）
}

// ============================================================================
// encodeList — 保留式清单编码（唯一渲染路径，§1.6）
//
// 三明治内跑完整虚 onDraw：自身图元（含组件覆写的自定义内容）落本清单，
// 子级经 iterateChildren → child->draw 把子级快照引用挂入本清单。
// 状态配对：save 快照 → onDraw（drawSelfContent 的 save 由 iterateChildren
// 尾部 restore 配对，内部自平衡）→ popSink → restore 配对快照（恰好一次）。
// 伤害：lastPaintBounds_（旧）∪ effectBounds()（新，含特效外延）进帧累加器。
// 发布：pendingList_ 拷贝为不可变快照（槽位在途期间只读，见 §1.6）。
// ============================================================================
void View::encodeList(Graphics &graphics) {
    listDirty_ = false;
    subtreeDirty_ = false;
    if (!pendingList_) pendingList_ = std::make_unique<DisplayList>();
    DisplayList &list = *pendingList_;
    list.clear();    // 重编码前清空（容量复用）——不清空则逐帧追加，清单线性膨胀

    // 伤害 = 旧位置 ∪ 新位置（移动/缩放两侧都要重画），含特效外延。
    // 两用途拆分（域不同）：
    //   ① 伤害报告/lastPaintBounds_ 保持原值域（内容坐标）——伤害带偏保守
    //     （大带）：回放的叶子指令（如全屏背景矩形）不做带裁剪，重画会
    //     覆盖带外像素，大带保证被覆盖区域也在重放域内（滚动中带外固定
    //     元素如顶栏按钮不被闪没的兼容前提）；
    //   ② 清单 bounds（回放剔除判定）换算屏幕逻辑域（经当前用户变换、
    //     剥 dpi）——滚动容器内重编节点原值是未平移内容域，与伤害带比对
    //     错位会把视口内子树整棵误剔（增量重绘帧内容消失）；恒等时同域零变化
    Rect boundsRaw = effectBounds();
    if (!lastPaintBounds_.isEmpty()) {
        graphics.accumulateDirtyRect(lastPaintBounds_.unionRect(boundsRaw));
    } else {
        graphics.accumulateDirtyRect(boundsRaw);
    }
    lastPaintBounds_ = boundsRaw;
    list.unionBounds(graphics.transformRectAABBLogical(boundsRaw));

    graphics.save();                  // 三明治：快照调用方状态
    graphics.pushSink(&list);
    // 通用 transform / opacity 统一包裹整个 onDraw 域（含自绘组件文字/内容、
    // 子级与统一焦点环）：此前仅 drawSelfContent 应用，组件覆盖 onDraw 后
    // 在 View::onDraw 之外自绘的文本/子区域不跟随透明度和变换。
    if (props.transform.has_value()) {
        auto &t = *props.transform;
        graphics.translate(t.translateX, t.translateY);
        if (t.rotate != 0.0f || t.scale != 1.0f) {
            float cx = frame.x + frame.width * 0.5f;
            float cy = frame.y + frame.height * 0.5f;
            graphics.translate(cx, cy);
            graphics.rotate(t.rotate);
            graphics.scale(t.scale, t.scale);
            graphics.translate(-cx, -cy);
        }
    }
    float effectiveOpacity = props.opacity * (isEnabled() ? 1.0f : 0.45f);
    if (effectiveOpacity < 1.0f) graphics.setOpacity(effectiveOpacity);    // disabled 统一置灰 + 自身透明度
    // 按压/激活缩放（Button pressedScale）：绕布局中心，覆盖自身绘制与
    // 统一焦点环——两者同一变换才会同步内缩；命中仍用原 frame
    float actScale = activeScale();
    if (actScale != 1.0f) {
        float cx = frame.x + frame.width * 0.5f;
        float cy = frame.y + frame.height * 0.5f;
        graphics.translate(cx, cy);
        graphics.scale(actScale, actScale);
        graphics.translate(-cx, -cy);
    }
    onDraw(graphics);                 // 虚分发：自身图元 + 子级引用挂入
    drawFocusIndicator(graphics);     // 统一焦点环：顶层叠加（组件自绘者跳过）
    graphics.popSink();
    graphics.restore();               // 配对三明治 save（onDraw 内部已自平衡）

    // 发布：拷贝为不可变快照（§1.6：快照一经发布只读）。槽位在途期间由
    // FrameSubmit 持有的 shared_ptr 托底；pendingList_ 原地重编互不影响
    publishedList_ = std::make_shared<DisplayList>(*pendingList_);
}

// ============================================================================
// drawFocusIndicator — 统一键盘焦点环
//
// 2px 圆角描边内缩 1px（压在控件边框内侧），取主题 primary 与编辑器的
// focusedBorderColor 同源；Input/TextArea/RichText 已自绘聚焦边框，不叠加。
// 焦点态由 FocusGained/Lost 标脏触发重编，环随清单快照缓存，稳态零成本。
// ============================================================================
void View::drawFocusIndicator(Graphics &graphics) {
    if (!keyboardFocused_ || drawsOwnFocusIndicator()) return;
    if (frame.width < 4.0f || frame.height < 4.0f) return;
    const Color ringColor = theme().colors.primary;
    Rect ring{frame.x + 1.0f, frame.y + 1.0f, frame.width - 2.0f, frame.height - 2.0f};
    graphics.drawRoundedRectStroke(ring, focusRingRadius(), ringColor, 2.0f);
}

// 默认跟随控件自身圆角；胶囊型控件（Switch）覆写为贴轨道的胶囊半径
float View::focusRingRadius() const {
    return std::max(0.0f, props.borderRadius - 1.0f);
}

// ============================================================================
// publishEmptyList — 发布空清单（从合成中摘除本节点）
// 弹层关闭等场景：复合根仍引用本节点清单，不清空则旧内容（遮罩/弹框）
// 每帧继续被渲染线程画出（"关不掉/区域不刷新"）。置 listDirty_ 保证
// 重新激活时强制重编。
// 伤害：本节点最近绘制区域（lastPaintBounds_∪paintBounds）∪ 发布清单
// bounds（含子级越界，见函数体内注释）并入累加器——摘除后该区域无人
// 重画，必须让渲染线程重放 base 清单填补，否则残留旧像素。
// ============================================================================
void View::publishEmptyList(Graphics &graphics) {
    // 16：摘除后该区域无人重画，须让渲染线程重放 base 清单填补。
    // 伤害并集除自身 lastPaintBounds_∪paintBounds 外，还须并入发布清单
    // bounds（含子级越界——hitTest 明文 overflow:visible 语义下子级可画在
    // frame 外，弹层列表溢出掩码框等场景仅报自身会残留越界子级像素）。
    // 稳态安全：本函数发布空快照后后续帧 bounds 为空，不再重复报区域
    Rect stale = lastPaintBounds_.isEmpty() ? paintBounds() : lastPaintBounds_.unionRect(paintBounds());
    if (publishedList_ && !publishedList_->bounds().isEmpty()) stale = stale.unionRect(publishedList_->bounds());
    if (!stale.isEmpty()) graphics.accumulateDirtyRect(stale);
    if (!pendingList_) pendingList_ = std::make_unique<DisplayList>();
    pendingList_->clear();
    publishedList_ = std::make_shared<DisplayList>(*pendingList_);    // 发布空快照（只读）
    listDirty_ = true;
}

// ============================================================================
// View 命中测试
// ============================================================================
EventTarget *View::hitTest(Point point) {
    if (!props.visible) return nullptr;    // 不可见 → 跳过整棵子树
    if (hitTestNone()) return nullptr;     // pointerEvents:none → 自身+子树整体放行

    // ── 先遍历子节点 ──
    // overflow:visible（默认）：子节点视觉上溢出当前 frame 仍可命中（CSS 同款）；
    // overflow:hidden：仅内容盒内命中子节点（与绘制裁剪同域）。
    bool childrenInHitRegion = true;
    if (props.overflow == Overflow::Hidden && !children.empty()) {
        const Constraints &lc = lastLayoutConstraints();
        float padBasis = lc.maxWidth < Constraints::INF ? lc.maxWidth : frame.width;
        EdgeInsets pad = props.padding.resolved(padBasis);
        Rect contentRect = {frame.x + pad.left, frame.y + pad.top, frame.width - pad.horizontal(),
                            frame.height - pad.vertical()};
        childrenInHitRegion = contentRect.contains(point);
    }
    bool needSort = false;
    for (auto &c : children) {
        if (c->props.z != 0) {
            needSort = true;
            break;
        }
    }
    if (childrenInHitRegion && needSort) {
        // 有 z-index → 按 z 降序（高 z 优先）
        std::vector<View *> sorted;
        for (auto &c : children) sorted.push_back(c.get());
        std::stable_sort(sorted.begin(), sorted.end(), [](View *a, View *b) { return a->props.z > b->props.z; });
        for (auto *c : sorted) {
            if (c->drawnElsewhere_) continue;    // 借根：由 LayerStack hitTest
            auto *hit = c->hitTest(point);
            if (hit) return hit;
        }
    } else if (childrenInHitRegion) {
        // 无 z-index → 逆序（后添加的在上层）
        for (auto it = children.rbegin(); it != children.rend(); ++it) {
            if ((*it)->drawnElsewhere_) continue;    // 借根：由 LayerStack hitTest
            auto *hit = (*it)->hitTest(point);
            if (hit) return hit;
        }
    }

    // ── 子节点无命中，才用 frame 判断自身 ──
    // 移到此位置后，溢出父容器的子节点不被当前 frame 阻拦；
    // 只有没有任何子节点命中时，才判断点击是否落在自身区域内。
    if (!frame.contains(point)) return nullptr;
    if (!hitTestSelfAllowed()) return nullptr;    // box-none：自身不参与，空白区放行
    return this;
}

// ============================================================================
// removeFromParent — 从父节点 children 列表中移除自身
// ============================================================================
void View::removeFromParent() {
    if (!parent_) return;
    auto &siblings = parent_->children;
    for (auto it = siblings.begin(); it != siblings.end(); ++it) {
        if (it->get() == this) {
            // 先将 unique_ptr 移出局部变量, 防止 erase 立即销毁 *this
            // 导致后续访问 parent_ 时已为野指针
            std::unique_ptr<View> self = std::move(*it);
            siblings.erase(it);
            parent_ = nullptr;
            // self 在离开作用域时销毁 (或由调用方接收 std::move 返回值扩展)
            return;
        }
    }
}

View *View::findById(const std::string &id) {
    if (props.id == id) return this;
    for (auto &child : children) {
        View *found = child->findById(id);
        if (found) return found;
    }
    return nullptr;
}

// ── dumpTreeText：布局/属性树文本（JS dumpTree 与 KWIK_DUMP_TREE 环境出口共用）──
namespace {
void appendTypedValue(const TypedProp &v, std::string &out) {
    if (auto *d = std::get_if<double>(&v)) {
        out += kwik::format("{:.6g}", *d);
    } else if (auto *b = std::get_if<bool>(&v)) {
        out += *b ? "true" : "false";
    } else if (auto *c = std::get_if<Color>(&v)) {
        out += kwik::format("#{:02X}{:02X}{:02X}{:02X}", c->r, c->g, c->b, c->a);
    } else if (auto *s = std::get_if<std::string>(&v)) {
        out += kwik::format("\"{}\"", *s);
    } else if (auto *t = std::get_if<Transform>(&v)) {
        out += kwik::format("tx={},ty={},rot={},scale={}", t->translateX, t->translateY, t->rotate, t->scale);
    } else if (auto *e = std::get_if<EdgeInsets>(&v)) {
        out += kwik::format("l={},t={},r={},b={}", e->left, e->top, e->right, e->bottom);
    }
}

void appendViewTree(const View &view, int depth, std::string &out) {
    std::string indent(static_cast<std::size_t>(depth) * 2, ' ');
    out += kwik::format("{}- {}{} [x={} y={} w={} h={}]\n", indent, to_string(view.type()),
                        view.props.id.empty() ? "" : kwik::format("#{}", view.props.id), view.frame.x, view.frame.y,
                        view.frame.width, view.frame.height);
    for (PropId id = 0; id < kPropCount; ++id) {
        const auto &m = getPropMeta(id);
        TypedProp v = view.readProperty(id);
        if (std::holds_alternative<std::monostate>(v)) continue;
        std::string val;
        appendTypedValue(v, val);
        out += kwik::format("{}  {} = {}\n", indent, m.name, val);
    }
    for (const auto &child : view.children) {
        if (child) appendViewTree(*child, depth + 1, out);
    }
    view.forEachDetachedChild([&](View *detached) {
        if (detached) appendViewTree(*detached, depth + 1, out);
    });
}
}    // namespace

std::string View::dumpTreeText(const std::string &rootId) const {
    const View *root = this;
    if (!rootId.empty()) {
        root = const_cast<View *>(this)->findById(rootId);
        if (!root) return {};
    }
    std::string out;
    appendViewTree(*root, 0, out);
    return out;
}



/** @see view.cppm echoBoundState */
void View::echoBoundState(const char *name) {
	if (!binding_ || boundPropName_ != name) { return; }    // 未绑定或属性不匹配
	std::string v = getProperty(name);
	if (v.empty() && boundTypeHint_ != PropType::String) { return; }    // 取不到有效值不回写
	switch (boundTypeHint_) {
	case PropType::Bool: binding_->setBool(bindKey_, v == "true"); break;
	case PropType::Int:
	case PropType::Float:
		binding_->setFloat(bindKey_, std::strtof(v.c_str(), nullptr)); break;    // JS number 即 double
	case PropType::String: binding_->setString(bindKey_, v); break;
	default: break;                                         // Color 等暂不支持命令式回声
	}
}

// ============================================================================
// 树级服务槽（多呈现）：根持本树服务指针，组件上行取。
// 槽位四个（kSvcLayerStack / kSvcAnimEngine / kSvcRenderBackend /
// kSvcClipboard），非扩展点——新增服务走 KwikRuntime 成员评审。
// 类型安全取用见 layer_stack 的 layersOf。
// ============================================================================
View::~View() {
    // 动画反注册：ActiveAnimation::target_ 在 start 时缓存本指针，节点在
    // 非整树重建路径（列表行回收、浮层关闭等）销毁后，残留动画 tick 会经
    // 悬空 target 调 applyAnimationFrame。整树 teardown 先行 stopAll 并
    // 解除接线（见 KwikRuntime::teardownJsBoundRuntime），此处判空跳过。
    if (auto *engine = static_cast<AnimationEngine *>(treeService(kSvcAnimEngine)))
        engine->stopByTarget(this);
}

void View::setTreeService(int slot, void *svc) {
    if (slot < 0 || slot >= kSvcSlotCount) return;
    if (parent_) return;    // 仅根节点接线（子节点槽恒空，上行到根取）
    treeSvc_[slot] = svc;
}

void *View::treeService(int slot) const {
    if (slot < 0 || slot >= kSvcSlotCount) return nullptr;
    const View *v = this;
    while (v->parent_) v = v->parent_;    // 上行到根
    return v->treeSvc_[slot];
}

// ============================================================================
// markDirty — 标记本控件区域为脏 + 向上冒泡
// ============================================================================
void View::markDirty() {
    listDirty_ = true;       // 视觉可能变化：清单待重编
    subtreeDirty_ = true;    // 自身也置位：根节点无父可冒泡，帧门（hasDirtySubtree）才能打开
    // 冒泡始终走根，不做「碰到已脏祖先即停」的早退：祖先残留 subtreeDirty_
    // 而本帧未将其重编码（被剔除/未画到）时，早退吞掉后续 markDirty 的冒泡
    // ——根不知情，帧门 hasDirtySubtree 永久关闭，滚动容器内输入键入/光标
    // 闪烁全部冻结，直到下一次全量重建（State 写）才复活。一次 markDirty
    // 多写几个祖先字段，代价可忽略。
    View *p = parent_;
    while (p) {
        p->subtreeDirty_ = true;
        p = p->parent_;
    }
}

// ============================================================================
// markAllDirty — 递归标记整棵子树为脏 (resize/rebuild 后调用)
// ============================================================================
void View::markAllDirty() {
    subtreeDirty_ = true;
    listDirty_ = true;    // 全量重绘 = 全部清单重编
    for (auto &c : children) {
        // reconcile 窗口内已被移出的空槽：reconcileChildren 匹配旧节点时先
        // std::move 出 vector（留下的 unique_ptr 为 null），随后 reconcileNode
        // 的组件属性同步（如 LayerView::applyLayerProps → activate/deactivate →
        // base->markAllDirty）会同步回走旧树——此窗口内遍历 children 必须
        // 跳过 null（move-out≠析构：该节点正被原地复用/移交，整树语义仍成立）
        if (!c) { continue; }
        c->markAllDirty();
    }
    // 独立 header/footer 子树不在 children 中，整树标脏同样覆盖
    forEachDetachedChild([](View *d) {
        if (d) d->markAllDirty();
    });
    // 向上冒泡
    View *p = parent_;
    while (p && !p->subtreeDirty_) {
        p->subtreeDirty_ = true;
        p = p->parent_;
    }
}

// ============================================================================
// markAllLayoutRepaint — 递归标记整棵子树需要"布局位移整带重绘" (resize 后调用)
//
// resize 时 frame 未变 (moved=false), 整带机制不经 layout() 激活; 裸路径③的
// drawUnderlay 用 underlayColor() 擦除会跳过渐变祖先 → 面板渐变被擦黑。
// 置 needsLayoutRepaint_ 使父级下一帧整片一次底图+自身背景重绘, 子级只画内容。
// ============================================================================
// markAllMeasureDirty — 递归标记整棵子树需要重新测量 (rebuild 后强制全量测量)
void View::markAllMeasureDirty() {
    needsMeasure_ = true;
    subtreeMeasure_ = false;
    for (auto &c : children) {
        if (!c) { continue; }    // 同 markAllDirty：reconcile 移出窗特殊跳过
        c->markAllMeasureDirty();
    }
    // 独立 header/footer 子树同样需要重新测量
    forEachDetachedChild([](View *d) {
        if (d) d->markAllMeasureDirty();
    });
}


/**
 * @brief 解析 transform 序列化格式（自原字符串解析链平移）
 *
 * 格式："tx,ty" / "tx,ty,rot" / "tx,ty,rot,scale"，绕中心变换。
 * @param s   字符串值
 * @param out 解析结果（成功时覆写）
 * @return true 格式合法
 */
static bool parseTransformString(const std::string &s, Transform &out) {
	auto comma1 = s.find(',');
	if (comma1 == std::string::npos) { return false; }
	Transform t;
	t.translateX = std::stof(s.substr(0, comma1));
	auto comma2 = s.find(',', comma1 + 1);
	if (comma2 == std::string::npos) {
		t.translateY = std::stof(s.substr(comma1 + 1));
		out = t;
		return true;
	}
	t.translateY = std::stof(s.substr(comma1 + 1, comma2 - comma1 - 1));
	auto comma3 = s.find(',', comma2 + 1);
	if (comma3 == std::string::npos) {
		t.rotate = std::stof(s.substr(comma2 + 1));
	} else {
		t.rotate = std::stof(s.substr(comma2 + 1, comma3 - comma2 - 1));
		t.scale = std::stof(s.substr(comma3 + 1));
	}
	out = t;
	return true;
}

// ==========================================================================
// getProperty — 通用属性总线 (基类)：表驱动，覆盖全部登记属性（含别名）
//   例外三例保留原语义：width/height 返回布局后的 frame；id 非 PropId 属性
// ============================================================================

// TypedProp → JS 字符串（getProp 回显 / State 绑定回声用）
static std::string formatPropValue(const TypedProp &v) {
    // 数值格式化统一 std::format（GCC16 std 模块下 snprintf 文本头与模块声明
    // 语言链接冲突，且模块版不可普通查找——format 语义与 %g/%.6g 等价）
    if (const auto *d = std::get_if<double>(&v)) {
        return kwik::format("{:.6g}", *d);
    }
    if (const auto *b = std::get_if<bool>(&v)) return *b ? "true" : "false";
    if (const auto *s = std::get_if<std::string>(&v)) return *s;
    if (const auto *c = std::get_if<Color>(&v)) {
        return kwik::format("#{:02X}{:02X}{:02X}{:02X}", c->r, c->g, c->b, c->a);
    }
    if (const auto *t = std::get_if<Transform>(&v)) {
        return kwik::format("{:g},{:g},{:g},{:g}",
                           t->translateX, t->translateY, t->rotate, t->scale);
    }
    if (const auto *e = std::get_if<EdgeInsets>(&v)) {
        return kwik::format("{:g},{:g},{:g},{:g}", e->left, e->top, e->right, e->bottom);
    }
    return "";    // monostate 等：无值
}

std::string View::getProperty(const char *name) const {
    if (strcmp(name, "width") == 0) return std::to_string(frame.width);
    if (strcmp(name, "height") == 0) return std::to_string(frame.height);
    if (strcmp(name, "id") == 0) return props.id;
    if (strcmp(name, "flexBasis") == 0 && props.flexBasisAuto) return "auto";
    PropId pid = propIdFromName(name);
    if (pid == kPropInvalid) return "";
    return formatPropValue(getPropMeta(pid).reader(props));
}

/**
 * @brief 字符串属性入口（非虚模板方法，禁止覆写）
 *
 * 字符串原样包装转发唯一虚入口；成功后命令式回声。
 */
bool View::setProperty(const char *name, const char *value) {
	if (!setPropertyTyped(name, TypedProp{std::string(value)})) { return false; }
	echoBoundState(name);
	return true;
}

// ============================================================================
// setBinding / echoBoundState — 反向绑定统一存储 + 命令式回声（设计 T）
//
// 回声仅由非虚 View::setProperty 在写入成功后调用；增量路径（notify）不经过
// 此处，且各组件 handler 为纯赋值，故结构性无递归。
// 规范化值取 getProperty 当前值：SpinBox 的 clamp、Dropdown 的映射天然生效。
// ============================================================================
void View::setBinding(std::unique_ptr<StateBinding> binding,
                      const std::string &stateKey,
                      const std::string &propName,
                      PropType typeHint) {
	binding_ = std::move(binding);
	bindKey_ = stateKey;
	boundPropName_ = propName;
	boundTypeHint_ = typeHint;
}

// clearBinding — 清除反向绑定状态（稳N1 配套：销毁/重绑路径调用，
// 及时释放 StateBinding 持有的 JS 引用，防悬空回写/泄漏）
void View::clearBinding() {
	binding_.reset();
	bindKey_.clear();
	boundPropName_.clear();
}

// ============================================================================
// setPropertyTyped 默认实现 — 描述符表直写 + string 形态按期望类型反推
//
// string 转换规则：getPropMeta(prop).reader(props) 返回值的变体类型即该属性
// 的期望类型——double→strtod、Color→parseHexColor、bool→typedToBool、
// Transform→专用格式、string 原样透传（position 等）；EdgeInsets 等不支持
// 字符串形态（与旧行为一致返回 false）。
// 行为差异说明（相对旧字符串链）：
//   - 非法数值（如 width="abc"）由 stof 抛异常改为返回 false；
//   - x/y/scale/translateX 等描述符属性新增字符串可写能力（旧链不支持，超集）；
//   - textColor/fontSize 为桩 writer，字符串可解析但写入无效果、返回 true。
// ============================================================================
bool View::setPropertyTyped(const char *name, const TypedProp &value) {
	// flexBasis 支持字符串 "auto"（reader 保持 double 供数值动画插值，这里显式兜底）
	if (strcmp(name, "flexBasis") == 0) {
		if (auto *s = std::get_if<std::string>(&value)) {
			std::string t = *s;
			std::size_t b = 0, e = t.size();
			while (b < e && std::isspace(static_cast<unsigned char>(t[b]))) ++b;
			while (e > b && std::isspace(static_cast<unsigned char>(t[e - 1]))) --e;
			t = t.substr(b, e - b);
			if (t == "auto") {
				props.flexBasisAuto = true;
				props.flexBasis = -1.0f;
				markDirty();
				requestLayout();
				return true;
			}
			char *end = nullptr;
			double d = std::strtod(t.c_str(), &end);
			if (end != t.c_str() && *end == '\0' && std::isfinite(d)) {
				props.flexBasisAuto = false;
				props.flexBasis = static_cast<float>(d);
				markDirty();
				requestLayout();
				return true;
			}
			return false;
		}
	}
	PropId prop = propIdFromName(name);
	if (prop == kPropInvalid) {
		// 未知名或组件未实现运行时写入（parse-only 键）：dev 告警替代静默
		Log::warn("属性 '{}' 未被 {} 接受（未知名或未实现运行时写入）", name, to_string(type()));
		return false;
	}

	TypedProp v = value;
	if (auto *s = std::get_if<std::string>(&v)) {   // string 形态 → 按期望类型反推转换
		const PropMeta &meta = getPropMeta(prop);
		if (!meta.reader || !meta.writer) { return false; }
		TypedProp expect = meta.reader(props);      // dummy-read：返回值类型即期望类型
		if (std::get_if<double>(&expect)) {
			char *end = nullptr;
			double d = std::strtod(s->c_str(), &end);
			// 全量消耗且有限才算数值："nan"/"inf" 串 strtod 能解析、"1e999"
			// 产生 ±Inf——均拒绝（NaN 沿布局链传播会致子树消失）
			if (end == s->c_str() || *end != '\0' || !std::isfinite(d)) { return false; }
			v = d;
		} else if (std::get_if<Color>(&expect)) {
			v = parseColor(*s);
		} else if (std::get_if<bool>(&expect)) {
			auto b = typedToBool(value);
			if (!b) { return false; }
			v = *b;
		} else if (std::get_if<Transform>(&expect)) {
			Transform t;
			if (!parseTransformString(*s, t)) { return false; }
			v = t;
		} else if (std::get_if<std::string>(&expect)) {
			// reader 返回 string 的属性（position 等）：字符串原样透传给 writer
			// （writer 自行按同源口径判定，如仅 "absolute" 置位）
		} else if (std::holds_alternative<std::monostate>(expect)) {
			// reader 不可表达的属性（shadow/align/borderStyle/gradient 等）：
			// 字符串原样透传给 writer 自解析（parse 同源函数在 core 层）
		} else {
			return false;                           // EdgeInsets 等：不支持字符串形态
		}
	}

	if (!writeProperty(prop, v)) return false;
	// transform/opacity/disabled 属继承绘制状态：子级命令矩阵/透明度烘焙后
	// 缓存，父级变更须整棵子树重编（含从非默认值恢复默认的路径）
	const bool drawStateProp = strcmp(name, "opacity") == 0 || strcmp(name, "transform") == 0 || strcmp(name, "scale") == 0
	                           || strcmp(name, "translateX") == 0 || strcmp(name, "translateY") == 0
	                           || strcmp(name, "rotate") == 0 || strcmp(name, "disabled") == 0;
	if (drawStateProp) markAllDirty();
	else markDirty();
	if (getPropMeta(prop).flags & PropFlags::Layout) { requestLayout(); }
	return true;
}

namespace {
/// 焦点通报载荷构造（FocusGained/FocusLost 共用）：mode 取自本节点
/// publishedTraits()——FocusManager 会话快照同源（非编辑器/无特征回退 Text）
FocusArgs focusArgsOf(const View &v) {
    FocusArgs a;
    if (auto traits = v.publishedTraits()) a.mode = traits->mode;
    return a;
}
}    // namespace

bool View::onEvent(const DispatchEvent &event) {
    // disabled：自身或祖先禁用时拒绝交互事件；FocusLost 例外（清焦点环/键盘态）
    if (!isEnabled() && event.type != DispatchEvent::Type::FocusLost) return false;
    // 通用 hover/pressed 状态跟踪（组件若提前消费事件已在入口自行调用，
    // 此处对落基类的路径兜底；幂等无副作用）
    updateInteractionState(event);
    // 键盘事件: 使用 keyCode/charCode 而非坐标；Enter/Space 先走控件激活
    //（Button 点击 / 勾选翻转 / 选中切换），未响应再落普通处理器链
    if (event.type == DispatchEvent::Type::KeyAction) {
        if ((event.keyCode == keyValue(Key::Enter) || event.keyCode == keyValue(Key::Space)) && keyboardActivate())
            return true;
        return handlers.dispatch(dispatchEventTypeToCode(event.type), static_cast<float>(event.keyCode),
                                 static_cast<float>(event.modifiers));
    }
    if (event.type == DispatchEvent::Type::KeyUp) {
        return handlers.dispatch(dispatchEventTypeToCode(event.type), static_cast<float>(event.keyCode),
                                 static_cast<float>(event.modifiers));
    }
    if (event.type == DispatchEvent::Type::CharInput) {
        return handlers.dispatch(dispatchEventTypeToCode(event.type), static_cast<float>(event.charCode), 0.0f);
    }
    if (event.type == DispatchEvent::Type::WindowResize) {
        // 载荷为窗口新尺寸（resizeWidth/Height，非坐标）——KeyAction 以
        // keyCode 充当 localX 的先例同源
        return handlers.dispatch(dispatchEventTypeToCode(event.type), static_cast<float>(event.resizeWidth),
                                 static_cast<float>(event.resizeHeight));
    }
    if (event.type == DispatchEvent::Type::WindowStateChanged) {
        // 载荷窗口状态（0/1/2）——同 resize 走位置参数通道（x=state）
        return handlers.dispatch(dispatchEventTypeToCode(event.type), static_cast<float>(event.windowState), 0.0f);
    }
    if (event.type == DispatchEvent::Type::WindowBack) {
        // 系统返回（Android 侧滑/BACK 合成）——无载荷；根声明 onBack 返回
        // true=消费（返回上一级），false=未消费（壳端走系统默认行为）
        return handlers.dispatch(dispatchEventTypeToCode(event.type), 0.0f, 0.0f);
    }
    // 焦点事件: FocusManager 注入、presetTarget 直投（无坐标载荷，消费不
    // 冒泡——焦点归属唯一，无链式传播语义）。载荷 {mode 输入模式}: 取自
    // 本节点 publishedTraits()（FocusManager 会话快照同源；非编辑器回退
    // Text）——观察面批次，onFocus/onBlur 从无参升级为受控载荷
    if (event.type == DispatchEvent::Type::FocusGained) {
        // focus-visible：只有键盘/程序化聚焦显示统一焦点环；指针点击聚焦
        // 仅更新焦点状态与 onFocus 槽，不画环（避免点 Switch 出矩形框）
        if (keyboardFocused_ != event.focusVisible) {
            keyboardFocused_ = event.focusVisible;
            markDirty();    // 焦点环出现/消失：本节点重编
        }
        if (handlers.onFocus) { handlers.onFocus(focusArgsOf(*this)); return true; }
        return false;
    }
    if (event.type == DispatchEvent::Type::FocusLost) {
        if (keyboardFocused_) {
            keyboardFocused_ = false;
            markDirty();    // 焦点环消失：清旧环区域
        }
        if (handlers.onBlur) { handlers.onBlur(focusArgsOf(*this)); return true; }
        return false;
    }

    // 滚轮事件: 专属 WheelArgs 通道（deltaMode/inertia 归一化载荷）；返回
    // false 时不消费，EventDispatcher 阶段② 继续沿可滚祖先链应用滚动
    if (event.type == DispatchEvent::Type::Scroll) {
        if (!handlers.onWheel) return false;
        Point comp = scrollCompensationOf(*this);
        WheelArgs wa;
        wa.x = event.globalX + comp.x - frame.x;
        wa.y = event.globalY + comp.y - frame.y;
        wa.gx = event.globalX;
        wa.gy = event.globalY;
        wa.deltaX = event.scrollX;
        wa.deltaY = event.scrollY;
        wa.deltaMode = static_cast<std::uint8_t>(event.deltaMode);
        wa.inertia = event.scrollInertia;
        return handlers.onWheel(wa);
    }

    // 指针按下：即使目标已处于键盘焦点（无 FocusGained 重发），也按
    // focus-visible 口径清掉焦点环，避免先键盘聚焦再鼠标点击残留边框
    if (event.type == DispatchEvent::Type::PointerDown && keyboardFocused_) {
        keyboardFocused_ = false;
        markDirty();
    }

    // 指针/手势事件: 事件 global 是滚动视口域、frame 是未滚动域——各滚动
    // 容器的 hitTest(+scrollOffset) 已沿途做域换算，回调坐标须等额补回
    // （scrollCompensationOf 沿真祖先链累加），否则滚动视口内组件的
    // e.x/e.y 偏差一个滚差（按钮页「取坐标」实测 e.y=-1627 同根）
    Point comp = scrollCompensationOf(*this);
    Point local = {event.globalX + comp.x - frame.x, event.globalY + comp.y - frame.y};
    int code = dispatchEventTypeToCode(event.type);
    // pan/双指手势事件透传累计位移 + scale/rotation，其余事件字段保持默认；
    // 原始指针事件透传 pointerId/button
    return handlers.dispatch(code, local.x, local.y, event.globalX, event.globalY, event.panDx, event.panDy,
                             event.pointerId, event.button, event.pinchScale, event.rotation);
}

// 指针命中选择：pointerEvents auto/none/box-none（CSS 对应物）
bool View::hitTestNone() const { return props.pointerEvents == PointerEvents::None; }
bool View::hitTestSelfAllowed() const { return props.pointerEvents == PointerEvents::Auto; }
CursorShape View::cursorShape() const {
    if (!isEnabled()) return CursorShape::NotAllowed;    // 禁用控件悬停提示
    return props.cursor;
}

// View::isEnabled — disabled 自身或沿祖先链级联（表单整体禁用）
bool View::isEnabled() const {
    if (props.disabled) return false;
    EventTarget *p = parent();
    return !p || p->isEnabled();
}

// View::acceptsFocus — 编辑控件 + 表单交互控件（Tab 焦序覆盖）
bool View::acceptsFocus() const {
    if (!isEnabled()) return false;
    switch (type()) {
    case ElementType::Input:
    case ElementType::TextArea:
    case ElementType::Button:
    case ElementType::Checkbox:
    case ElementType::RadioButton:
    case ElementType::Switch:
    case ElementType::Tabs:
    case ElementType::Slider:
    case ElementType::Dropdown:          // 触发器可聚焦：弹层归还锚点 + Tab 可达
    case ElementType::DateTimePicker:    // 同上
    case ElementType::TreeMenu:          // 树键盘导航入口（层内行焦序由组件自持）
        return true;
    default: return false;
    }
}

// View::findEscapeConsumer — ESC 显式查询：逆 z 序（后添加者视觉在上层
// 优先）递归子树，命中 acceptsEscape 的最顶层组件即返回；无命中再查自身
EventTarget *View::findEscapeConsumer() {
    for (auto it = children.rbegin(); it != children.rend(); ++it) {
        if ((*it)->drawnElsewhere_) continue;    // 借根子树由其所属层栈应答
        if (auto *t = (*it)->findEscapeConsumer()) return t;
    }
    return acceptsEscape() ? this : nullptr;
}

// View::collectFocusables — Tab 焦序 DFS：顺 z 序（先添加者先得焦，与
// DOM/挂载序同向）先序递归子级；借根子树由其所属层栈应答（弹层内容
// 不属页面焦序，与 findEscapeConsumer 同规则）
void View::collectFocusables(std::vector<EventTarget *> &out) {
    if (acceptsFocus()) out.push_back(this);    // 先序：可聚焦容器先于子级入序（基类恒 false，表单控件族即叶）
    for (auto &c : children) {
        if (c->drawnElsewhere_) continue;    // 借根子树由其所属层栈应答
        c->collectFocusables(out);
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// 属性描述符驱动 — read / write / applyAnimationFrame
// ═══════════════════════════════════════════════════════════════════════════

TypedProp View::readProperty(PropId prop) const {
    const auto &meta = getPropMeta(prop);
    if (!meta.reader) return std::monostate{};
    return meta.reader(props);
}

namespace {
/**
 * @brief writer 容错调用 — 变体类型不匹配时跳过并告警，不抛异常
 *
 * 手写行 writer 与生成行 typed_to_member 均以 std::get 取期望变体，错型会抛
 * std::bad_variant_access。当前无活跃触发链（字符串入口按 reader 期望类型
 * 反推；动画帧类型与 reader 同源），此处兜底防未来直调 writeProperty 或新
 * 入口误用——异常不得穿出渲染主循环或 JS 边界。返回 false = 未写入。
 */
bool writePropChecked(ViewProps &props, const PropMeta &meta, const TypedProp &value) {
    try {
        meta.writer(props, value);
        return true;
    } catch (const std::bad_variant_access &) {
        Log::warn("属性 '{}' 写入类型不匹配（变体 index={}）——已跳过", meta.name,
                  static_cast<int>(value.index()));
        return false;
    }
}
}    // namespace

bool View::writeProperty(PropId prop, const TypedProp &value) {
    const auto &meta = getPropMeta(prop);
    if (!meta.writer) return true;    // parse-only 键（无 writer）：沿用既有“接受”语义
    return writePropChecked(props, meta, value);
}

void View::applyAnimationFrame(PropId prop, const TypedProp &value) {
    const auto &meta = getPropMeta(prop);
    if (!meta.writer) return;
    // 动画帧数值 NaN/±Inf 拒绝（插值残留/JS NaN 注入）：写入会沿布局传播
    if (auto *d = std::get_if<double>(&value); d && !std::isfinite(*d)) {
        Log::warn("动画帧属性 '{}' 非有限数值已跳过", meta.name);
        return;
    }
    if (!writePropChecked(props, meta, value)) return;
    // 继承绘制状态动画（opacity/transform 分量/disabled）逐帧须让子级
    // 清退已烘焙的旧矩阵/透明度缓存
    const std::string_view pname = meta.name;
    const bool drawStateProp = pname == "opacity" || pname == "transform" || pname == "scale" || pname == "translateX"
                               || pname == "translateY" || pname == "rotate" || pname == "disabled";
    if (drawStateProp) markAllDirty();
    else markDirty();
    if (meta.flags & PropFlags::Layout) { requestLayout(); }
}

void View::requestLayout() {
    needsMeasure_ = true;
    needsRelayout_ = true;
    View *p = parent_;
    while (p && !(p->subtreeMeasure_ && p->subtreeLayout_)) {
        p->subtreeMeasure_ = true;
        p->subtreeLayout_ = true;
        p = p->parent_;
    }
}

const ThemeData &View::theme() const {
    if (parent_) return parent_->theme();
    return ThemeData::defaultTheme();
}

void View::resolveThemeDefaultsTree() {
    for (auto &c : children) {
        if (c) c->resolveThemeDefaultsTree();
    }
    forEachDetachedChild([](View *detached) {
        if (detached) detached->resolveThemeDefaultsTree();
    });
    // 通用 ViewProps 层 token（容器同样可用；组件专用字段由覆写处理）
    const ThemeData &t = theme();
    for (const auto &[prop, tok] : props.themeTokens) {
        if (prop == "background") {
            if (auto v = t.resolveToken(tok)) props.background = *v;
        } else if (prop == "borderColor") {
            if (auto v = t.resolveToken(tok)) props.borderColor = *v;
        } else if (prop == "borderRadius") {
            if (auto v = t.resolveFloat(tok)) props.borderRadius = *v;
        } else if (prop == "hover.background") {
            if (auto v = t.resolveToken(tok)) props.hover.background = *v;
        } else if (prop == "hover.borderColor") {
            if (auto v = t.resolveToken(tok)) props.hover.borderColor = *v;
        } else if (prop == "pressed.background") {
            if (auto v = t.resolveToken(tok)) props.pressed.background = *v;
        } else if (prop == "pressed.borderColor") {
            if (auto v = t.resolveToken(tok)) props.pressed.borderColor = *v;
        }
    }
    resolveThemeDefaults();
}
