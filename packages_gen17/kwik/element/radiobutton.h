#ifndef KWIK_ELEMENT_RADIOBUTTON_H
#define KWIK_ELEMENT_RADIOBUTTON_H

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/props_compare.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/event/event.h"

#include "kwik/std_umbrella.h"

/**
 * @brief RadioButton 单选按钮控件
 *
 * 视觉: 外圆圈 + 选中时内圆点 + 右侧文字标签
 * 交互: Tap 切换 checked → 触发 onChange 回调
 * 事件: 通过 DispatchEvent 统一事件系统
 * 文字: 通过 TextRenderPipeline 排版渲染
 *
 * JS 用法:
 *   RadioGroup({ name: "size", selected: ref(form, "size") }, [
 *       RadioButton({ value: "Small",  text: "Small" }),
 *       RadioButton({ value: "Medium", text: "Medium" }),
 *   ]);
 *
 *   属性读写:
 *     getProp("rbId", "checked")   // → "true" / "false"
 *     setProp("rbId", "checked", "true")
 */
class RadioButton : public View {
public:
    RadioButton() = default;
    ~RadioButton() override = default;

    /// 构造函数: View 基础属性 + 文字内容 + Radio 专属属性
    explicit RadioButton(ViewProps vp, TextContent tc, RadioButtonProps rp)
        : View(std::move(vp)), text_(std::move(tc)), radio_(std::move(rp)),
          lastParsedText_(text_), lastParsedRadio_(radio_) {}

    /** @brief reconcile 属性覆盖（标签 + 专有属性整体重解析）
     *  P1a：按解析原件全等零动作（主题回填色不计入变化，未变不覆写不标脏） */
    void applyRadioButtonProps(TextContent tc, RadioButtonProps rp) {
        const bool sameParsed = structPropsEqual(tc, lastParsedText_) && structPropsEqual(rp, lastParsedRadio_);
        lastParsedText_ = tc;
        lastParsedRadio_ = rp;
        if (sameParsed) {
            // 解析原件未变：还原主题色槽位供 resolveThemeDefaults 重放，
            // 保留运行 checked/字体
            text_.textColor = tc.textColor;
            radio_.checkedColor = rp.checkedColor;
            radio_.uncheckedColor = rp.uncheckedColor;
            radio_.dotColor = rp.dotColor;
            return;
        }
        text_ = std::move(tc);
        radio_ = std::move(rp);
        markDirty();
        requestLayout();
    }

    ElementType type() const override { return ElementType::RadioButton; }

    /// Radio 专属属性访问器
    const RadioButtonProps &radioProps() const { return radio_; }
    bool isChecked() const { return radio_.checked; }
    /// 切换选中状态 (并取消同组其他 Radio)
    void setChecked(bool val);

    // ─── 属性读写（RadioGroup 通过此接口读取 checked/value） ───
    std::string getProperty(const char *name) const override;

    void resolveThemeDefaults() override;

     /**
     * @brief 属性写入唯一虚入口
     *
     * 命令式路径与 State 增量路径均汇入此处；
     * string 分支=setProp 包装，原生分支=notify 直传。
     */
    bool setPropertyTyped(const char *name, const TypedProp &value) override;

protected:
    Size onMeasure(Constraints constraints) override;
    void onDraw(Graphics &graphics) override;
    bool onEvent(const DispatchEvent &event) override;
    /// 键盘激活（Enter/Space）：选中（radio 语义不可取消）+ onChange
    bool keyboardActivate() override;
    /// 默认 hover/pressed 状态层强调色（主题主色低透明态层）
    Color defaultStateAccent() const override {
        // 默认透明哨兵 → 主题主色（未经过 resolveThemeDefaults 时同样有反馈）
        return radio_.checkedColor.isTransparent() ? theme().colors.primary : radio_.checkedColor;
    }
    float stateLayerRadius() const override { return std::max(4.0f, props.borderRadius); }

private:
    bool select();    ///< 选中（Tap 与键盘激活共用；已选中保持）
    TextContent text_;                          // 文字内容
    RadioButtonProps radio_;                    // Radio 专有属性
    TextContent lastParsedText_;                // 上轮解析原件（零动作基准）
    RadioButtonProps lastParsedRadio_;          // 上轮解析原件（零动作基准）
    std::shared_ptr<TextLayoutResult> layoutResult_;  // 排版结果（元素自己持有）
};
#endif // KWIK_ELEMENT_RADIOBUTTON_H
