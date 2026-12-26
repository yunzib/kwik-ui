#ifndef KWIK_ELEMENT_LAYOUT_LIST_LAYOUT_H
#define KWIK_ELEMENT_LAYOUT_LIST_LAYOUT_H

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/props_compare.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"
#include "kwik/event/event.h"
#include "kwik/std_umbrella.h"

/**
 * @brief ListLayout — 单向滚动列表
 *
 * 子项沿指定方向堆叠，超出部分可滚动。
 * direction: "vertical"（垂直）/ "horizontal"（水平）
 *
 * 事件：Scroll 滚轮事件通过 DispatchEvent 统一下发，
 *       applyScroll(dx, dy) 按 scrollDir 映射到对应轴。
 */
class ListLayout : public View {
public:
    ListLayout() = default;

    explicit ListLayout(ViewProps p, ContainerProps cp = {}) : View(std::move(p)), container_(std::move(cp)),
                                                               lastParsedContainer_(container_) {
        if (props.background.r == 0 && props.background.g == 0 && props.background.b == 0) {
            props.background = Color::transparent();
        }
    }

    /** @brief 主题 token 解析 + 分割线颜色透明哨兵回填 */
    void resolveThemeDefaults() override;
    const ContainerProps &containerProps() const { return container_; }

    ElementType type() const override { return ElementType::ListLayout; }

    /// 行子级经 drawForced 烘焙进 onDraw 的 clip/translate 域——子树脏须整体重编（见 View::draw）
    bool bakesChildrenDraw() const override { return true; }

    // ─── 首尾固定子控件 ───────────────────────────────
    std::unique_ptr<View> header;
    std::unique_ptr<View> footer;

    // ─── 滚动状态 ─────────────────────────────────────
    Point scrollOffset;    // 当前滚动偏移
    Size contentSize;      // 内容总尺寸

    /// header/footer 独立于 children，生命周期遍历（解绑/卸载通知）须显式覆盖
    void forEachDetachedChild(const std::function<void(View *)> &fn) const override {
        if (header) fn(header.get());
        if (footer) fn(footer.get());
    }

    // ─── EventTarget 接口 ─────────────────────────────
    bool scrollable() const override { return true; }

    // ─── 滚轮/触摸滚动入口（返回是否完整消费——到边界由祖先链继续） ─────
    bool applyScroll(float dx, float dy, ScrollDeltaMode mode = ScrollDeltaMode::Line) override;

    // ─── 拖拽交递入口：内层越界剩余量交给本容器（只吃本轴界内可走段） ─────
    Point dragScrollBy(float dx, float dy) override;

    // ─── 子孙坐标域补偿：本容器滚动时，叶子组件把 global 换算到未滚动 frame 域用 ─────
    Point scrollCompensation() const override { return scrollOffset; }

    // ─── scrollX/scrollY 命令式通路（定位/贴底/动画；无此通路 JS 无法滚动） ───
    bool setPropertyTyped(const char *name, const TypedProp &value) override;
    /// @brief ContainerProps 运行时属性总线（scrollDirection/dividerColor/dividerHeight/gap 等）
    std::string getProperty(const char *name) const override;

    // ─── 命中测试：子 frame 为内容坐标（onDraw 平移 -scrollOffset），
    //     命中点先转回内容系——原实现缺失，滚动后点击偏移一个 scrollOffset ───
    EventTarget *hitTest(Point p) override;

    /**
     * @brief 增量更新容器属性（reconcile 路径）
     * @param cp 重新解析的容器属性（direction/gap/flexWrap/justifyContent/...）
     */
    void applyContainerProps(const ContainerProps &cp) {
        // P1a：按解析原件比对（container_.dividerColor 含主题回填色）
        if (structPropsEqual(cp, lastParsedContainer_)) {
            container_ = lastParsedContainer_;
            return;
        }
        lastParsedContainer_ = cp;
        container_ = cp;
        markDirty();
        requestLayout();
    }

protected:
    Size onMeasure(Constraints constraints) override;
    void onLayout() override;
    void onDraw(Graphics &g) override;
    bool onEvent(const DispatchEvent &event) override;

private:
    ContainerProps container_;
    ContainerProps lastParsedContainer_;    // 上轮 reconcile 解析原件（主题重放基准）
    Size headerMeasured_;
    Size footerMeasured_;

    float headerHeight() const { return header ? headerMeasured_.height : 0; }
    float headerWidth() const { return header ? headerMeasured_.width : 0; }
    float footerHeight() const { return footer ? footerMeasured_.height : 0; }
    float footerWidth() const { return footer ? footerMeasured_.width : 0; }
};
#endif // KWIK_ELEMENT_LAYOUT_LIST_LAYOUT_H
