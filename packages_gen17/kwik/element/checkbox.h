#ifndef KWIK_ELEMENT_CHECKBOX_H
#define KWIK_ELEMENT_CHECKBOX_H

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/props_compare.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/element/typed_prop.h"
#include "kwik/core/binding.h"
#include "kwik/event/event.h"
#include "kwik/std_umbrella.h"

/**
 * @brief 复选框控件
 *
 * 视觉: 圆角方框 + 选中时填充 + ✓ 号 + 右侧文字标签
 * 交互: Tap 切换 checked → 触发绑定回调 + onChange 事件
 *
 * JS 用法:
 *   // 双向绑定（推荐）
 *   Checkbox({ text: "同意", checked: ref(form, "agree") })
 *
 *   // 手动回调（兼容）
 *   Checkbox({ text: "同意", checked: false, onChange: (e) => ... })
 *
 *   // 属性读写
 *   getProp("chkId", "checked")        // → "true" / "false"
 *   setProp("chkId", "checked", "true")
 */
class Checkbox : public View {
public:
    Checkbox() = default;
    ~Checkbox() override = default;

    /**
     * @brief 构造 Checkbox
     * @param vp 通用视图属性
     * @param tc 文字内容
     * @param cp 复选框专有属性
     */
    explicit Checkbox(ViewProps vp, TextContent tc, CheckboxProps cp) :
        View(std::move(vp)), text_(std::move(tc)), check_(std::move(cp)) {}

    /** @brief reconcile 属性覆盖（标签 + 专有属性整体重解析）
     *  P1a：与现值全等零动作（未变不覆写不标脏） */
    void applyCheckboxProps(TextContent tc, CheckboxProps cp) {
        if (structPropsEqual(tc, text_) && structPropsEqual(cp, check_)) return;
        text_ = std::move(tc);
        check_ = std::move(cp);
        markDirty();
        requestLayout();
    }

    // ─── 属性读写 ─────────────────────────────────────
    std::string getProperty(const char *name) const override;
    bool setPropertyTyped(const char *name, const TypedProp &value) override;

    // ─── 查询方法 ─────────────────────────────────────
    ElementType type() const override { return ElementType::Checkbox; }
    const CheckboxProps &checkProps() const { return check_; }
    bool isChecked() const { return check_.checked; }
    void setChecked(bool val);

    void resolveThemeDefaults() override;

protected:
    Size onMeasure(Constraints constraints) override;
    void onDraw(Graphics &graphics) override;
    bool onEvent(const DispatchEvent &event) override;
    /// 键盘激活（Enter/Space）：翻转勾选 + 绑定回写 + onChange
    bool keyboardActivate() override;
    /// 默认 hover/pressed 状态层强调色（主题主色低透明态层）
    Color defaultStateAccent() const override { return check_.checkedColor; }
    float stateLayerRadius() const override { return std::max(4.0f, props.borderRadius); }

private:
    bool toggle();    ///< 勾选翻转（Tap 与键盘激活共用）
    TextContent text_;                                  // 文字内容
    CheckboxProps check_;                               // 复选框专有属性
    std::shared_ptr<TextLayoutResult> layoutResult_;    // 排版结果
};
#endif // KWIK_ELEMENT_CHECKBOX_H
