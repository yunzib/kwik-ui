
#include <cfloat>    // FLT_MAX（onLayout 容器约束高度上限）
// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>

#include "kwik/element/layer_view.h"

#include "kwik/element/view.h"
#include "kwik/element/layer_stack.h"
#include "kwik/event/event.h"
#include "kwik/core/keys.h"
#include "kwik/core/props.h"
#include "kwik/core/props_compare.h"
#include "kwik/core/types.h"
#include "kwik/render/graphics.h"
#include "kwik/core/log.h"
#include "kwik/core/constraints.h"
#include "kwik/element/layout/out_of_flow.h"

#include "kwik/std_umbrella.h"

// LayerStack 实现已拆至 kwik.element.layer_stack（layer_stack.cpp）；
// 本文件只剩 LayerView（统一浮层实现）。



// ══════════════════════════════════════════════════════════════
// LayerView — 统一浮层实现（替代 Dialog/Tip）
// ══════════════════════════════════════════════════════════════
LayerView::~LayerView() {
    // 弹层在树重建/条件移除中被析构前归还模态焦点（服务已解绑时安全跳过）
    endModalFocus();
    // 析构后 draw 永不执行，deactivate 的延迟注销（等下一帧 draw 发布空清单）
    // 无法收尾——必须硬注销，防 LayerStack 残留悬空 borrowed 指针（对照
    // MenuView/CalendarView/Keyboard 析构硬注销）。publishedList_ 为
    // shared_ptr 快照，渲染线程在飞帧持引用不悬空。根未接线（teardown 已
    // 解除/防御路径）时 layersOf 为空，跳过即可。
    if (registered_) {
        if (auto *ls = layersOf(this)) ls->unregisterLayerView(this);
    }
}

// 未激活层不进入 Tab 焦序（deactivate 延迟注销期间仍留在 LayerStack::layers_）
void LayerView::collectFocusables(std::vector<EventTarget *> &out) {
    if (!lp_.active) return;
    View::collectFocusables(out);
}

void LayerView::beginModalFocus() {
    if (!lp_.modal || focusPushed_) return;
    FocusManager *fm = focusManagerOf(this);
    if (!fm) return;    // 未接线（离树/测试直构）时不建栈帧，避免孤儿弹栈
    fm->pushFocus();    // 保存打开前焦点（null 也压空帧，保持嵌套作用域配对）
    focusPushed_ = true;
    // 模态打开：焦点移入层内首个可聚焦控件；层内无可聚焦项则清空焦点
    // （避免焦点环留在遮罩背后，同时关闭时仍由 popFocus 归还前置焦点）
    std::vector<EventTarget *> order;
    collectFocusables(order);
    if (!order.empty()) {
        if (order.front() != fm->focused()) fm->applyFocus(order.front());
    } else {
        fm->applyBlur();
    }
}

void LayerView::endModalFocus() {
    if (!focusPushed_) return;
    focusPushed_ = false;
    if (FocusManager *fm = focusManagerOf(this)) fm->popFocus();
}

// findTarget：经 layersOf(this)->base()->findById，不需 RootView 完整类型
View *LayerView::findTarget() {
    if (lp_.anchor.empty()) return nullptr;
    if (auto *base = layersOf(this)->base()) return base->findById(lp_.anchor);
    return nullptr;
}

// ── 容器模式定位：视口 9 锚点（复用 Dialog 算法；position 已规范化）──
float LayerView::calcContentX(float cw, float rw) const {
    const auto &pos = lp_.position;
    if (pos == "left" || pos == "topLeft" || pos == "bottomLeft") { return lp_.offsetX; }
    if (pos == "right" || pos == "topRight" || pos == "bottomRight") { return rw - cw - lp_.offsetX; }
    return (rw - cw) * 0.5f + lp_.offsetX;
}
float LayerView::calcContentY(float ch, float rh) const {
    const auto &pos = lp_.position;
    if (pos == "top" || pos == "topLeft" || pos == "topRight") { return lp_.offsetY; }
    if (pos == "bottom" || pos == "bottomLeft" || pos == "bottomRight") { return rh - ch - lp_.offsetY; }
    return (rh - ch) * 0.5f + lp_.offsetY;
}

// ── 容器模式定位：anchor 锚定（复用 Tip 算法，目标 frame 全局坐标）──
Rect LayerView::calcAnchorRect(float cw, float ch) {
    View *target = findTarget();
    if (!target) return {0, 0, cw, ch};
    Rect tf = target->frame;    // frame 已是父链布局域（滚动容器内未滚动）
    // 锚点在滚动容器内（docsite 内容 ScrollView 滚动后）：布局 frame 未滚动，而
    // 层内容在屏幕域合成——按 View::onEvent 同款口径反向补偿（屏幕 =
    // 未滚动 − scrollCompensationOf），滚多少 tooltip 跟到实际按钮位置
    Point comp = scrollCompensationOf(*target);
    tf.x -= comp.x;
    tf.y -= comp.y;
    float tx = 0, ty = 0;
    const auto &pos = lp_.position;
    if (pos == "out-top") {
        tx = tf.x + tf.width * 0.5f - cw * 0.5f + lp_.offsetX;
        ty = tf.y - lp_.offsetY - ch;
    } else if (pos == "out-bottom") {
        tx = tf.x + tf.width * 0.5f - cw * 0.5f + lp_.offsetX;
        ty = tf.y + tf.height + lp_.offsetY;
    } else if (pos == "out-left") {
        tx = tf.x - lp_.offsetX - cw;
        ty = tf.y + tf.height * 0.5f - ch * 0.5f + lp_.offsetY;
    } else if (pos == "out-right") {
        tx = tf.x + tf.width + lp_.offsetX;
        ty = tf.y + tf.height * 0.5f - ch * 0.5f + lp_.offsetY;
    } else {    // center
        tx = tf.x + tf.width * 0.5f - cw * 0.5f + lp_.offsetX;
        ty = tf.y + tf.height * 0.5f - ch * 0.5f + lp_.offsetY;
    }
    return {tx, ty, cw, ch};
}

// ── onMeasure：中树足迹恒 0（激活与否均不占父链布局空间）──
// 层在树内不参与父链排版：全屏 frame 由 activate()（离树 measure+layout 到
// base->frame）与本类 onLayout（父链重排经过时把 frame 再投影回 base 全屏）
// 维持，绘制/合成全走 LayerStack 全屏域。原"激活→返回 base 全屏"测量使
// 挂中树的 Layer（docsite 示例卡内 tooltip/toast）激活即以全窗尺寸顶开
// 后续兄弟内容（布局空白一片，移出复位——关闭态本就 {0,0}）。
// View::measure 包装层不做 constrain，onMeasure 返回什么父链就认什么。
Size LayerView::onMeasure(Constraints) {
    return {0, 0};
}

// ── onLayout：双模式 ──
void LayerView::onLayout() {
    if (!lp_.active) return;
    // 离树/服务未接线时安全跳过；初始 active=true 在首次有 LayerStack+base 的
    // 布局路径中补注册（构造期尚无树服务，不能直接 activate）
    auto *ls = layersOf(this);
    if (!ls) return;
    auto *base = ls->base();    // View* 即可，frame public
    if (!base) return;
    if (!registered_) {
        activate();    // 注册 + 全屏 measure/layout + 焦点同步；重入 onLayout 时已 registered
        return;
    }
    Rect rf = base->frame;
    frame = rf;    // 层始终全屏（mask 用）

    if (!isContainerMode()) {
        // 自由模式：基准原点 = base（全屏 frame）内容区原点；View 流式子项 + position:"absolute"
        // 脱离流统一语义（children 用 absolute + x/y 自由定位）
        View::onLayout();
        return;
    }

    // 容器模式：测量 children 算容器尺寸 → 定位 contentBounds → children 在容器内布局
    // padding 百分比基准 = 容器所在 base 视口宽（CSS containing block 口径）
    EdgeInsets pad = lp_.padding.resolved(std::max(0.0f, rf.width));
    float cw = lp_.width;
    float iw = cw - pad.horizontal();
    if (iw < 0) iw = 0;

    Constraints cc = {0, iw > 0 ? iw : rf.width, 0, FLT_MAX};
    std::size_t n = children.size();
    std::vector<float> childHeights(n, 0.0f);
    float sum = 0, maxW = 0;
    for (std::size_t i = 0; i < n; ++i) {
        auto &child = children[i];
        // 隐藏/absolute 子项不参与流测量与容器自动宽高
        if (!child->props.visible || child->props.absolute) continue;
        Size s = child->measure(cc);
        float h = std::isnan(s.height) ? 0 : s.height;
        childHeights[i] = h;
        sum += h;
        if (s.width > maxW) maxW = s.width;
    }
    if (cw <= 0) cw = maxW + pad.horizontal();
    float ch = (lp_.height > 0) ? lp_.height : (sum + pad.vertical());
    float maxH = rf.height * 0.9f;
    if (ch > maxH) ch = maxH;

    if (lp_.anchor.empty()) {
        contentBounds_ = {rf.x + calcContentX(cw, rf.width), rf.y + calcContentY(ch, rf.height), cw, ch};
    } else {
        contentBounds_ = calcAnchorRect(cw, ch);
        // 边缘回弹：锚定定位越出 base 视口（out-top 撞窗口顶等）钳回窗内——
        // 防浮层大半落到窗外不可见（贴顶示例卡 / 窗口较矮时即症状）
        if (contentBounds_.x < rf.x) { contentBounds_.x = rf.x; }
        if (contentBounds_.y < rf.y) { contentBounds_.y = rf.y; }
        if (contentBounds_.x + contentBounds_.width > rf.x + rf.width) {
            contentBounds_.x = rf.x + rf.width - contentBounds_.width;
        }
        if (contentBounds_.y + contentBounds_.height > rf.y + rf.height) {
            contentBounds_.y = rf.y + rf.height - contentBounds_.height;
        }
    }

    // 容器内容区 = contentBounds 扣除 padding（absolute 子项相对该内容区定位）
    float ix = contentBounds_.x + pad.left;
    float iy = contentBounds_.y + pad.top;
    float contentW = std::max(0.0f, iw > 0 ? iw : (cw - pad.horizontal()));
    float contentH = std::max(0.0f, contentBounds_.height - pad.vertical());
    float y0 = iy;
    for (std::size_t i = 0; i < n; ++i) {
        auto &child = children[i];
        if (!child->props.visible) continue;
        if (child->props.absolute) {
            // absolute 脱离流：共享定位器相对容器内容区定位（缺省轴 0、拉伸、显式尺寸优先、x/y 叠加）
            Size cs = child->measure(Constraints::loose(Size{contentW, contentH}));
            child->layout(solveOutOfFlow(child->props, cs, ix, iy, contentW, contentH));
            continue;
        }
        // 流式子项：x/y 作为最终位置偏移叠加（不改变容器自动高度）
        child->layout({ix + child->props.x, y0 + child->props.y, contentW, childHeights[i]});
        y0 += childHeights[i];
    }
}

void LayerView::onDraw(Graphics &g) {
    if (!lp_.active) return;

    g.save();    // 首个 save：透传帧(仅子树脏)抑制自身绘制，全量帧正常画
    if (lp_.modal && !lp_.transparent) { g.drawRect(frame, lp_.maskColor); }

    if (isContainerMode() && !lp_.transparent) {
        g.clipRoundedRect(contentBounds_, lp_.borderRadius);
        g.drawRoundedRect(contentBounds_, lp_.borderRadius, lp_.background);
    }

    if (isContainerMode() && !lp_.transparent) {
        View::onDraw(g);    // children（容器 clip 内，脏子节点各自域内正常绘制）
    } else {
        // transparent+容器（tooltip/toast）：无容器 clip，但按 contentBounds 自绘 lp 背景
        // （通用背景已禁用，透明层底色唯一来源；避免走全屏 frame 铺色）
        if (lp_.transparent && isContainerMode() && lp_.background.isVisible()) {
            g.drawRoundedRect(contentBounds_, lp_.borderRadius, lp_.background);
        }
        View::onDraw(g);    // 自由 / transparent：children
    }
    g.restore();    // 弹出本域 clip（pushes 归零）
}

// ── hitTest：modal 阻断 / transparent 穿透 / children 优先 ──
EventTarget *LayerView::hitTest(Point p) {
    if (!lp_.active || !props.visible) return nullptr;
    if (hitTestNone()) return nullptr;    // pointerEvents:none → 整层放行（同 transparent 语义）
    bool needSort = false;
    for (auto &c : children)
        if (c->props.z != 0) {
            needSort = true;
            break;
        }
    if (needSort) {
        std::vector<View *> sorted;
        for (auto &c : children) sorted.push_back(c.get());
        std::stable_sort(sorted.begin(), sorted.end(), [](View *a, View *b) { return a->props.z > b->props.z; });
        for (auto *c : sorted)
            if (auto *hit = c->hitTest(p)) return hit;
    } else {
        for (auto it = children.rbegin(); it != children.rend(); ++it)
            if (auto *hit = (*it)->hitTest(p)) return hit;
    }
    // 仅 modal 拦截（命中容器=this，阻断 base）；非 modal 一律穿透（只让具体 children 命中）
    // box-none：自身不参与（modal 拦截一并关闭，子节点照常）
    if (!hitTestSelfAllowed()) return nullptr;
    if (lp_.transparent) return nullptr;
    // 容器模式与自由模式同口径：modal 遮罩全屏拦截（自由模式无容器边框也不得穿透）
    return lp_.modal ? this : nullptr;
}

// ── onEvent：ESC 关 / mask 点击关 / 内容消耗 ──
bool LayerView::onEvent(const DispatchEvent &event) {
    if (!lp_.active) return false;
    if (event.type == DispatchEvent::Type::KeyAction && event.keyCode == keyValue(Key::Escape)) {
        if (lp_.modal) {
            close();
            return true;
        }
        return false;
    }
    if (event.type == DispatchEvent::Type::Tap || event.type == DispatchEvent::Type::PointerDown) {
        if (lp_.transparent) return false;
        Point global{event.globalX, event.globalY};
        if (!contentBounds_.contains(global)) {
            // close 内 onClose 回调可能同步移除自身（模态自关闭常见模式），
            // 之后不可再读 this——先暂存 modal 再关
            const bool modal = lp_.modal;
            if (modal && lp_.maskClosable) { close(); }
            return modal;
        }
        return lp_.modal;   // modal 行为不变，非 modal 点容器内空区穿透到 base
    }
    return lp_.modal;
}

// ── 薄重写：关闭态发布空清单（从合成摘除）+ 完成延迟注销，激活态委托 View::draw ──
void LayerView::draw(Graphics &g) {
    if (!lp_.active) {
        clearAllDirtySubtree();
        // 清单路径关键：发布空清单使复合根跳过本层——否则关闭后 publishedList_
        // 仍持旧内容（遮罩+弹框），渲染线程每帧继续画出。内部把本层最近绘制
        // 区域并入伤害，base 清单在伤害带内重放填补（模态全屏遮罩→全屏填补）
        publishEmptyList(g);
        if (registered_) {
            // 摘除完成，此刻才真正注销（deactivate 只置状态，见下）
            if (auto *ls = layersOf(this)) ls->unregisterLayerView(this);
            registered_ = false;
            drawnElsewhere_ = false;
        }
        return;
    }
    View::draw(g);
}

// ── activate / deactivate（经 layersOf 上行本树层树，不依赖 RootView）──
void LayerView::tryActivate() {
    if (!lp_.active || registered_) return;
    auto *ls = layersOf(this);
    if (!ls || !ls->base()) return;
    activate();
}

void LayerView::activate() {
    auto *ls = layersOf(this);
    if (!ls) {    // 离树/服务未接线：空指针防御（不注册，markDirty 供后续接线重试）
        markAllDirty();
        return;
    }
    if (!registered_) {
        ls->registerLayerView(this);
        registered_ = true;
        drawnElsewhere_ = true;
    } else {
        // deactivate 的注销延迟到下一帧 draw（发布空清单后）；同帧内先关后开
        // （State 抖动/多字段 setProp）时仍留在 LayerStack，恢复借根标记即可，
        // 不能提前 return 跳过布局刷新与焦点栈同步
        drawnElsewhere_ = true;
    }
    if (auto *base = ls->base()) {
        Constraints c = {0, base->frame.width, 0, base->frame.height};
        measure(c);
        layout(base->frame);
        // 关键修复：弹层(尤其 modal 全屏遮罩)激活时，本帧 layer tree 会因弹框
        // 借根而不会经 root 子节点循环重画 base 兄弟。三缓冲+LOAD_OP_LOAD 下，
        // 半透明遮罩需 base 当前帧已重录到 layer tree 才能正确"暗化 base"显示。
        // 对 base 递归 markAllDirty → root 进入 View::draw ③态(自身脏)→ 重画
        // 根灰底 + 递归标记 base 兄弟脏 → 兄弟在其循环内重录。弹框随后在 drawAll
        // 末尾 layer->draw 在 base 之上合成 → 遮罩暗化 base。
        base->markAllDirty();
    }
    markAllDirty();    // 弹层子树脏（含 children）
    beginModalFocus();    // 模态焦点陷阱：压栈归还帧 + 焦点移入层内/清空
}

void LayerView::deactivate() {
    endModalFocus();    // 关闭路径统一归还焦点（active=false/ESC/mask 关闭/销毁）
    if (!registered_) return;
    auto *ls = layersOf(this);
    if (!ls) { registered_ = false; drawnElsewhere_ = false; return; }
    // 注销推迟到下一帧 LayerView::draw（inactive 分支）：先经 publishEmptyList
    // 发布空清单 + 并入伤害区，再真正注销。立即注销会让 drawAll 不再遍历本层 →
    // publishEmptyList 永不执行 → publishedList_ 残留旧遮罩/弹框，复合根每帧
    // 继续回放（表现为"弹框关不掉、遮罩区域不刷新"）。
    // drawnElsewhere_ 保持 true：本帧 base 树仍跳过本层（避免内联双画）。
    if (auto *base = layersOf(this)->base()) { base->markAllDirty(); }
    markAllDirty();    // 保证下一帧 draw 被调用以完成摘除
}

// ── close / fireClose ──
void LayerView::close() {
    if (!lp_.active) return;
    lp_.active = false;
    deactivate();
    markDirty();
    requestLayout();
    fireClose();
}

void LayerView::fireClose() {
    if (handlers.onClose) { handlers.onClose(); }
}

// ── 属性读写 ──
std::string LayerView::getProperty(const char *name) const {
    if (strcmp(name, "active") == 0) return lp_.active ? "true" : "false";
    if (strcmp(name, "modal") == 0) return lp_.modal ? "true" : "false";
    if (strcmp(name, "open") == 0) return lp_.active ? "true" : "false";
    // position/anchor 属 LayerProps 锚点字段（与 setPropertyTyped 专有拦截配对）；
    // 不回显 lp_ 会被基类 position 行（ViewProps::absolute）误读
    if (strcmp(name, "position") == 0) return lp_.position;
    if (strcmp(name, "anchor") == 0) return lp_.anchor;

    return View::getProperty(name);
}



// ============================================================================
// setPropertyTyped — 属性写入唯一入口
//
// active/open/modal/maskClosable/transparent/width/height/borderRadius/
// offsetX/offsetY/position/anchor 均为 LayerView 专有字段（lp_），
// 必须在基类兜底前消费，避免误写 ViewProps.width 等同名通用属性。
// 原 typed 经 setProperty("active",…) 回环调用的写法随旧函数一并删除。
// ============================================================================
bool LayerView::setPropertyTyped(const char *name, const TypedProp &value) {
	if (strcmp(name, "active") == 0 || strcmp(name, "open") == 0) {
		auto b = typedToBool(value);
		if (!b) { return false; }
		if (*b != lp_.active) {
			lp_.active = *b;
			if (*b) { activate(); } else { deactivate(); }
			markDirty();
			requestLayout();
		}
		return true;
	}
	if (strcmp(name, "modal") == 0 || strcmp(name, "maskClosable") == 0 ||
	    strcmp(name, "transparent") == 0) {
		auto b = typedToBool(value);
		if (!b) { return false; }
		if (strcmp(name, "modal") == 0) {
			bool wasModal = lp_.modal;
			lp_.modal = *b;
			// 激活期间模态属性翻转：同步焦点陷阱/归还栈（关模态=弹栈归前置焦点）
			if (lp_.active && wasModal != lp_.modal) {
				if (lp_.modal) beginModalFocus();
				else endModalFocus();
			}
			markDirty();
		}
		else if (strcmp(name, "maskClosable") == 0) { lp_.maskClosable = *b; }   // 原实现无重绘
		else { lp_.transparent = *b; markDirty(); }
		return true;
	}
	// 尺寸/偏移：变化影响布局 → requestLayout（原 try/stof 换宽容提取）
	if (strcmp(name, "width") == 0 || strcmp(name, "height") == 0 ||
	    strcmp(name, "offsetX") == 0 || strcmp(name, "offsetY") == 0 ||
	    strcmp(name, "borderRadius") == 0) {
		auto v = typedToFloat(value);
		if (!v) { return false; }
		if (strcmp(name, "width") == 0) { lp_.width = *v; }
		else if (strcmp(name, "height") == 0) { lp_.height = *v; }
		else if (strcmp(name, "offsetX") == 0) { lp_.offsetX = *v; }
		else if (strcmp(name, "offsetY") == 0) { lp_.offsetY = *v; }
		else { lp_.borderRadius = *v; }
		markDirty();
		if (strcmp(name, "borderRadius") != 0) { requestLayout(); }    // 圆角仅重绘
		return true;
	}
	if (strcmp(name, "position") == 0 || strcmp(name, "anchor") == 0) {
		auto *s = std::get_if<std::string>(&value);
		if (!s) { return false; }
		if (strcmp(name, "position") == 0) { lp_.position = canonicalLayerPosition(*s); }
		else { lp_.anchor = *s; }
		markDirty();
		requestLayout();
		return true;
	}
	return View::setPropertyTyped(name, value);
}

// ── reconcile 同步：整体覆盖 LayerProps + active 受控回写门 ──
void LayerView::applyLayerProps(const LayerProps &lp) {
    stripGenericBackground();
    // P1a：按上轮解析原件比对——主题回填色不参与零动作判定
    const bool sameParsed = structPropsEqual(lp, lastParsedProps_);
    lastParsedProps_ = lp;
    // active 门控：本次解析值与上轮声明字面量相同 = rebuild 未声明新 active
    // （无关 State 写触发 rebuild、首帧字面量重放等路径）→ 保留命令式运行值，
    // 且不做状态迁移。门控缺失时声明式字面量（active:false）在每次 reconcile
    // 强制接管：setProp 激活后任何 State 写 rebuild，浮层立刻被打回关闭态
    // （通知/提示随整树重渲染闪失）——同 StackIndex 的 index 门控
    bool activeFresh = (lp.active != lastParsedActive_);
    lastParsedActive_ = lp.active;
    if (sameParsed) {
        // 解析原件未变：还原遮罩/背景色槽位供 resolveThemeDefaults 重放，
        // 保留运行 active/modal/几何等命令式状态
        lp_.maskColor = lp.maskColor;
        lp_.background = lp.background;
        return;
    }
    bool wasActive = lp_.active;    // 命令式运行值（setProp/close 写入；须在覆盖前捕获）
    bool wasModal = lp_.modal;
    lp_ = lp;
    lp_.position = canonicalLayerPosition(lp_.position);
    if (activeFresh && lp_.active != wasActive) {
        // 声明式 active 实际变更 → 状态迁移（activate/deactivate 内处理
        // 注册/布局/脏标记）；仅跟踪声明字面量，命令式可见性不参与门基线
        if (lp_.active) { activate(); } else { deactivate(); }
        return;
    }
    lp_.active = wasActive;    // 未声明新值：恢复运行值（门关路径）
    if (lp_.active && lp_.modal != wasModal) {
        // 激活态 reconcile 改 modal：与 setPropertyTyped 同口径同步焦点栈
        if (lp_.modal) beginModalFocus();
        else endModalFocus();
    }
    if (lp_.active) { markAllDirty(); requestLayout(); }    // 字段级变化：重绘重排
}

void LayerView::stripGenericBackground() {
    props.background = Color::transparent();
    props.borderWidth = 0.0f;
    props.borderColor = Color{0, 0, 0, 0};
    props.gradient = std::nullopt;
    props.shadow.reset();
}

void LayerView::resolveThemeDefaults() {
    // ViewProps 级 background 的 @token 由 resolveViewPropTokens 先行回填；
    // Layer 背景唯一来源是 lp_.background，此处再次清除通用背景防重复铺底
    stripGenericBackground();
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
    if (!c("maskColor", lp_.maskColor))
        if (lp_.maskColor.isTransparent()) lp_.maskColor = Color{0, 0, 0, 102};
    if (!c("background", lp_.background))
        if (lp_.background.isTransparent()) lp_.background = t.colors.surface;
}
