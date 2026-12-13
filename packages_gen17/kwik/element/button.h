#ifndef KWIK_ELEMENT_BUTTON_H
#define KWIK_ELEMENT_BUTTON_H
#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/core/constraints.h"
#include "kwik/event/event.h"
#include "kwik/std_umbrella.h"

enum class ButtonState { Idle, Hovered, Pressed };

/**
 * @brief Button 控件
 *
 * 支持 hover / press 视觉状态反馈, 文字居中渲染,
 * 内容感知尺寸测量。
 */
class Button : public View {
public:
    TextContent text_;           // 文字内容属性
    ButtonStateProps button_;    // 按钮交互状态属性

    Button() = default;
    explicit Button(ViewProps p, TextContent tc = {}, ButtonStateProps bs = {}) :
        View(std::move(p)), text_(std::move(tc)), button_(std::move(bs)) {
        // ── Color 默认移到 resolveThemeDefaults ──
        // ── float 无法区分"未设置"与"显式 0"，保留构造函数默认 ──
        if (props.borderRadius == 0) props.borderRadius = 6.0f;
    }
    ~Button() override = default;

    ElementType type() const override { return ElementType::Button; }

    const TextContent &textContent() const { return text_; }
    const ButtonStateProps &buttonState() const { return button_; }

    void resolveThemeDefaults() override;

protected:
    Size onMeasure(Constraints constraints) override;
    void onDraw(Graphics &graphics) override;
    /// 按下缩放（pressedScale）：View::draw 把它套在 onDraw + 焦点环外层
    float activeScale() const override;
    bool onEvent(const DispatchEvent &event) override;
    /// 键盘激活（Enter/Space）：以中心点触发 onClick（与指针点击同槽）
    bool keyboardActivate() override;
    /** @brief 三态阴影外延取并集：hover/pressed 阴影可能比闲置态外延大，
     *  伤害带取不到外圈时 hover glow 被回放 scissor 裁掉（截断 + 残影） */
    Rect effectBounds() const override;

    /**
     * @brief 处理 Button 专有属性的增量更新
     *
     * BindingRegistry → setPropertyTyped("text", ...) 链路，
     * View 基类不识 "text"，需子类覆写处理。
     */
    bool setPropertyTyped(const char *name, const TypedProp &value) override;

private:
    ButtonState state_ = ButtonState::Idle;
    /** @brief 排版结果（元素自己持有，无全局缓存） */
    std::shared_ptr<TextLayoutResult> textResult_;
};
#endif // KWIK_ELEMENT_BUTTON_H
