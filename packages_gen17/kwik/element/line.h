#ifndef KWIK_ELEMENT_LINE_H
#define KWIK_ELEMENT_LINE_H

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/props_compare.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"

#include "kwik/std_umbrella.h"

/**
 * Line 线段组件
 *
 * 绘制一条水平或垂直的线段，可自定义粗细和颜色。
 * 参与 flex 流式布局，常用作分割线 / 装饰线。
 *
 * JS 用法:
 *   // 水平分割线（默认）
 *   Line({})
 *
 *   // 垂直分割线（需父容器定高）
 *   Line({ direction: "vertical" })
 *
 *   // 自定义样式
 *   Line({ strokeWidth: 2, color: "#1976D2" })
 */
class Line : public View {
public:
    Line() = default;

    explicit Line(ViewProps vp, LineProps lp) : View(std::move(vp)), lp_(std::move(lp)), lastParsedProps_(lp_) {}

    /** @brief reconcile 属性覆盖（整体重解析，渲染期活读取）
     *  P1a：按上轮解析原件全等零动作（主题回填色不参与判定） */
    void applyLineProps(LineProps lp) {
        const bool sameParsed = structPropsEqual(lp, lastParsedProps_);
        lastParsedProps_ = lp;
        if (sameParsed) {
            // 还原颜色哨兵/字面色供 resolveThemeDefaults 重放，保留运行
            // setProp 的 direction/strokeWidth
            lp_.color = lp.color;
            return;
        }
        lp_ = std::move(lp);
        markDirty();
        requestLayout();
    }

    // ─── 属性读写 ─────────────────────────────────────
    std::string getProperty(const char *name) const override;

    // ─── 查询 ─────────────────────────────────────────
    ElementType type() const override { return ElementType::Line; }
    const LineProps &lineProps() const { return lp_; }

     /**
     * @brief 属性写入唯一虚入口
     *
     * 命令式路径与 State 增量路径均汇入此处；
     * string 分支=setProp 包装，原生分支=notify 直传。
     */
    bool setPropertyTyped(const char *name, const TypedProp &value) override;

    /** @brief 主题 token 解析 + 颜色默认哨兵回填（color → 主题 divider） */
    void resolveThemeDefaults() override;

protected:
    Size onMeasure(Constraints constraints) override;
    void onDraw(Graphics &graphics) override;

private:
    LineProps lp_;
    LineProps lastParsedProps_;    // 上轮解析原件（零动作/主题重放基准）
};
#endif // KWIK_ELEMENT_LINE_H
