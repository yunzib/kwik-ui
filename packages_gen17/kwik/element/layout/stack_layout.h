#ifndef KWIK_ELEMENT_LAYOUT_STACK_LAYOUT_H
#define KWIK_ELEMENT_LAYOUT_STACK_LAYOUT_H
#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/std_umbrella.h"
class StackLayout : public View {
public:
    StackLayout() = default;
    explicit StackLayout(ViewProps p) : View(std::move(p)) {
        if (props.background.r == 0 && props.background.g == 0 && props.background.b == 0) {
            props.background = Color::transparent();
        }
    }
    Size onMeasure(Constraints constraints) override;
    void onLayout() override;

    ElementType type() const override {
        return ElementType::StackLayout;
    }
};
#endif // KWIK_ELEMENT_LAYOUT_STACK_LAYOUT_H
