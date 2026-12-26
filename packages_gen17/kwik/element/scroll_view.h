#ifndef KWIK_ELEMENT_SCROLL_VIEW_H
#define KWIK_ELEMENT_SCROLL_VIEW_H

#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/core/props.h"
#include "kwik/core/props_compare.h"
#include "kwik/render/graphics.h"
#include "kwik/element/view.h"
#include "kwik/element/scroll_physics.h"
#include "kwik/event/event.h"

#include "kwik/std_umbrella.h"

/**
 * @brief ScrollView — 通用滚动视口（CSS overflow:auto 等价物）
 *
 * 与 ListLayout 的区别：
 *   - ListLayout 干预子节点布局（沿单轴堆叠）；
 *   - ScrollView 不干预布局：普通子节点在内容原点处按 props.x/y 自由摆放，
 *     position:"absolute" 走共享 out-of-flow 定位器（inset 相对内容区）；
 *     内容总尺寸按所有子节点实际 frame 包围盒并集计算，超出视口部分可滚动。
 *
 * 滚动机制：
 *   - 滚轮：不消费 onEvent(Scroll)，走 EventDispatcher 阶段②
 *     hitTest → applyScroll + 父链 scrollable() 单次应用（避免 List 双应用问题）。
 *   - 滚动条：比例滑块 + 拖拽（PointerDown/PanMove/PanEnd）+ 点轨道跳转。
 *   - 拖拽平移：内容区 Pan 手势（子级未消费时冒泡接管）——指针拖动内容
 *     直接滚动，越界橡皮筋阻尼；释放带惯性 fling / 越界回弹（ScrollPhysics，
 *     F4 滚动物理）。自带拖拽的子级（Slider/Text 拖选等）消费 Pan 即止，
 *     不受影响。
 *
 * 绘制机制（镜像 list_layout.cpp:188-215）：
 *   裁剪视口 → translate(-scrollOffset) → 可视窗口剔除 → drawForced。
 */
class ScrollView : public View {
public:
    ScrollView() = default;

    /**
     * @brief 构造滚动视口
     * @param vp 通用 View 属性
     * @param sp 滚动视口专有属性
     */
    explicit ScrollView(ViewProps vp, ScrollViewProps sp = {}) : View(std::move(vp)), sp_(std::move(sp)),
                                                               lastParsedSp_(sp_) {
        if (props.background.r == 0 && props.background.g == 0 && props.background.b == 0) {
            props.background = Color::transparent();    // 默认透明背景（镜像 ListLayout）
        }
    }

    ElementType type() const override { return ElementType::ScrollView; }

    /// 子级经 drawForced 烘焙进 onDraw 的 clip/translate 域——子树脏须整体重编（见 View::draw）
    bool bakesChildrenDraw() const override { return true; }

    /// @brief 当前滚动专有属性（reconcile 用）
    const ScrollViewProps &scrollProps() const { return sp_; }

    /// @brief 增量更新滚动属性（reconcile 原地覆盖，触发重测+重排）
    /// P1a：与现值逐字段相等则零动作（滚动容器数量多且属性低频变，此前
    /// 无条件 markAllDirty+markAllMeasureDirty 把精准标脏打回全量）
    void applyScrollProps(const ScrollViewProps &sp) {
        // 按解析原件比对（sp_ 含主题回填色）：同值仅还原解析哨兵供随后
        // resolveThemeDefaults 重放主题色，不触发无谓的全树脏/重排
        if (structPropsEqual(sp, lastParsedSp_)) {
            sp_ = lastParsedSp_;
            return;
        }
        lastParsedSp_ = sp;
        sp_ = sp;
        markAllDirty();
        markAllMeasureDirty();
        requestLayout();
    }

    /** @brief 主题 token 解析 + 滚动条颜色哨兵回填 */
    void resolveThemeDefaults() override;

    // ── EventTarget 接口 ──
    bool scrollable() const override { return true; }

    /// @brief 滚轮/触摸滚动入口（返回是否完整消费——到边界由祖先链继续）
    /// mode: Pixel=逻辑像素直滚 / Line=行格×scrollStep / Page=视口页
    bool applyScroll(float dx, float dy, ScrollDeltaMode mode = ScrollDeltaMode::Line) override;

    /// @brief 拖拽交递入口：内层越界剩余量交给本容器（只吃界内可走段）
    Point dragScrollBy(float dx, float dy) override;

    /// @brief 交递惯性入口：内层松手速度交给本容器启动 fling（按可滚轴）
    bool flingScrollBy(float vx, float vy) override;

    /// @brief 后代手势接管：停止本容器 fling/回弹（避免与拖拽互写偏移）
    void stopScrollAnimation() override {
        physX_.stop();
        physY_.stop();
    }

    /** @brief 滚动到矩形可见（ensureVisible）——横向/纵向按需最小位移
     *
     *  rect 为子节点未滚动坐标系（frame 系）；查找揭示/表单聚焦定位用。
     *  位移后由 setScroll 统一 clamp 到内容边界；物理动画（fling/回弹）
     *  被打断，定位结果确定。
     */
    void ensureVisible(Rect rect);

    /**
     * @brief 拖选边缘自动滚动 — 单步滚动（TextView 侧自续定时器逐帧调用）
     *
     * 拖选（TextView 拖选扩展）指针压到视口上下边缘带内时继续滚动，让选区
     * 能扩展到视口外内容。速度按带深线性比例（越靠边越快），到内容边界
     * （clamp 后无位移）或指针出带时返回 false，调用方据此停止驱动。
     *
     * @param global 指针位置（事件域坐标，与 onEvent 的 globalX/Y 同域——
     *               祖先 scrollCompensation 由调用方在 hitByteForPoint_ 内
     *               消费；本函数与 hitTest 同口径直接比 frame/viewport）
     * @param dtMs   步进时长 ms；传 0 = 仅探测（不滚动，返回"在带内且仍有
     *               滚动空间"，供调用方决定启停定时器）
     * @return 在边缘带内且（本步有实际位移 | 探测模式仍有滚动空间）
     *
     * 由 TextView 驱动而非 ScrollView 自持的原因：PointerUp 不冒泡，
     * ScrollView 看不到拖选何时结束，自持速度滚动会成孤儿。
     */
    bool dragAutoScroll(const Point &global, float dtMs);

    /// @brief 子孙坐标域补偿：本容器滚动时，叶子组件把 global 换算到未滚动 frame 域用
    Point scrollCompensation() const override { return scrollOffset_; }

    /// @brief 内容视口（frame 内减 padding、减滚动条占位）——公开给后代组件
    /// 做可见带剔除（TextView::onDraw 按视口逐行裁剪，防大内容全量进清单）
    Rect viewport() const;

    // ── 属性读写（getProp/setProp 支持 scrollX/scrollY/direction）──
    std::string getProperty(const char *name) const override;
    bool setPropertyTyped(const char *name, const TypedProp &value) override;

protected:
    Size onMeasure(Constraints constraints) override;
    void onLayout() override;
    void onDraw(Graphics &g) override;
    EventTarget *hitTest(Point p) override;
    bool onEvent(const DispatchEvent &event) override;

private:
    ScrollViewProps sp_;
    ScrollViewProps lastParsedSp_;    // 上轮 reconcile 解析原件（零动作/主题重放基准）
    Point scrollOffset_;      // 当前滚动偏移（未滚动坐标系中视口相对内容的位移）
    Size contentSize_;        // 内容总尺寸（全部子节点包围盒并集）
    Rect vThumb_, hThumb_;    // 滚动条滑块矩形（全局坐标，onDraw 时 updateThumbs 缓存）

    bool draggingV_ = false;    // 垂直滑块拖拽中
    bool draggingH_ = false;    // 水平滑块拖拽中

    float dragGrabX_ = 0.0f;    // 抓取点相对滑块左/顶边的偏移（1:1 跟随防跳）
    float dragGrabY_ = 0.0f;

    // ── 内容拖拽平移 + 滚动物理（F4）──
    ScrollPhysics physX_, physY_;    // 释放后惯性 fling / 越界回弹
    bool contentDragging_ = false;   // 内容拖拽平移中（Pan 手势，子级未消费时接管）
    EventTarget *handoffTargetX_ = nullptr;    // 最后消费水平剩余量的祖先（null=自身）
    EventTarget *handoffTargetY_ = nullptr;    // 最后消费垂直剩余量的祖先（null=自身）
    Point dragRaw_{};                // 拖拽期原始偏移累加器（不夹紧；显示值经橡皮筋阻尼）
    Point dragLastPan_{};            // 上次 PanMove 的 pan 累计位移（差分 + 速度采样）
    std::uint64_t dragLastT_ = 0;         // 上次 PanMove 时间戳（ms）
    float dragVelX_ = 0;             // 指针速度采样（EMA，px/s；正 = 指针右移/下移）
    float dragVelY_ = 0;

    // ── 滚动观察面（onScroll/onReachEnd）──
    float notifX_ = 0.0f;            // 上次通报的偏移（同位置不重复通报）
    float notifY_ = 0.0f;
    bool hasNotif_ = false;
    bool reachEndArmed_ = true;      // false = 已在末尾阈值内；离开后重新武装

    /// @brief 解析百分比 padding（基准 = 父内容宽；无界回退 frame 宽）
    EdgeInsets layoutPadding() const;

    /// @brief 是否保留垂直滚动条条带（direction != Horizontal）
    bool hasVBar() const { return sp_.showScrollbar && sp_.direction != ScrollDirection::Horizontal; }
    /// @brief 是否保留水平滚动条条带（direction != Vertical）
    bool hasHBar() const { return sp_.showScrollbar && sp_.direction != ScrollDirection::Vertical; }
    /// @brief 方向允许水平滚动（direction != Vertical）
    bool canScrollX() const { return sp_.direction != ScrollDirection::Vertical; }
    /// @brief 方向允许垂直滚动（direction != Vertical）
    bool canScrollY() const { return sp_.direction != ScrollDirection::Horizontal; }

    /// @brief 垂直滚动条轨道（全局坐标）
    Rect vTrack() const;
    /// @brief 水平滚动条轨道（全局坐标）
    Rect hTrack() const;
    /// @brief 子节点测量约束（按滚动方向决定有界轴）
    Constraints childConstraints(float availW, float availH) const;
    /// @brief 约束滚动偏移不过界
    void clampScroll();
    /// @brief 滚动位置通报（onScroll 每次变化、onReachEnd 进入阈值一次）
    /// @param inertia 本帧变化是否来自惯性 fling/回弹物理
    void notifyScroll(bool inertia = false);
    /// @brief 是否已进入末尾阈值（无溢出内容恒 false）
    bool atScrollEnd() const;
    /// @brief 依据 contentSize_/viewport 计算滑块矩形（最小 24px）
    void updateThumbs();
    /// @brief 设置偏移 + clamp + markDirty（统一入口）
    void setScroll(float x, float y);
    /// @brief 设置偏移（不夹紧）+ markDirty——拖拽橡皮筋/物理回弹写回通路
    /// @param inertia 物理动画帧标记（onScroll.inertia 同源）
    void setScrollRaw(float x, float y, bool inertia = false);
    /// @brief 内容拖拽释放收尾：越界→spring 回弹；速度达阈值→fling 惯性（逐轴）
    void endContentDrag();
};
#endif // KWIK_ELEMENT_SCROLL_VIEW_H
