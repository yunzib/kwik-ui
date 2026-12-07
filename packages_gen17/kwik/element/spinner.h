#ifndef KWIK_ELEMENT_SPINNER_H
#define KWIK_ELEMENT_SPINNER_H

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/props_compare.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"

#include "kwik/std_umbrella.h"

/**
 * Spinner 加载指示器组件
 *
 * 8 个小圆点围绕中心匀速旋转的"追逐点"动画。
 * 每帧各点透明度递减形成运动轨迹，等效于 Material Design 加载圈。
 * 无需用户交互，创建后自动持续旋转。
 *
 * JS 用法:
 *   // 基本（默认 24px）
 *   Spinner({})
 *
 *   // 自定义颜色 + 尺寸
 *   Spinner({ color: "#4CAF50", size: 32, strokeWidth: 4 })
 */
class Spinner : public View {
public:
    Spinner() = default;

    /**
     * @brief 构造 Spinner
     * @param vp 通用视图属性
     * @param sp 加载指示器专有属性
     */
    explicit Spinner(ViewProps vp, SpinnerProps sp)
        : View(std::move(vp)), sp_(std::move(sp)) {}

    /** @brief reconcile 属性覆盖（整体重解析，渲染期活读取） */
    /** @brief reconcile 属性覆盖（P1a：与现值全等零动作） */
    void applySpinnerProps(SpinnerProps sp) {
        if (structPropsEqual(sp, sp_)) return;
        sp_ = std::move(sp);
        markDirty();
        requestLayout();
    }

    // ─── 查询 ─────────────────────────────────────────
    ElementType type() const override { return ElementType::Spinner; }
    const SpinnerProps &spinnerProps() const { return sp_; }

    void resolveThemeDefaults() override;

protected:
    Size onMeasure(Constraints constraints) override;
    void onDraw(Graphics &graphics) override;

private:
    SpinnerProps sp_;
    double startTime_ = -1.0;    /**< 首帧 steady_clock 秒（时间相位基准，转速与 FPS 解耦） */
};
#endif // KWIK_ELEMENT_SPINNER_H
