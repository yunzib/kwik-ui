#ifndef KWIK_ELEMENT_LAYOUT_FLEX_LAYOUT_H
#define KWIK_ELEMENT_LAYOUT_FLEX_LAYOUT_H
#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/props_compare.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/std_umbrella.h"
class FlexLayout : public View {
public:
    FlexLayout() = default;
    explicit FlexLayout(ViewProps p, ContainerProps cp = {}) : View(std::move(p)), container_(std::move(cp)) {
        if (props.background.a == 0) { props.background = Color::transparent(); }
    }
    Size onMeasure(Constraints constraints) override;
    void onLayout() override;
    float getTotalMainSize() const;

    /// @brief ContainerProps 运行时属性总线（direction/gap/justifyContent/alignItems/...）
    std::string getProperty(const char *name) const override;
    bool setPropertyTyped(const char *name, const TypedProp &value) override;

    ElementType type() const override {
        return ElementType::FlexLayout;
    }

    /**
     * @brief 增量更新容器属性（reconcile 路径）
     * @param cp 重新解析的容器属性（direction/gap/flexWrap/justifyContent/...）
     */
    void applyContainerProps(const ContainerProps &cp) {
        // P1a：与现值全等零动作（容器属性低频变，此前无条件覆写靠全树标脏兜底）
        if (structPropsEqual(cp, container_)) return;
        container_ = cp;
        markDirty();
        requestLayout();
    }

private:
    ContainerProps container_;
};
#endif // KWIK_ELEMENT_LAYOUT_FLEX_LAYOUT_H
