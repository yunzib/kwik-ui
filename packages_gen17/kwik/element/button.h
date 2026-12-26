#ifndef KWIK_ELEMENT_BUTTON_H
#define KWIK_ELEMENT_BUTTON_H
#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/props_compare.h"
#include "kwik/core/types.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/core/constraints.h"
#include "kwik/event/event.h"
#include "kwik/std_umbrella.h"

/// @brief 旧 Button 状态枚举（兼容保留；实际状态由 View::interactionState() 统一维护）
enum class ButtonState { Idle, Hovered, Pressed };

/**
 * @brief Button 控件
 *
 * 支持 hover / press 视觉状态反馈, 文字居中渲染,
 * 内容感知尺寸测量。交互状态已迁移到 View 统一状态机；旧 7 键
 * （ButtonStateProps）继续解析并经 interactionStyleFor 并入通用样式。
 */
class Button : public View {
public:
    TextContent text_;           // 文字内容属性
    ButtonStateProps button_;    // 按钮交互状态属性

    Button() = default;
    explicit Button(ViewProps p, TextContent tc = {}, ButtonStateProps bs = {}) :
        View(std::move(p)), text_(std::move(tc)), button_(std::move(bs)),
        lastParsedText_(text_), lastParsedButton_(button_) {
        // ── Color 默认移到 resolveThemeDefaults ──
        // ── float 无法区分"未设置"与"显式 0"，保留构造函数默认 ──
        if (props.borderRadius == 0) props.borderRadius = 6.0f;
    }
    ~Button() override = default;

    /** @brief reconcile 属性覆盖（解析原件基准，主题回填色不触发重复标脏） */
    void applyButtonProps(TextContent tc, ButtonStateProps bs) {
        const bool sameParsed = structPropsEqual(tc, lastParsedText_) && structPropsEqual(bs, lastParsedButton_);
        lastParsedText_ = tc;
        lastParsedButton_ = bs;
        if (sameParsed) {
            // 解析原件未变：仅还原主题色槽位供 resolveThemeDefaults 重放，
            // 保留运行期 setProp 的文案/字体/缩放/阴影
            text_.textColor = tc.textColor;
            button_.hoverBackground = bs.hoverBackground;
            button_.pressedBackground = bs.pressedBackground;
            button_.hoverBorderColor = bs.hoverBorderColor;
            button_.pressedBorderColor = bs.pressedBorderColor;
            return;
        }
        text_ = std::move(tc);
        button_ = std::move(bs);
        markDirty();
        requestLayout();
    }

    ElementType type() const override { return ElementType::Button; }

    const TextContent &textContent() const { return text_; }
    const ButtonStateProps &buttonState() const { return button_; }

    /** @brief 属性读取（fontFamily/fontWeight/fontStyle 运行时映射回读） */
    std::string getProperty(const char *name) const override;

    void resolveThemeDefaults() override;

protected:
    Size onMeasure(Constraints constraints) override;
    void onDraw(Graphics &graphics) override;
    bool onEvent(const DispatchEvent &event) override;
    /// 键盘激活（Enter/Space）：以中心点触发 onClick（与指针点击同槽）
    bool keyboardActivate() override;

    /** @brief 旧 7 键（ButtonStateProps）并入通用交互样式：
     *  通用 hover/pressed 显式字段优先，旧键可见/已设时作回退；pressedScale 走
     *  pressed 样式 scale（基类 activeScale 统一应用，零回归） */
    InteractionStyle interactionStyleFor(bool pressed) const override;

    /**
     * @brief 处理 Button 专有属性的增量更新
     *
     * BindingRegistry → setPropertyTyped("text", ...) 链路，
     * View 基类不识 "text"，需子类覆写处理。
     */
    bool setPropertyTyped(const char *name, const TypedProp &value) override;

private:
    /** @brief 排版结果（元素自己持有，无全局缓存） */
    std::shared_ptr<TextLayoutResult> textResult_;
    TextContent lastParsedText_;       ///< 上轮 reconcile 解析原件（零动作基准）
    ButtonStateProps lastParsedButton_; ///< 上轮 reconcile 解析原件（零动作基准）
};
#endif // KWIK_ELEMENT_BUTTON_H
