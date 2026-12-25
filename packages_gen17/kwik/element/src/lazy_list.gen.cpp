// ============================================================================
// lazy_list.cpp — LazyList 虚拟化滚动列表实现
//
// 与 list_layout.cpp 的差异集中在 updateWindow()：
//   ListLayout 一次性布局全部子项；这里按滚动位置动态出窗。
// 窗口算法（updateWindow）：
//   ① findFirstVisible 定位窗口首行（固定 O(1) / 可变线性扫描）
//   ② 顺延窗口至覆盖 视口+overscan
//   ③ 头部/尾部出窗行 discardRow（先解绑后销毁）
//   ④ 头部/尾部补行 buildItem → 新 LazyListRow
//   ⑤ 全窗行 layout（可变模式实测长度 → sizes_ 缓存，随后收敛）
//   ⑥ 重算内容总尺寸 + clamp scrollOffset
// ============================================================================

// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>


#include "kwik/element/lazy_list.h"

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"
#include "kwik/event/event.h"

#include "kwik/std_umbrella.h"

namespace {
// 百分比 padding 解析（基准 = 父内容宽；布局相缓存约束无界时回退 frame 宽）
EdgeInsets lazyListPadding(const LazyList &list) {
    const Constraints &lc = list.lastLayoutConstraints();
    float basis = lc.maxWidth < Constraints::INF ? lc.maxWidth : list.frame.width;
    return list.props.padding.resolved(basis);
}
}    // namespace

// ============================================================================
// LazyListRow
// ============================================================================
void LazyListRow::setItem(int index, std::unique_ptr<View> item) {
    index_ = index;
    children.clear();             // 旧 item 销毁（出窗行已先经 discardItem 解绑，此处仅新行调用）
    addChild(std::move(item));    // item parent_=row，事件可冒泡
    markAllMeasureDirty();        // 强制重测（needsMeasure_ 私有，公开入口）
    markDirty();
}

Size LazyListRow::onMeasure(Constraints constraints) {
    if (children.empty()) return {0, 0};
    return children.front()->measure(constraints);
}

void LazyListRow::onLayout() {
    if (children.empty()) return;
    // 虚拟行槽位固定占满整行（仅流内）：item 根的 position:"absolute" 不脱流；
    // x/y 仍按统一语义作为最终位置偏移叠加在行槽位结果上
    auto &item = *children.front();
    item.layout(Rect{frame.x + item.props.x, frame.y + item.props.y, frame.width, frame.height});
}

void LazyListRow::onDraw(Graphics &g) {
    if (children.empty()) return;
    // 行内容子树强制脏：drawForced 仅保证行自身录制，内部子节点（Text 等）
    // 绘制仍走 dirty 判断（view.cpp:345）；item 由 itemBuilder 在布局期创建、
    // 错过树级 markAllDirty → 行重绘前先标脏，子节点才恒被绘制。
    // 用 no-bubble 变体：本行内容就在 LazyList 当前清单内即时重编，冒泡回
    // LazyList 会让它在编码后仍判脏 → 每帧整表重录。
    children.front()->markSubtreeDirtyNoBubble();
    children.front()->drawForced(g);    // 行内容恒在 LazyList 的 clip+translate 内录制
}

// ============================================================================
// LazyList — 构造 / 析构 / 属性更新
// ============================================================================
LazyList::LazyList(ViewProps vp, ScrollViewProps sp, LazyListProps lp) : View(std::move(vp)), sp_(sp), lp_(lp) {
    if (props.background.r == 0 && props.background.g == 0 && props.background.b == 0) {
        props.background = Color::transparent();    // 默认透明背景（镜像 ScrollView/ListLayout）
    }
}

LazyList::~LazyList() {
    // 先解绑全部行的绑定（防 State 悬空），再交回基类销毁 children
    for (auto &c : children) {
        auto *row = static_cast<LazyListRow *>(c.get());
        if (source_ && row->item()) source_->discardItem(row->rowIndex(), row->item());
    }
}

void LazyList::setDataSource(std::unique_ptr<LazyListSource> src) {
    source_ = std::move(src);
    rebuildAll();
}

void LazyList::setSharedDataSource(std::shared_ptr<const LazyListSource> src) {
    source_ = std::move(src);
    rebuildAll();
}

void LazyList::applyScrollProps(const ScrollViewProps &sp) {
    sp_ = sp;
    requestLayout();
}

void LazyList::applyLazyListProps(const LazyListProps &lp) {
    // E1 内容 diff：行高/行宽/估计值/overscan/分割线全部未变时不重建行窗
    // （reconcile 每轮都会带全量 props 过来，无条件 rebuildAll 会清行窗
    // 重出行，可变模式实测 sizes_ 丢失回退估计值跳动）
    bool changed = lp.itemHeight != lp_.itemHeight || lp.itemWidth != lp_.itemWidth ||
                   lp.estimatedItemSize != lp_.estimatedItemSize || lp.overscan != lp_.overscan ||
                   lp.dividerHeight != lp_.dividerHeight || !(lp.dividerColor == lp_.dividerColor);
    lp_ = lp;
    if (!changed) return;
    rebuildAll();    // 行高/分割线/估计值变更影响全局 → 清窗重建
}

// ============================================================================
// 几何辅助
// ============================================================================
float LazyList::extentAt(int i) const {
    if (fixedMode()) return rowExtent();
    if (i >= 0 && i < (int)sizes_.size() && sizes_[i] >= 0) return sizes_[i];
    return lp_.estimatedItemSize;
}

float LazyList::rowPos(int i) const {
    if (fixedMode()) return float(i) * pitch();
    float pos = 0;
    for (int k = 0; k < i; ++k) pos += extentAt(k) + lp_.dividerHeight;
    return pos;
}

int LazyList::findFirstVisible() const {
    const int count = source_->itemCount();
    const float scroll = sp_.direction == ScrollDirection::Vertical ? scrollOffset_.y : scrollOffset_.x;
    if (fixedMode()) {
        const int s = static_cast<int>(scroll / pitch());
        return std::clamp(s, 0, count - 1);
    }
    // 可变模式：线性扫描前缀和（实测/估计混合），v1 接受 O(firstVisibleIndex)
    float pos = 0;
    int i = 0;
    while (i < count && pos + extentAt(i) + lp_.dividerHeight <= scroll) {
        pos += extentAt(i) + lp_.dividerHeight;
        ++i;
    }
    return std::clamp(i, 0, count - 1);
}

// ============================================================================
// updateWindow — 窗口 diff 核心
// ============================================================================
void LazyList::updateWindow() {
    const bool vert = sp_.direction == ScrollDirection::Vertical;
    EdgeInsets pad = lazyListPadding(*this);
    const float avail = vert ? (frame.height - pad.vertical() - headerHeight() - footerHeight()) :
                               (frame.width - pad.horizontal() - headerHeight() - footerHeight());
    const int count = source_ ? source_->itemCount() : 0;

    // 数据源就地增长（JS items.push 未经 reconcile）时补齐实测缓存，
    // 否则下方 sizes_[idx] 越界写（堆腐蚀）；-1 语义 = 未实测走估计值
    if ((int)sizes_.size() < count) sizes_.resize(count, -1.0f);

    // 无数据 / 无可用空间 → 清窗 + 归零
    if (count <= 0 || avail <= 0) {
        for (auto &c : children) discardRow(static_cast<LazyListRow *>(c.get()));
        children.clear();
        windowStart_ = 0;
        (vert ? scrollOffset_.y : scrollOffset_.x) = 0;
        contentSize_ = {0, 0};
        return;
    }

    // 内容总尺寸估算（固定模式 O(1)，可变模式按实测/估计长度累加）——
    // 必须先按夹紧后的偏移选窗口：此前 setPropertyTyped("scrollY","99999")
    // 直接用未夹紧的 99999 调 findFirstVisible → start 落到末行，窗口只建
    // 最后一行；随后 ⑧ 才把偏移夹回合法末端，导致滚动后整列空白（仅末行残留）。
    auto totalExtent = [&]() -> float {
        float total = 0.0f;
        if (fixedMode()) {
            total = static_cast<float>(count) * rowExtent();
        } else {
            for (int i = 0; i < count; ++i) total += extentAt(i);
        }
        if (count > 0) total += static_cast<float>(count - 1) * lp_.dividerHeight;
        return total;
    };
    float preMaxScroll = std::max(0.0f, totalExtent() - avail);
    float &curOffset = vert ? scrollOffset_.y : scrollOffset_.x;
    curOffset = std::clamp(curOffset, 0.0f, preMaxScroll);
    const float scroll = curOffset;

    // ── ① 窗口范围 [start, end) ──
    const int start = findFirstVisible();
    int end = start;
    {
        float pos = rowPos(start);
        float span = avail + lp_.overscan * std::max(rowExtent(), lp_.estimatedItemSize);
        while (end < count && pos < scroll + span) {
            pos += extentAt(end) + lp_.dividerHeight;
            ++end;
        }
        if (end <= start) end = std::min(start + 1, count);    // 至少 1 行
    }

    // ── ② 头部出窗行 discard（children 按 index 升序，前部即小 index）──
    while (windowStart_ < start && !children.empty()) {
        discardRow(static_cast<LazyListRow *>(children.front().get()));
        children.erase(children.begin());
        ++windowStart_;
    }
    // ── ③ 尾部出窗行 discard ──
    while (windowStart_ + (int)children.size() > end && !children.empty()) {
        discardRow(static_cast<LazyListRow *>(children.back().get()));
        children.pop_back();
    }
    // ── ④ 头部补行（向上滚）：addChild 统一追加（自动设置 parent_，
    //    事件冒泡/滚轮路由依赖 parent 链），顺序临时无序，⑥ 按 rowIndex 重排 ──
    for (int i = start; i < windowStart_; ++i) {
        auto row = std::make_unique<LazyListRow>();
        row->setItem(i, source_->buildItem(i));
        addChild(std::move(row));
    }
    // ── ⑤ 尾部补行（向下滚）：续接当前实际覆盖 [start, start+size)，
    //    用 start 而非 windowStart_（头部补行已计入 size，否则向上滚时跳索引成空洞）──
    for (int i = start + (int)children.size(); i < end; ++i) {
        auto row = std::make_unique<LazyListRow>();
        row->setItem(i, source_->buildItem(i));
        addChild(std::move(row));
    }
    windowStart_ = start;

    // ── ⑥ 按 rowIndex 升序重排：头部补行被追加在尾部；
    //    ②③ discard 依赖 children.front()=最小 index，顺序必须升序 ──
    std::stable_sort(children.begin(), children.end(), [](const auto &a, const auto &b) {
        return static_cast<const LazyListRow *>(a.get())->rowIndex()
               < static_cast<const LazyListRow *>(b.get())->rowIndex();
    });

    // ── ⑥ 布局全部在窗行（可变模式实测长度 → sizes_ 缓存）──
    const float contentX = frame.x + pad.left;
    const float contentY = frame.y + pad.top + headerHeight();
    float pos = rowPos(start);
    for (auto &c : children) {
        auto *row = static_cast<LazyListRow *>(c.get());
        const int idx = row->rowIndex();
        float ext = rowExtent();
        if (!fixedMode()) {
            if (vert)
                ext = row->measure(Constraints::loose(Size{avail, Constraints::INF})).height;
            else
                ext = row->measure(Constraints::loose(Size{Constraints::INF, avail})).width;
            sizes_[idx] = ext;    // 实测覆盖估计值（sizes_ 在 setDataSource/rebuildAll 已归 -1）
        }
        if (vert)
            row->layout(Rect{contentX, contentY + pos, avail, ext});
        else
            row->layout(Rect{contentX + pos, contentY, ext, avail});
        pos += ext + lp_.dividerHeight;
    }

    // ── ⑦ 内容总尺寸（scroll clamp；可变模式实测后重算）──
    float total = totalExtent();
    if (vert)
        contentSize_ = Size{avail, headerHeight() + total + footerHeight()};
    else
        contentSize_ = Size{headerHeight() + total + footerHeight(), avail};

    // ── ⑧ 约束滚动不过界 ──
    const float maxScroll = std::max(0.0f, total - avail);
    curOffset = std::clamp(curOffset, 0.0f, maxScroll);
    if (!atScrollEnd()) reachEndArmed_ = true;    // 内容增长/回滚离开末尾 → 重新武装
}

/// @brief 是否已进入末尾阈值（列表不足以滚动时不报"触底"）
bool LazyList::atScrollEnd() const {
    const bool vert = sp_.direction == ScrollDirection::Vertical;
    EdgeInsets pad = lazyListPadding(*this);
    const float vpW = std::max(0.0f, frame.width - pad.horizontal());
    const float vpH = std::max(0.0f, frame.height - pad.vertical());
    const float maxMain = vert ? std::max(0.0f, contentSize_.height - vpH)
                               : std::max(0.0f, contentSize_.width - vpW);
    if (maxMain <= 0.5f) return false;
    const float th = std::max(0.0f, sp_.reachEndThreshold);
    const float cur = vert ? scrollOffset_.y : scrollOffset_.x;
    return cur >= maxMain - th;
}

/**
 * @brief 滚动位置通报（onScroll / onReachEnd）
 *
 * 与 ScrollView 同口径：同位置去重；onReachEnd 进入阈值一次，离开/内容
 * 增长后由 updateWindow 的 clamp 收口重新武装。
 */
void LazyList::notifyScroll() {
    if (!handlers.onScroll && !handlers.onReachEnd) return;
    if (hasNotif_ && scrollOffset_.x == notifX_ && scrollOffset_.y == notifY_) return;
    notifX_ = scrollOffset_.x;
    notifY_ = scrollOffset_.y;
    hasNotif_ = true;

    EdgeInsets pad = lazyListPadding(*this);
    const float vpW = std::max(0.0f, frame.width - pad.horizontal());
    const float vpH = std::max(0.0f, frame.height - pad.vertical());
    ScrollArgs a;
    a.offsetX = scrollOffset_.x;
    a.offsetY = scrollOffset_.y;
    a.contentWidth = contentSize_.width;
    a.contentHeight = contentSize_.height;
    a.viewportWidth = vpW;
    a.viewportHeight = vpH;
    a.atEnd = atScrollEnd();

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

void LazyList::discardRow(LazyListRow *row) {
    // 先解绑（bridge 实现递归 unbind 整棵 item 子树），unique_ptr 随后销毁行+item
    if (source_ && row->item()) source_->discardItem(row->rowIndex(), row->item());
}

void LazyList::rebuildAll() {
    for (auto &c : children) discardRow(static_cast<LazyListRow *>(c.get()));
    children.clear();
    windowStart_ = 0;
    if (source_) sizes_.assign(source_->itemCount(), -1.0f);
    updateWindow();    // 首帧 frame 未定则 updateWindow 早退，onLayout 随后重建
    markAllDirty();
}

// ============================================================================
// 测量 / 布局
// ============================================================================
Size LazyList::onMeasure(Constraints constraints) {
    // 视口固定尺寸（与 ScrollView 一致）：props 指定或填满父容器，不随内容自适应
    const float selfW = props.width.value_or(constraints.maxWidth);
    const float selfH = props.height.value_or(constraints.maxHeight);
    float padBasis = constraints.maxWidth < Constraints::INF ? constraints.maxWidth : props.width.value_or(0.0f);
    EdgeInsets pad = props.padding.resolved(padBasis);
    const float availW = std::max(0.0f, selfW - pad.horizontal());

    if (header_) headerMeasured_ = header_->measure(Constraints::loose(Size{availW, constraints.maxHeight}));
    if (footer_) footerMeasured_ = footer_->measure(Constraints::loose(Size{availW, constraints.maxHeight}));

    Size limited = applySizeLimits(props, {selfW, selfH});
    return constraints.constrain(limited);
}

void LazyList::onLayout() {
    EdgeInsets pad = lazyListPadding(*this);
    const float contentX = frame.x + pad.left;
    const float contentY = frame.y + pad.top;
    const float availW = std::max(0.0f, frame.width - pad.horizontal());
    const float availH = std::max(0.0f, frame.height - pad.vertical());

    // header 固定顶部
    if (header_) { header_->layout(Rect{contentX, contentY, availW, headerMeasured_.height}); }
    // 窗口行布局（含 header 偏移）+ 内容总尺寸 + clamp，全部在 updateWindow 内
    updateWindow();
    // footer 固定底部
    if (footer_) {
        footer_->layout(Rect{contentX, frame.y + frame.height - pad.bottom - footerMeasured_.height, availW,
                             footerMeasured_.height});
    }
}

// ============================================================================
// 绘制 — 镜像 list_layout.cpp:150-228（背景 / header 固定 / 滚动区 clip+translate+剔除 / footer）
// ============================================================================
void LazyList::onDraw(Graphics &g) {
    if (!props.visible) return;

    g.save();
    if (props.opacity < 1.0f) g.setOpacity(props.opacity);

    const bool vert = sp_.direction == ScrollDirection::Vertical;
    EdgeInsets pad = lazyListPadding(*this);
    const float contentX = frame.x + pad.left;
    const float contentY = frame.y + pad.top;
    const float availW = frame.width - pad.horizontal();
    const float availH = frame.height - pad.vertical();

    // ① 背景 + 阴影 + 边框（固定坐标系）
    const Rect drawRect = frame;
    if (props.shadow.has_value()) g.drawShadow(drawRect, props.borderRadius, *props.shadow);
    if (props.background.isVisible()) g.drawRoundedRect(drawRect, props.borderRadius, props.background);
    if (props.borderWidth > 0 && props.borderStyle != BorderStyle::None) {
        g.drawRoundedRectStroke(drawRect, props.borderRadius, props.borderColor, props.borderWidth);
    }

    // ② header（固定，不滚动）
    if (header_) {
        g.save();
        g.clipRoundedRect(Rect{contentX, contentY, availW, header_->frame.height}, 0);
        header_->drawForced(g);
        g.restore();
    }

    // ③ 滚动内容区（裁剪 + 位移 + 可视剔除）
    const float clipX = contentX;
    const float clipY = contentY + headerHeight();
    const float clipW = availW;
    const float clipH = availH - headerHeight() - footerHeight();

    g.save();
    g.clipRoundedRect(Rect{clipX, clipY, clipW, clipH}, 0);
    g.translate(-scrollOffset_.x, -scrollOffset_.y);

    // 可视窗口（裁剪区换算回未滚动的布局坐标系）
    const Rect visRect = {clipX + scrollOffset_.x, clipY + scrollOffset_.y, clipW, clipH};

    for (std::size_t i = 0; i < children.size(); ++i) {
        auto *row = static_cast<LazyListRow *>(children[i].get());
        if (!row->frame.intersects(visRect)) continue;    // 窗口剔除
        row->drawForced(g);                               // 跳过脏判断恒录

        // divider 分割线（行间隔，最后一行不画）
        if (lp_.dividerColor.isVisible() && lp_.dividerHeight > 0 && i + 1 < children.size()) {
            const Rect &rf = row->frame;
            if (vert)
                g.drawRect(Rect{clipX, rf.y + rf.height, clipW, lp_.dividerHeight}, lp_.dividerColor);
            else
                g.drawRect(Rect{rf.x + rf.width, clipY, lp_.dividerHeight, clipH}, lp_.dividerColor);
        }
    }
    g.restore();

    // ④ footer（固定，不滚动）
    if (footer_) {
        g.save();
        g.clipRoundedRect(Rect{contentX, frame.y + frame.height - pad.bottom - footer_->frame.height, availW,
                               footer_->frame.height},
                          0);
        footer_->drawForced(g);
        g.restore();
    }

    g.restore();
}

// ============================================================================
// 命中测试 — 行是 drawnElsewhere 子节点（基类遍历跳过），此处手动命中
// ============================================================================
EventTarget *LazyList::hitTest(Point p) {
    if (!props.visible || !frame.contains(p)) return nullptr;
    if (hitTestNone()) return nullptr;    // pointerEvents:none → 整体放行

    // 固定 header/footer（屏幕坐标）
    if (header_) {
        if (auto *h = header_->hitTest(p)) return h;
    }
    if (footer_) {
        if (auto *f = footer_->hitTest(p)) return f;
    }

    // 行 frame 是内容坐标 → 命中点先转回内容坐标（+scrollOffset）
    const Point content = {p.x + scrollOffset_.x, p.y + scrollOffset_.y};
    for (auto it = children.rbegin(); it != children.rend(); ++it) {    // 逆序：后添加者在上层
        if (auto *h = (*it)->hitTest(content)) return h;
    }
    return hitTestSelfAllowed() ? this : nullptr;    // 空白区（box-none 放行）
}

// ============================================================================
// 滚动入口（EventDispatcher 阶段②调用；返回是否完整消费——到边界由
// 祖先链继续，嵌套滚动到边界的最小修复）
// ============================================================================
bool LazyList::applyScroll(float dx, float dy, ScrollDeltaMode mode) {
    const bool vert = sp_.direction == ScrollDirection::Vertical;
    // 单位归一：Line=行格×30（手感基线）/ Pixel=像素直滚 / Page=视口页
    const float raw = vert ? (dy != 0 ? dy : dx) : (dx != 0 ? dx : dy);
    EdgeInsets pad = lazyListPadding(*this);
    const float extent = std::max(1.0f, vert ? frame.height - pad.vertical() : frame.width - pad.horizontal());
    float factor = -30.0f;
    if (mode == ScrollDeltaMode::Pixel) factor = -1.0f;
    else if (mode == ScrollDeltaMode::Page) factor = -extent;
    const float delta = raw * factor;

    float &cur = vert ? scrollOffset_.y : scrollOffset_.x;
    const float before = cur;
    cur += delta;
    if (cur == before) return false;    // 到边界未动：事件链交祖先继续

    updateWindow();    // 窗口 diff + 行布局 + clamp（步骤⑧收口 scrollOffset_）
    markDirty();
    notifyScroll();
    // 完整消费判定必须在 updateWindow 之后：clamp 在其中收口，位移未被边界
    // 打折才算完整消费。提前判定会读到 clamp 前的值 → 到边界仍返回 true，
    // 嵌套滚动交祖先的语义对 LazyList 失效（对齐 ScrollView/ListLayout 判定口径）
    return std::abs(cur - before) >= std::abs(delta) - 0.5f;
}

// ============================================================================
// dragScrollBy — 拖拽交递入口（内层越界剩余量交给本容器）
// 单轴容器：只消费本轴；clamp 由 updateWindow 统一收口，扣减后返回实际
// 消费量（无位移即 0，交递链继续上探）。
// ============================================================================
Point LazyList::dragScrollBy(float dx, float dy) {
    const bool vert = sp_.direction == ScrollDirection::Vertical;
    const float delta = vert ? dy : dx;
    if (delta == 0.0f) return {0.0f, 0.0f};
    float &cur = vert ? scrollOffset_.y : scrollOffset_.x;
    const float before = cur;
    cur += delta;
    updateWindow();    // 行窗口 diff + clamp 收口
    const float used = cur - before;
    if (used != 0.0f) markDirty();
    if (used != 0.0f) notifyScroll();
    return vert ? Point{0.0f, used} : Point{used, 0.0f};
}

// ============================================================================
// setPropertyTyped — scrollX/scrollY 命令式通路（定位/贴底/动画）
// ============================================================================
bool LazyList::setPropertyTyped(const char *name, const TypedProp &value) {
    if (strcmp(name, "scrollX") == 0 || strcmp(name, "scrollY") == 0) {
        auto v = typedToFloat(value);
        if (!v) return false;
        if (name[6] == 'X') scrollOffset_.x = *v; else scrollOffset_.y = *v;
        updateWindow();
        markDirty();
        notifyScroll();
        return true;
    }
    return View::setPropertyTyped(name, value);
}

// ============================================================================
// refreshItems — 数据数组原地变更后的显式刷新
// ============================================================================
void LazyList::refreshItems() {
    // 不换数据源：按最新 count 重置 sizes_ 并重开窗口（锚定当前偏移，
    // 由 updateWindow clamp）；JS push/splice/clear 后调用即可见增删。
    rebuildAll();
    notifyScroll();
}

// ============================================================================
// scrollToIndex — 滚动到指定数据行（行首对齐，clamp 到滚动范围）
// ============================================================================
void LazyList::scrollToIndex(int index) {
    if (index < 0 || (source_ && index >= source_->itemCount())) return;
    const bool vert = sp_.direction == ScrollDirection::Vertical;
    const float pos = rowPos(index);
    if (vert) scrollOffset_.y = pos; else scrollOffset_.x = pos;
    updateWindow();
    markDirty();
    notifyScroll();
}
