#ifndef KWIK_ELEMENT_LAZY_LIST_H
#define KWIK_ELEMENT_LAZY_LIST_H
// ============================================================================
// lazy_list.cppm — LazyList 虚拟化滚动列表（View 子类 + 虚拟行 LazyListRow）
//
// 与 ListLayout 的区别：
//   - ListLayout 无条件布局全部子项（滚到哪都全建）;
//   - LazyList 只构建"窗口"内的行（窗口 = 视口 + 双向 overscan），
//     滚动时按 index 做窗口 diff：在窗行 item 指针不动、出窗行 discardItem、
//     缺行 buildItem → 大数据集（千/万行）首帧与滚动开销恒为 O(窗口)。
//
// 双模式：
//   - 固定模式：itemHeight(纵)/itemWidth(横) > 0 → 行等长，O(1) 定位，零测量。
//   - 可变模式：未传行高/行宽 → estimatedItemSize 兜底 + sizes_ 实测缓存 + 前缀和，
//     窗口行逐个实测，滚过即收敛（v1 的找首行/前缀和为线性扫描，量级上千可接受）。
//
// 绘制机制（镜像 list_layout.cpp:150-228）：
//   裁剪视口 → translate(-scrollOffset) → 可视窗口剔除 → 行 drawForced。
// 布局坐标不滚动化：行 frame 存内容坐标，滚动只改 translate + 窗口。
// ============================================================================


#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/core/props.h"
#include "kwik/core/props_compare.h"
#include "kwik/render/graphics.h"
#include "kwik/element/view.h"
#include "kwik/element/lazy_list_source.h"
#include "kwik/event/event.h"

#include "kwik/std_umbrella.h"

/**
 * @brief LazyListRow — 单个虚拟行的包装节点
 *
 * 必须是 LazyList 的真子节点（addChild 设置 parent_，事件才能沿行→列表→父链冒泡）。
 * drawnElsewhere_=true（View::drawnElsewhere_ 为 protected，本类可设）让基类
 * View::draw 的子节点循环 / View::onDraw 的 subDirty 收集 / View::hitTest 的子节点
 * 遍历全部跳过本行——行的绘制与命中完全由 LazyList 自己在 clip+translate 内执行，
 * 杜绝"基类循环二次录制出未裁剪鬼影行"。
 */
class LazyListRow : public View {
public:
    LazyListRow() { drawnElsewhere_ = true; }    // 借根：跳过基类 children 遍历

    /// 当前绑定的数据行索引（窗口 diff 用）
    int rowIndex() const { return index_; }
    /// 行内 item（buildItem 产物；无 item 时返回 nullptr）
    View *item() const { return children.empty() ? nullptr : children.front().get(); }
    /// 复用/新行：换 index + item（item 挂为子节点，parent_=row；重测+重脏）
    void setItem(int index, std::unique_ptr<View> item);

protected:
    Size onMeasure(Constraints constraints) override;    // 转调 item->measure（可变模式实测长度）
    void onLayout() override;                           // item 铺满本行 frame
    void onDraw(Graphics &g) override;                  // item->drawForced（跳过脏判断）

private:
    int index_ = -1;
};

/**
 * @brief LazyList — 虚拟化滚动列表（ScrollViewProps 的 direction 复用做主轴方向）
 */
class LazyList : public View {
public:
    explicit LazyList(ViewProps vp, ScrollViewProps sp = {}, LazyListProps lp = {});
    ~LazyList() override;    // 先经 source_->discardItem 解绑所有行，再交给 ~View 销毁

    ElementType type() const override { return ElementType::LazyList; }

    /// 行内容经 drawForced 烘焙进 onDraw 的 clip/translate 域——子树脏必须
    /// 整体重编（与 ScrollView/ListLayout 同语义）。缺此覆写时 View::draw 的
    /// "仅重建子树引用"分支会 clearSubtreeRefs 清掉行内 Text/子视图引用，而
    /// iterateChildren 又跳过 drawnElsewhere 行 → 行背景还在、行内内容永久
    /// 消失（滚动后只剩背景的根因）。
    bool bakesChildrenDraw() const override { return true; }

    /// 重建数据源（items/itemBuilder 变更 → 全量重出窗）
    void setDataSource(std::unique_ptr<LazyListSource> src);
    /// Native Source / 自定义 LazyListSource 共享持有（注册表保活数据）
    void setSharedDataSource(std::shared_ptr<const LazyListSource> src);
    /// 清空数据源（items/source 移除或失效）→ 解绑旧行并清窗
    void clearDataSource() { setDataSource(nullptr); }
    /// header/footer 独立于 children，生命周期遍历须显式覆盖
    void forEachDetachedChild(const std::function<void(View *)> &fn) const override {
        if (header_) fn(header_.get());
        if (footer_) fn(footer_.get());
    }
    const LazyListSource *dataSource() const { return source_.get(); }    // E1 身份 diff 读当前源身份
    void setHeader(std::unique_ptr<View> h) { header_ = std::move(h); }
    void setFooter(std::unique_ptr<View> f) { footer_ = std::move(f); }
    /// 取走 header/footer 所有权（reconcile 先解绑旧根再重建用）
    std::unique_ptr<View> takeHeader() { return std::move(header_); }
    std::unique_ptr<View> takeFooter() { return std::move(footer_); }

    /// 增量更新滚动属性（direction 等，reconcile 用）
    void applyScrollProps(const ScrollViewProps &sp);
    /// 增量更新列表专有属性（行高/估计/overscan/分割线 → 全量重出窗）
    void applyLazyListProps(const LazyListProps &lp);
    /** @brief 主题 token 解析 + 分割线/滚动条颜色哨兵回填 */
    void resolveThemeDefaults() override;
    const ScrollViewProps &lazyScrollProps() const { return sp_; }
    const LazyListProps &lazyListProps() const { return lp_; }

    // ── EventTarget 接口 ──
    bool scrollable() const override { return true; }
    /// 滚轮入口（EventDispatcher 阶段② hitTest→applyScroll，返回是否完整消费）
    bool applyScroll(float dx, float dy, ScrollDeltaMode mode = ScrollDeltaMode::Line) override;
    /// 拖拽交递入口：内层越界剩余量交给本容器（只吃本轴界内可走段）
    Point dragScrollBy(float dx, float dy) override;
    /// 子孙坐标域补偿：本容器滚动时，叶子组件把 global 换算到未滚动 frame 域用
    Point scrollCompensation() const override { return scrollOffset_; }
    /// scrollX/scrollY 命令式通路（定位/贴底/动画；原实现 JS 无法滚动列表）
    bool setPropertyTyped(const char *name, const TypedProp &value) override;
    /// 属性读取：scrollX/scrollY 回显（与 ListLayout/ScrollView 同口径）
    std::string getProperty(const char *name) const override;
    /// 滚动到指定数据行（行首对齐；clamp 到滚动范围）
    void scrollToIndex(int index);
    /// 数据数组原地变更（push/splice/clear）后的显式刷新：按最新 count
    /// 重置尺寸缓存并重开窗口（不换数据源；滚动偏移由 updateWindow clamp）
    void refreshItems();

protected:
    Size onMeasure(Constraints constraints) override;
    void onLayout() override;
    void onDraw(Graphics &g) override;
    EventTarget *hitTest(Point p) override;
    bool onEvent(const DispatchEvent &event) override;

private:
    ScrollViewProps sp_;
    LazyListProps lp_;
    ScrollViewProps lastParsedSp_;
    LazyListProps lastParsedLp_;
    std::shared_ptr<const LazyListSource> source_;    // 数据源（JS 数组/Native/自定义，只读共享）
    std::unique_ptr<View> header_;              // 固定首节点（不在 children，滚动区外）
    std::unique_ptr<View> footer_;              // 固定尾节点
    Size headerMeasured_;                       // header 实测尺寸（onMeasure 缓存）
    Size footerMeasured_;

    Point scrollOffset_;                        // 内容→视口位移（未滚动坐标系，镜像 ListLayout）
    Size contentSize_;                          // 内容总尺寸（估算，scroll clamp 用）
    std::vector<float> sizes_;                  // 可变模式实测长度缓存（-1=未实测→用估计值）
    int windowStart_ = 0;                       // 当前窗口首行索引（children.front() 对应该行）

    // ── 滚动观察面（onScroll/onReachEnd）──
    float notifX_ = 0.0f;                       // 上次通报的偏移（同位置不重复）
    float notifY_ = 0.0f;
    bool hasNotif_ = false;
    bool reachEndArmed_ = true;                 // false = 已在末尾阈值内；离开后重新武装
    void notifyScroll();                        // 位置通报（onScroll 每次变化 / onReachEnd 一次）
    bool atScrollEnd() const;                   // 是否进入末尾阈值（无溢出恒 false）

    // ── 滚动条拖拽 / Pan 内容拖拽状态（对齐 ScrollView 单轴口径）──
    Rect vThumb_, hThumb_;                      // 滑块矩形（全局坐标，onDraw/命中前刷新）
    bool draggingV_ = false;                    // 垂直滑块拖拽中
    bool draggingH_ = false;                    // 水平滑块拖拽中
    float dragGrabX_ = 0.0f;                    // 抓取点相对滑块左/顶边偏移
    float dragGrabY_ = 0.0f;
    bool contentDragging_ = false;              // 内容 Pan 拖拽中
    Point dragLastPan_{};                       // 上次 PanMove 累计位移（差分求本帧位移）

    // ── 模式/几何 ──
    bool fixedMode() const {
        return sp_.direction == ScrollDirection::Horizontal ? lp_.itemWidth > 0 : lp_.itemHeight > 0;
    }
    float rowExtent() const {
        return sp_.direction == ScrollDirection::Horizontal ? lp_.itemWidth : lp_.itemHeight;
    }
    float pitch() const { return rowExtent() + lp_.dividerHeight; }    // 固定模式行节距
    float headerHeight() const { return header_ ? headerMeasured_.height : 0; }
    float footerHeight() const { return footer_ ? footerMeasured_.height : 0; }
    float headerWidth() const { return header_ ? headerMeasured_.width : 0; }
    float footerWidth() const { return footer_ ? footerMeasured_.width : 0; }
    /// @brief 视口矩形（frame 内减 padding 与主轴滚动条条带；垂直扣右条、水平扣底条）
    Rect viewportRect() const;
    /// @brief 行滚动区域（viewport 再扣首尾栏：垂直扣上下 header/footer，水平扣左右）
    Rect rowsViewport() const;
    /// @brief 主轴内容总长（含首尾栏；与 contentSize_ 主轴一致）
    float mainContentExtent() const;
    /// @brief 主轴最大滚动偏移（内容总长 − 视口主轴长；非负）
    float maxScrollMain() const;
    /// @brief 滚动条轨道/滑块（与 ScrollView 同比例口径；只绘制主轴一条）
    bool hasVBar() const { return sp_.showScrollbar && sp_.direction != ScrollDirection::Horizontal; }
    bool hasHBar() const { return sp_.showScrollbar && sp_.direction == ScrollDirection::Horizontal; }
    Rect vTrack() const;
    Rect hTrack() const;
    void updateThumbs();
    /// 第 i 行长度：固定=rowExtent；可变=实测或估计兜底
    float extentAt(int i) const;
    /// 第 i 行内容起始位置（固定 O(1)；可变线性前缀和，含分割线）
    float rowPos(int i) const;
    /// 首可见行：固定 O(1)；可变线性扫描
    int findFirstVisible() const;

    // ── 窗口管理 ──
    void updateWindow();            // 窗口 diff（build/discard + 布局 + clamp）
    void discardRow(LazyListRow *row);   // source_->discardItem + 交回销毁
    void rebuildAll();              // 清窗 + sizes_ 重置 + 重出窗（数据/尺寸变更用）
};
#endif // KWIK_ELEMENT_LAZY_LIST_H
