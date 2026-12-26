#ifndef KWIK_ELEMENT_TABS_H
#define KWIK_ELEMENT_TABS_H

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/event/event.h"
#include "kwik/element/typed_prop.h"

#include "kwik/std_umbrella.h"

/**
 * @brief Tabs — 标签页导航组件
 *
 * 横向排列多个标签，底部指示线高亮选中项。
 * 点击标签切换选中索引，触发 onChange({value, index}) 回调。
 * 支持 getProp/setProp 属性读写。
 *
 * children 作为内容面板，与 items 按索引一一对应：
 *   Tabs({ items: ["首页", "发现"], selectedIndex: 0 }, [
 *       View({}, [ 首页内容 ]),
 *       View({}, [ 发现内容 ]),
 *   ])
 *  非选中面板不参与布局和绘制。
 */
class Tabs : public View {
public:
    Tabs() = default;

    /**
     * @brief 构造 Tabs
     * @param vp 通用视图属性 (id, background, padding, margin 等)
     * @param tp 标签页专有属性 (items, selectedIndex, fontSize 等)
     */
    explicit Tabs(ViewProps vp, TabsProps tp)
        : View(std::move(vp)), tp_(tp), lastParsedProps_(std::move(tp)),
          lastParsedIndex_(tp_.selectedIndex) {
        tp_.selectedIndex = clampIndex(static_cast<int>(tp_.items.size()), tp_.selectedIndex);
        lastParsedIndex_ = tp_.selectedIndex;
    }

    /** @brief reconcile 属性覆盖；items 增减即请求重排（layoutTabs 在测量期
     *  重建 tabWidths_/tabLayouts_），防旧向量与新 items 尺寸失配越界。
     *  selectedIndex 受控回写门——同 StackIndex/Slider/Dropdown/SpinBox 纪律
     *  （rebuild 未声明新值时保留点击/setProp 的命令式运行值，声明式实际
     *  变更才 measure/layout 接管）；实现见 tabs.cpp */
    void applyTabsProps(TabsProps tp);

    // ─── 属性读写 (PropBus 支持) ───────────────────────
    std::string getProperty(const char *name) const override;
    bool setPropertyTyped(const char *name, const TypedProp &value) override;

    // ─── 查询 ─────────────────────────────────────────
    ElementType type() const override { return ElementType::Tabs; }
    const TabsProps &tabsProps() const { return tp_; }
    int selectedIndex() const { return tp_.selectedIndex; }
    void setSelectedIndex(int index);
    /// @brief 当前悬停 / 按下的标签索引（-1=无；交互态子区域，供测试与观测）
    int hoveredTab() const { return hoveredTab_; }
    int pressedTab() const { return pressedTab_; }

    void resolveThemeDefaults() override;

protected:
    Size onMeasure(Constraints constraints) override;
    void onLayout() override;
    void onDraw(Graphics &graphics) override;
    bool onEvent(const DispatchEvent &event) override;

private:
    /// @brief selectedIndex 夹紧到有效标签范围（空列表归 0）
    static int clampIndex(int count, int idx) {
        if (count <= 0) return 0;
        return std::clamp(idx, 0, count - 1);
    }

    TabsProps tp_;
    TabsProps lastParsedProps_;  // 上轮解析原件（零动作/主题重放基准）
    int lastParsedIndex_ = 0;    // 上一轮解析的 selectedIndex（applyTabsProps 门控基准；显式构造时对齐 tp_.selectedIndex，同 StackIndex.lastParsedIndex_ 初始化）
    int hoveredTab_ = -1;        // 悬停标签索引（HoverMove/HoverLeave 子区域跟踪）
    int pressedTab_ = -1;        // 按下标签索引（PointerDown→Up/Cancel/Tap 清位）

    /// 每个标签的排版结果缓存 (TextRenderPipeline::layoutText 产出)
    std::vector<std::shared_ptr<TextLayoutResult>> tabLayouts_;

    /// 每个标签的绘制宽度 (px)，在 onMeasure 中计算
    std::vector<float> tabWidths_;
    float totalContentWidth_ = 0;    ///< 所有标签总宽度
    float tabAreaHeight_ = 0;        ///< 标签区域高度 (行高 + 上下内边距)
    float contentAreaY_ = 0;         ///< 内容区起始 Y 坐标 (onLayout 设置)

    // ── 辅助方法 ──

    /**
     * @brief 重新排版所有标签文字，计算各 tab 宽度
     * @param availContentW 内容区可用宽度（frame 扣 padding 后的内容宽；<=0/无界回退 200）
     * tabSpacing == 0 时等宽平分可用宽度，> 0 时自然宽度 + 间距。
     */
    void layoutTabs(float availContentW);

    /// @brief 解析通用 padding（百分比基准 = 父内容宽；布局相缓存约束无界时回退自身 frame 宽）
    EdgeInsets resolvedPadding() const;

    /**
     * @brief 计算第 index 个 tab 的 x 起始位置 (相对 frame.x)
     */
    float tabX(int index) const;

    /**
     * @brief 命中检测: 局部坐标落在哪个 tab 上
     * @return tab 索引，-1 表示未命中
     */
    int hitTestTab(float localX, float localY) const;

    /**
     * @brief 触发 JS onChange 回调，携带 { value, index } 事件对象
     */
    void fireChange();
};
#endif // KWIK_ELEMENT_TABS_H
