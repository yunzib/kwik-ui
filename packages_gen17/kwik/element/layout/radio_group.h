#ifndef KWIK_ELEMENT_LAYOUT_RADIO_GROUP_H
#define KWIK_ELEMENT_LAYOUT_RADIO_GROUP_H

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/props_compare.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/element/typed_prop.h"
#include "kwik/core/binding.h"
#include "kwik/event/event.h"

#include "kwik/std_umbrella.h"

/**
 * @brief 单选按钮组 — 管理子 RadioButton 的互斥选中状态
 *
 * 通过 selected 属性与 State 绑定，实现双向绑定。
 * 事件通过 DispatchEvent 统一事件系统。
 *
 * JS 用法:
 *   // ref 双向绑定（推荐）
 *   RadioGroup({ name: "size", selected: ref(form, "size") }, [
 *       RadioButton({ value: "Small",  text: "Small" }),
 *       RadioButton({ value: "Medium", text: "Medium" }),
 *   ]);
 *
 *   // 手动回调（兼容）
 *   RadioGroup({ name: "size", selected: "Medium", onChange: (e) => form.size = e.value }, [
 *       RadioButton({ value: "Small",  text: "Small" }),
 *       RadioButton({ value: "Medium", text: "Medium" }),
 *   ]);
 *
 *   // 属性读写
 *   getProp("grpSize", "selected")      // → "Medium"
 *   setProp("grpSize", "selected", "Large")
 */
class RadioGroup : public View {
public:
    RadioGroup() = default;
    ~RadioGroup() override = default;

    /**
     * @brief 构造 RadioGroup
     * @param vp 通用视图属性
     * @param rp 单选按钮组专有属性
     */
    explicit RadioGroup(ViewProps vp, RadioGroupProps rp)
        : View(std::move(vp)), group_(std::move(rp)) {}

    /** @brief reconcile 属性覆盖（整体重解析，渲染期活读取） */
    /** @brief reconcile 属性覆盖（P1a：与现值全等零动作） */
    void applyRadioGroupProps(RadioGroupProps rp) {
        if (structPropsEqual(rp, group_)) return;
        group_ = std::move(rp);
        markDirty();
        requestLayout();
    }

    ElementType type() const override { return ElementType::RadioGroup; }
    const RadioGroupProps &groupProps() const { return group_; }

    // ─── 属性读写 ─────────────────────────────────────
    std::string getProperty(const char *name) const override;
    bool setPropertyTyped(const char* name, const TypedProp& value) override;


protected:
    void onLayout() override;
    bool onEvent(const DispatchEvent &event) override;
    /** 子 RadioButton 消费 Tap 后的状态同步（此前依赖子项 Tap 冒泡到本组，
     *  子项消费语义收紧后改经分发器的消费通知钩子接续） */
    void onDescendantTapConsumed(EventTarget *descendant) override;

private:
    /** 扫子 RadioButton 的 checked → 更新 selected + 绑定 + onChange
     *  （onEvent Tap 防御路径与 onDescendantTapConsumed 共用） */
    void syncSelectedFromChildren();

    RadioGroupProps group_;
};
#endif // KWIK_ELEMENT_LAYOUT_RADIO_GROUP_H
