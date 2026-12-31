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
// 几何辅助（统一垂直/水平轴口径：主轴 = 滚动方向，交叉轴 = 另一轴）
// ============================================================================
Rect LazyList::viewportRect() const {
    const bool vert = sp_.direction == ScrollDirection::Vertical;
    EdgeInsets pad = lazyListPadding(*this);
    // 滚动条条带常驻保留（showScrollbar 联动；与 ScrollView 视口口径一致）
    float barW = hasVBar() ? sp_.scrollbarThickness : 0.0f;
    float barH = hasHBar() ? sp_.scrollbarThickness : 0.0f;
    return {frame.x + pad.left, frame.y + pad.top, std::max(0.0f, frame.width - pad.horizontal() - barW),
            std::max(0.0f, frame.height - pad.vertical() - barH)};
}

Rect LazyList::rowsViewport() const {
    const bool vert = sp_.direction == ScrollDirection::Vertical;
    Rect vp = viewportRect();
    if (vert) {
        return {vp.x, vp.y + headerHeight(), vp.width,
                std::max(0.0f, vp.height - headerHeight() - footerHeight())};
    }
    return {vp.x + headerWidth(), vp.y, std::max(0.0f, vp.width - headerWidth() - footerWidth()), vp.height};
}

float LazyList::mainContentExtent() const {
    return sp_.direction == ScrollDirection::Vertical ? contentSize_.height : contentSize_.width;
}

float LazyList::maxScrollMain() const {
    const bool vert = sp_.direction == ScrollDirection::Vertical;
    Rect vp = viewportRect();
    const float viewMain = vert ? vp.height : vp.width;
    return std::max(0.0f, mainContentExtent() - viewMain);
}

Rect LazyList::vTrack() const {
    EdgeInsets pad = lazyListPadding(*this);
    Rect rows = rowsViewport();
    return {frame.right() - pad.right - sp_.scrollbarThickness, rows.y, sp_.scrollbarThickness, rows.height};
}

Rect LazyList::hTrack() const {
    EdgeInsets pad = lazyListPadding(*this);
    Rect rows = rowsViewport();
    return {rows.x, frame.bottom() - pad.bottom - sp_.scrollbarThickness, rows.width, sp_.scrollbarThickness};
}

void LazyList::updateThumbs() {
    const bool vert = sp_.direction == ScrollDirection::Vertical;
    Rect rows = rowsViewport();
    const float thickness = sp_.scrollbarThickness;
    const float kMinLen = 24.0f;

    if (hasVBar()) {
        const float totalMain = std::max(0.0f, contentSize_.height - headerHeight() - footerHeight());
        if (totalMain > rows.height + 0.5f) {
            const float trackLen = rows.height;
            const float thumbLen = std::min(trackLen, std::max(kMinLen, trackLen * trackLen / totalMain));
            const float maxTravel = std::max(0.0f, trackLen - thumbLen);
            const float maxScroll = std::max(0.0f, totalMain - trackLen);
            const float ratio = maxScroll > 0.0f ? std::clamp(scrollOffset_.y / maxScroll, 0.0f, 1.0f) : 0.0f;
            vThumb_ = {vTrack().x, rows.y + ratio * maxTravel, thickness, thumbLen};
        } else {
            vThumb_ = {};
        }
    } else {
        vThumb_ = {};
    }

    if (hasHBar()) {
        const float totalMain = std::max(0.0f, contentSize_.width - headerWidth() - footerWidth());
        if (totalMain > rows.width + 0.5f) {
            const float trackLen = rows.width;
            const float thumbLen = std::min(trackLen, std::max(kMinLen, trackLen * trackLen / totalMain));
            const float maxTravel = std::max(0.0f, trackLen - thumbLen);
            const float maxScroll = std::max(0.0f, totalMain - trackLen);
            const float ratio = maxScroll > 0.0f ? std::clamp(scrollOffset_.x / maxScroll, 0.0f, 1.0f) : 0.0f;
            hThumb_ = {rows.x + ratio * maxTravel, hTrack().y, thumbLen, thickness};
        } else {
            hThumb_ = {};
        }
    } else {
        hThumb_ = {};
    }
    (void)vert;    // 方向已在 hasVBar/hasHBar 分支中体现（保留命名便于阅读）
}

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
LazyList::LazyList(ViewProps vp, ScrollViewProps sp, LazyListProps lp)
    : View(std::move(vp)), sp_(sp), lp_(lp), lastParsedSp_(sp_), lastParsedLp_(lp_) {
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
    // 换源/清源前先用旧 source 解绑并销毁在窗行：若先替换 source_，旧行
    // discardItem 会打到新 source（item/index 对不上）导致绑定漏解
    for (auto &c : children) discardRow(static_cast<LazyListRow *>(c.get()));
    children.clear();
    windowStart_ = 0;
    source_ = std::move(src);
    rebuildAll();
}

void LazyList::setSharedDataSource(std::shared_ptr<const LazyListSource> src) {
    for (auto &c : children) discardRow(static_cast<LazyListRow *>(c.get()));
    children.clear();
    windowStart_ = 0;
    source_ = std::move(src);
    rebuildAll();
}

void LazyList::applyScrollProps(const ScrollViewProps &sp) {
    // 按解析原件比对：同值仅还原解析哨兵供随后 resolveThemeDefaults 重放
    if (structPropsEqual(sp, lastParsedSp_)) {
        sp_ = lastParsedSp_;
        return;
    }
    lastParsedSp_ = sp;
    sp_ = sp;
    requestLayout();
}

void LazyList::applyLazyListProps(const LazyListProps &lp) {
    // E1 内容 diff：行高/行宽/估计值/overscan/dividerHeight 未变时不重建行窗
    // （reconcile 每轮都会带全量 props 过来，无条件 rebuildAll 会清行窗
    // 重出行，可变模式实测 sizes_ 丢失回退估计值跳动）；颜色变化只重绘。
    const bool geometryChanged = lp.itemHeight != lp_.itemHeight || lp.itemWidth != lp_.itemWidth ||
                                 lp.estimatedItemSize != lp_.estimatedItemSize || lp.overscan != lp_.overscan ||
                                 lp.dividerHeight != lp_.dividerHeight;
    const bool sameParsed = structPropsEqual(lp, lastParsedLp_);
    lastParsedLp_ = lp;
    lp_ = lp;    // 解析哨兵，随后 resolveThemeDefaults 重填主题色
    if (geometryChanged) {
        rebuildAll();    // 行高/分割线/估计值变更影响全局 → 清窗重建
        return;
    }
    if (!sameParsed) markAllDirty();
}

void LazyList::resolveThemeDefaults() {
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
            bar.a = 190;
            sp_.scrollbarColor = bar;
        }
    c("scrollbarTrackColor", sp_.scrollbarTrackColor);
    if (!c("dividerColor", lp_.dividerColor))
        if (lp_.dividerColor.isTransparent()) lp_.dividerColor = t.colors.divider;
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
    // 统一轴口径：viewport 扣 padding + 滚动条条带；rows 再扣首尾栏（沿主轴）
    Rect vp = viewportRect();
    const float viewMain = std::max(0.0f, vert ? vp.height : vp.width);
    const float viewCross = std::max(0.0f, vert ? vp.width : vp.height);
    const float hdrMain = vert ? headerHeight() : headerWidth();
    const float ftrMain = vert ? footerHeight() : footerWidth();
    const float avail = std::max(0.0f, viewMain - hdrMain - ftrMain);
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
        auto *rowPtr = row.get();
        addChild(std::move(row));
        // itemBuilder 运行期动态创建的子树：挂树后补主题默认值/ token 解析
        // （否则 Text 等组件保留透明哨兵色，行内容不可见）
        rowPtr->resolveThemeDefaultsTree();
    }
    // ── ⑤ 尾部补行（向下滚）：续接当前实际覆盖 [start, start+size)，
    //    用 start 而非 windowStart_（头部补行已计入 size，否则向上滚时跳索引成空洞）──
    for (int i = start + (int)children.size(); i < end; ++i) {
        auto row = std::make_unique<LazyListRow>();
        row->setItem(i, source_->buildItem(i));
        auto *rowPtr = row.get();
        addChild(std::move(row));
        rowPtr->resolveThemeDefaultsTree();
    }
    windowStart_ = start;

    // ── ⑥ 按 rowIndex 升序重排：头部补行被追加在尾部；
    //    ②③ discard 依赖 children.front()=最小 index，顺序必须升序 ──
    std::stable_sort(children.begin(), children.end(), [](const auto &a, const auto &b) {
        return static_cast<const LazyListRow *>(a.get())->rowIndex()
               < static_cast<const LazyListRow *>(b.get())->rowIndex();
    });

    // ── ⑥ 布局全部在窗行（可变模式实测长度 → sizes_ 缓存）──
    // 垂直：行宽 = 交叉轴视口宽、行首 y = 视口顶 + header 高；水平：行高 = 交叉轴视口高、行首 x = 视口左 + header 宽
    const float contentX = vp.x + (vert ? 0.0f : hdrMain);
    const float contentY = vp.y + (vert ? hdrMain : 0.0f);
    float pos = rowPos(start);
    for (auto &c : children) {
        auto *row = static_cast<LazyListRow *>(c.get());
        const int idx = row->rowIndex();
        float ext = rowExtent();
        if (!fixedMode()) {
            if (vert)
                ext = row->measure(Constraints::loose(Size{viewCross, Constraints::INF})).height;
            else
                ext = row->measure(Constraints::loose(Size{Constraints::INF, viewCross})).width;
            sizes_[idx] = ext;    // 实测覆盖估计值（sizes_ 在 setDataSource/rebuildAll 已归 -1）
        }
        if (vert)
            row->layout(Rect{contentX, contentY + pos, viewCross, ext});
        else
            row->layout(Rect{contentX + pos, contentY, ext, viewCross});
        pos += ext + lp_.dividerHeight;
    }

    // ── ⑦ 内容总尺寸（scroll clamp；可变模式实测后重算）──
    // 主轴包含首尾栏，交叉轴取视口交叉尺寸（水平不再误用 header/footer 高度）
    float total = totalExtent();
    if (vert)
        contentSize_ = Size{viewCross, headerHeight() + total + footerHeight()};
    else
        contentSize_ = Size{headerWidth() + total + footerWidth(), viewCross};

    // ── ⑧ 约束滚动不过界 ──
    const float maxScroll = std::max(0.0f, total - avail);
    curOffset = std::clamp(curOffset, 0.0f, maxScroll);
    if (!atScrollEnd()) reachEndArmed_ = true;    // 内容增长/回滚离开末尾 → 重新武装
}

/// @brief 是否已进入末尾阈值（列表不足以滚动时不报"触底"）
bool LazyList::atScrollEnd() const {
    const bool vert = sp_.direction == ScrollDirection::Vertical;
    // 视口与内容同含首尾栏（viewportRect 已扣 padding 与滚动条条带）
    const Rect vp = viewportRect();
    const float maxMain = vert ? std::max(0.0f, contentSize_.height - vp.height)
                               : std::max(0.0f, contentSize_.width - vp.width);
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

    const Rect vp = viewportRect();
    ScrollArgs a;
    a.offsetX = scrollOffset_.x;
    a.offsetY = scrollOffset_.y;
    a.contentWidth = contentSize_.width;
    a.contentHeight = contentSize_.height;
    a.viewportWidth = vp.width;
    a.viewportHeight = vp.height;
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
    // 视口固定尺寸（与 ScrollView 一致）：显式 px / widthPct-heightPct（基准父 content）/
    // 缺省填满父约束；min/max 宽高由 resolveEffectiveSize 统一钳制
    auto [selfW, selfH] = View::resolveEffectiveSize(props, constraints);
    float padBasis = constraints.maxWidth < Constraints::INF ? constraints.maxWidth : props.width.value_or(0.0f);
    EdgeInsets pad = props.padding.resolved(padBasis);
    const bool vert = sp_.direction == ScrollDirection::Vertical;
    const float innerW = std::max(0.0f, selfW - pad.horizontal());
    const float innerH = std::max(0.0f, selfH - pad.vertical());
    // 视口扣滚动条条带（垂直扣右侧宽、水平扣底部高）
    const float barW = hasVBar() ? sp_.scrollbarThickness : 0.0f;
    const float barH = hasHBar() ? sp_.scrollbarThickness : 0.0f;
    const float viewW = std::max(0.0f, innerW - barW);
    const float viewH = std::max(0.0f, innerH - barH);

    // header/footer：垂直占满内容宽（高自测），水平占满内容高（宽自测）
    if (header_) {
        if (vert)
            headerMeasured_ = header_->measure(Constraints::loose(Size{viewW, constraints.maxHeight}));
        else
            headerMeasured_ = header_->measure(Constraints::loose(Size{constraints.maxWidth, viewH}));
    }
    if (footer_) {
        if (vert)
            footerMeasured_ = footer_->measure(Constraints::loose(Size{viewW, constraints.maxHeight}));
        else
            footerMeasured_ = footer_->measure(Constraints::loose(Size{constraints.maxWidth, viewH}));
    }

    return constraints.constrain({selfW, selfH});
}

void LazyList::onLayout() {
    // 统一轴口径：视口 = frame 扣 padding 与滚动条条带；header/footer 沿主轴固定
    const bool vert = sp_.direction == ScrollDirection::Vertical;
    Rect vp = viewportRect();

    if (header_) {
        if (vert)
            header_->layout(Rect{vp.x, vp.y, vp.width, headerMeasured_.height});
        else
            header_->layout(Rect{vp.x, vp.y, headerMeasured_.width, vp.height});
    }
    // 窗口行布局（含 header 偏移）+ 内容总尺寸 + clamp，全部在 updateWindow 内
    updateWindow();
    if (footer_) {
        if (vert)
            footer_->layout(Rect{vp.x, vp.y + vp.height - footerMeasured_.height, vp.width, footerMeasured_.height});
        else
            footer_->layout(Rect{vp.x + vp.width - footerMeasured_.width, vp.y, footerMeasured_.width, vp.height});
    }
}

// ============================================================================
// 绘制 — 镜像 list_layout.cpp:150-228（背景 / header 固定 / 滚动区 clip+translate+剔除 / footer）
// ============================================================================
void LazyList::onDraw(Graphics &g) {
    if (!props.visible) return;

    g.save();    // transform/opacity 由 View::encodeList 统一应用

    const bool vert = sp_.direction == ScrollDirection::Vertical;
    EdgeInsets pad = lazyListPadding(*this);
    Rect vp = viewportRect();
    Rect rows = rowsViewport();

    // ① 背景 + 阴影 + 边框（固定坐标系）
    const Rect drawRect = frame;
    if (props.shadow.has_value()) g.drawShadow(drawRect, props.borderRadius, *props.shadow);
    if (props.background.isVisible()) g.drawRoundedRect(drawRect, props.borderRadius, props.background);
    if (props.borderWidth > 0 && props.borderStyle != BorderStyle::None) {
        g.drawRoundedRectStroke(drawRect, props.borderRadius, props.borderColor, props.borderWidth);
    }

    // ② header（固定，不滚动；垂直顶部通宽 / 水平左侧通高）
    if (header_) {
        Rect hdrRect = vert ? Rect{vp.x, vp.y, vp.width, header_->frame.height}
                            : Rect{vp.x, vp.y, header_->frame.width, vp.height};
        g.save();
        g.clipRoundedRect(hdrRect, 0);
        header_->drawForced(g);
        g.restore();
    }

    // ③ 滚动内容区（rows 裁剪 + 位移 + 可视剔除；rows 已扣 padding/滚动条/首尾栏）
    const float clipX = rows.x;
    const float clipY = rows.y;
    const float clipW = rows.width;
    const float clipH = rows.height;

    g.save();
    g.clipRoundedRect(rows, 0);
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

    // ④ footer（固定，不滚动；垂直底部通宽 / 水平右侧通高）
    if (footer_) {
        Rect ftrRect = vert ? Rect{vp.x, vp.y + vp.height - footer_->frame.height, vp.width, footer_->frame.height}
                            : Rect{vp.x + vp.width - footer_->frame.width, vp.y, footer_->frame.width, vp.height};
        g.save();
        g.clipRoundedRect(ftrRect, 0);
        footer_->drawForced(g);
        g.restore();
    }

    // ⑤ 滚动条（仅内容溢出时绘制；主轴一条，与 ScrollView 比例/拖拽口径一致）
    updateThumbs();
    if (sp_.showScrollbar) {
        Color thumbColor = (draggingV_ || draggingH_) ? interactionTone(sp_.scrollbarColor, 0.78f)
                                                      : sp_.scrollbarColor;
        if (hasVBar() && !vThumb_.isEmpty()) {
            if (sp_.scrollbarTrackColor.isVisible()) g.drawRect(vTrack(), sp_.scrollbarTrackColor);
            g.drawRoundedRect(vThumb_, sp_.scrollbarThickness * 0.5f, thumbColor);
        }
        if (hasHBar() && !hThumb_.isEmpty()) {
            if (sp_.scrollbarTrackColor.isVisible()) g.drawRect(hTrack(), sp_.scrollbarTrackColor);
            g.drawRoundedRect(hThumb_, sp_.scrollbarThickness * 0.5f, thumbColor);
        }
    }

    g.restore();
}

// ============================================================================
// 命中测试 — 行是 drawnElsewhere 子节点（基类遍历跳过），此处手动命中
// ============================================================================
EventTarget *LazyList::hitTest(Point p) {
    if (!props.visible || !frame.contains(p)) return nullptr;
    if (hitTestNone()) return nullptr;    // pointerEvents:none → 整体放行

    const bool vert = sp_.direction == ScrollDirection::Vertical;
    Rect vp = viewportRect();
    Rect rows = rowsViewport();

    // 固定 header/footer（屏幕坐标，裁剪在各自栏带内）
    if (header_) {
        Rect hdrRect = vert ? Rect{vp.x, vp.y, vp.width, headerHeight()}
                            : Rect{vp.x, vp.y, headerWidth(), vp.height};
        if (hdrRect.contains(p)) {
            if (auto *h = header_->hitTest(p)) return h;
        }
    }
    if (footer_) {
        Rect ftrRect = vert ? Rect{vp.x, vp.y + vp.height - footerHeight(), vp.width, footerHeight()}
                            : Rect{vp.x + vp.width - footerWidth(), vp.y, footerWidth(), vp.height};
        if (ftrRect.contains(p)) {
            if (auto *f = footer_->hitTest(p)) return f;
        }
    }

    // 行只在 rows 裁剪区内命中（与 onDraw 同域）；行 frame 是未滚动内容坐标 → +scrollOffset
    if (rows.contains(p)) {
        const Point content = {p.x + scrollOffset_.x, p.y + scrollOffset_.y};
        for (auto it = children.rbegin(); it != children.rend(); ++it) {    // 逆序：后添加者在上层
            if (auto *h = (*it)->hitTest(content)) return h;
        }
    }
    return hitTestSelfAllowed() ? this : nullptr;    // 空白区/滚动条带（box-none 放行）
}

// ============================================================================
// onEvent — 滚动条拖拽（PointerDown/PanMove/PanEnd）+ 内容 Pan 触摸拖拽
// 单轴简化版（对齐 ScrollView 交互语义：滑块 1:1、轨道跳转、越界夹紧）
// ============================================================================
bool LazyList::onEvent(const DispatchEvent &event) {
    updateInteractionState(event);
    const bool vert = sp_.direction == ScrollDirection::Vertical;

    // 主轴偏移写回统一入口（clamp + updateWindow + markDirty + notify）
    auto setMainOffset = [&](float value) {
        float &cur = vert ? scrollOffset_.y : scrollOffset_.x;
        const float before = cur;
        cur = value;
        updateWindow();    // 窗口 diff + 行布局 + clamp 收口
        if (cur != before) {
            markDirty();
            notifyScroll();
        }
    };

    switch (event.type) {
    case DispatchEvent::Type::PointerDown: {
        if (!sp_.showScrollbar) return View::onEvent(event);
        const Point p{event.globalX, event.globalY};
        updateThumbs();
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
        // 命中轨道空白 → 滑块居中跳到指针处并进入拖拽
        if (hasVBar() && vTrack().contains(p) && !vThumb_.contains(p)) {
            Rect tr = vTrack();
            const float maxScroll = maxScrollMain();
            const float maxTravel = std::max(0.0f, tr.height - vThumb_.height);
            const float ratio = maxTravel > 0.0f
                                    ? std::clamp((p.y - tr.y - vThumb_.height * 0.5f) / maxTravel, 0.0f, 1.0f)
                                    : 0.0f;
            setMainOffset(ratio * maxScroll);
            draggingV_ = true;
            dragGrabY_ = vThumb_.height * 0.5f;
            markDirty();
            return true;
        }
        if (hasHBar() && hTrack().contains(p) && !hThumb_.contains(p)) {
            Rect tr = hTrack();
            const float maxScroll = maxScrollMain();
            const float maxTravel = std::max(0.0f, tr.width - hThumb_.width);
            const float ratio = maxTravel > 0.0f
                                    ? std::clamp((p.x - tr.x - hThumb_.width * 0.5f) / maxTravel, 0.0f, 1.0f)
                                    : 0.0f;
            setMainOffset(ratio * maxScroll);
            draggingH_ = true;
            dragGrabX_ = hThumb_.width * 0.5f;
            markDirty();
            return true;
        }
        return View::onEvent(event);
    }

    case DispatchEvent::Type::PanBegin: {
        if (draggingV_ || draggingH_) return true;    // 滚动条拖拽在途不重置
        if (maxScrollMain() <= 0.5f) return View::onEvent(event);    // 无溢出 → 交外层
        contentDragging_ = true;
        dragLastPan_ = {event.panDx, event.panDy};
        return true;
    }

    case DispatchEvent::Type::PanMove: {
        if (draggingV_ || draggingH_) {
            Rect tr = vert ? vTrack() : hTrack();
            const float maxScroll = maxScrollMain();
            if (draggingV_) {
                const float maxTravel = std::max(0.0f, tr.height - vThumb_.height);
                if (maxTravel > 0.0f) {
                    const float ratio = std::clamp((event.globalY - dragGrabY_ - tr.y) / maxTravel, 0.0f, 1.0f);
                    setMainOffset(ratio * maxScroll);
                }
            } else {
                const float maxTravel = std::max(0.0f, tr.width - hThumb_.width);
                if (maxTravel > 0.0f) {
                    const float ratio = std::clamp((event.globalX - dragGrabX_ - tr.x) / maxTravel, 0.0f, 1.0f);
                    setMainOffset(ratio * maxScroll);
                }
            }
            markDirty();
            return true;
        }
        if (contentDragging_) {
            const float dx = event.panDx - dragLastPan_.x;    // 本帧指针位移（右/下为正）
            const float dy = event.panDy - dragLastPan_.y;
            dragLastPan_ = {event.panDx, event.panDy};
            // 指针右/下移 → 内容左/上滚（偏移增大）；dragScrollBy 内含 clamp/更新/通报
            if (vert)
                dragScrollBy(0.0f, -dy);
            else
                dragScrollBy(-dx, 0.0f);
            return true;
        }
        return View::onEvent(event);
    }

    case DispatchEvent::Type::PointerUp:
    case DispatchEvent::Type::PointerCancel:
    case DispatchEvent::Type::PanEnd: {
        if (draggingV_ || draggingH_) {
            draggingV_ = draggingH_ = false;
            markAllDirty();    // 释放帧整片重录（滑块恢复常态色）
            return true;
        }
        if (contentDragging_) {
            contentDragging_ = false;
            markDirty();
            return true;
        }
        return View::onEvent(event);
    }

    default: return View::onEvent(event);
    }
}

// ============================================================================
// 滚动入口（EventDispatcher 阶段②调用；返回是否完整消费——到边界由
// 祖先链继续，嵌套滚动到边界的最小修复）
// ============================================================================
bool LazyList::applyScroll(float dx, float dy, ScrollDeltaMode mode) {
    if (!isEnabled()) return false;    // disabled 容器不响应滚轮
    const bool vert = sp_.direction == ScrollDirection::Vertical;
    // 单位归一：Line=行格×30（手感基线）/ Pixel=像素直滚 / Page=视口页
    const float raw = vert ? (dy != 0 ? dy : dx) : (dx != 0 ? dx : dy);
    // 滚轮打断进行中的拖拽态
    contentDragging_ = false;
    // Page 页步长 = 行滚动区主轴长（扣 padding/滚动条/首尾栏）
    Rect rows = rowsViewport();
    const float extent = std::max(1.0f, vert ? rows.height : rows.width);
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
std::string LazyList::getProperty(const char *name) const {
    if (strcmp(name, "scrollX") == 0) return std::to_string(scrollOffset_.x);
    if (strcmp(name, "scrollY") == 0) return std::to_string(scrollOffset_.y);
    return View::getProperty(name);
}

bool LazyList::setPropertyTyped(const char *name, const TypedProp &value) {
    if (strcmp(name, "scrollX") == 0 || strcmp(name, "scrollY") == 0) {
        auto v = typedToFloat(value);
        if (!v) return false;
        contentDragging_ = false;    // 命令式滚动收口进行中的拖拽态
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
