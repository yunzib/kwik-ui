#ifndef KWIK_ELEMENT_SLIDER_H
#define KWIK_ELEMENT_SLIDER_H

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/props_compare.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"
#include "kwik/event/event.h"
#include "kwik/element/typed_prop.h"
#include "kwik/core/binding.h"

#include "kwik/std_umbrella.h"

/**
 * @brief 滑动条控件
 *
 * 水平或竖直轨道 + 可拖拽的圆形滑块。
 * 支持鼠标拖拽 / 触屏 Pan / 键盘方向键调整值。
 *
 * JS 用法:
 *   // 水平 (默认)
 *   Slider({ value: 50, min: 0, max: 100, step: 1 })
 *
 *   // 竖直
 *   Slider({ value: 50, vertical: true, height: 200 })
 *
 *   // 双向绑定
 *   Slider({ value: ref(form, "volume") })
 *
 *   // 事件回调
 *   Slider({ value: 42, onChange: (e) => console.log(e.value) })
 */
class Slider : public View {
public:
    Slider() = default;

    /**
     * @brief 构造 Slider
     * @param vp 通用视图属性
     * @param sp 滑动条专有属性
     */
    explicit Slider(ViewProps vp, SliderProps sp)
        : View(std::move(vp)), sp_(std::move(sp)), lastParsedValue_(sp_.value) {}

    /**
     * @brief reconcile 属性覆盖（min/max/step 等整体重解析）
     *
     * value 门控（同 TextArea.applyTextAreaProps 的受控回写门）：本次解析值
     * 与上一轮解析值相同 = rebuild 并未声明新 value（拖拽中 onChange 写 State
     * 触发的常见路径），保留运行值——否则未声明 value 的滑杆每次 reconcile
     * 都被打回默认 0（拖到哪弹回哪）。运行值与解析值共储 sp_.value，
     * 故另记 lastParsedValue_ 作比对基准。
     * @param sp 本次解析的专有属性
     */
    void applySliderProps(SliderProps sp) {
        // P1a：运行值快照——覆盖后与快照全等则零动作（含 value 门控语义：
        // 门关路径回写运行值后结果不变，不触发重绘）
        SliderProps before = sp_;
        bool valueFresh = (sp.value != lastParsedValue_);
        lastParsedValue_ = sp.value;
        float runtime = sp_.value;
        sp_ = std::move(sp);
        if (!valueFresh) sp_.value = runtime;
        if (!structPropsEqual(sp_, before)) {
            markDirty();
            requestLayout();
        }
    }

    // ─── 属性读写 ─────────────────────────────────────
    std::string getProperty(const char *name) const override;
    bool setPropertyTyped(const char *name, const TypedProp &value) override;

    // ─── 查询 ─────────────────────────────────────────
    ElementType type() const override { return ElementType::Slider; }
    const SliderProps &sliderProps() const { return sp_; }
    float value() const { return sp_.value; }
    void setValue(float val);

    void resolveThemeDefaults() override;

protected:
    Size onMeasure(Constraints constraints) override;
    void onDraw(Graphics &graphics) override;
    bool onEvent(const DispatchEvent &event) override;

private:
    SliderProps sp_;
    float lastParsedValue_ = 0;    // 上一轮解析的 value（applySliderProps 门控基准）

    // ─── 拖拽状态 ─────────────────────────────────────
    bool isDragging_ = false;    // Pointer 拖拽中

    // ─── 内部辅助 ─────────────────────────────────────
    /**
     * @brief 将坐标映射到 [min, max] 区间值, 按 step 取整
     * @param localX 元素局部 X (水平方向用)
     * @param localY 元素局部 Y (竖直方向用)
     */
    float calcValueFromPos(float localX, float localY) const;

    /**
     * @brief 计算 thumb 圆心坐标 (元素窗口坐标)
     */
    Point thumbCenter() const;

    /**
     * @brief 触发 onChange 回调 + 更新绑定
     */
    void fireChange();
};
#endif // KWIK_ELEMENT_SLIDER_H
