#ifndef KWIK_ELEMENT_LAYER_VIEW_H
#define KWIK_ELEMENT_LAYER_VIEW_H

#include "kwik/element/view.h"
#include "kwik/element/layer_stack.h"
#include "kwik/event/event.h"
#include "kwik/core/types.h"
#include "kwik/render/graphics.h"
#include "kwik/core/props.h"
#include "kwik/core/constraints.h"

#include "kwik/std_umbrella.h"

// LayerStack 已拆至独立模块 kwik.element.layer_stack（S2-2：View::layers()
// 上行访问要求 view 层可见该类型；本模块只保留 LayerView）。

/**
 * @brief LayerView — 统一浮层（替代 Dialog/Tip）
 *
 * 双模式（自动切换）：
 *   自由模式  width=0 && height=0 && anchor="" → 全屏层，children 以 base 内容原点
 *             为基准，用 position:"absolute" + x/y 自由定位
 *   容器模式  否则 → contentBounds（视口 9 锚点 / anchor 锚定）+ padding 容器；
 *             absolute 子项脱离流、不参与容器自动宽高
 *
 * mask：modal=true && !transparent → 全屏遮罩 + 阻断 + ESC/maskClosable 关闭
 *       transparent=true → 无遮罩无容器，全穿透（tooltip/toast）
 *
 * 生命周期：active=true → registerLayerView + drawnElsewhere + measure/layout root frame
 *           active=false → 反向；析构自动 unregister
 * 关闭：setProp("id","active","false") 或内部 close()（maskClosable/ESC 触发）+ onClose 回调
 *
 * 层树访问：View::layers() 上行（每树一份 LayerStack，经根节点服务槽接线，
 * 见 kwik.element.layer_stack 与 View 基类）。
 * 取 root frame：layers()->base()->frame（View::frame public），不需 RootView 完整类型。
 */
class LayerView : public View {
public:
    LayerView() = default;
    explicit LayerView(ViewProps vp, LayerProps lp)
        : View(std::move(vp)), lp_(std::move(lp)), lastParsedProps_(lp_),
          lastParsedActive_(lp_.active) {
        lp_.position = canonicalLayerPosition(lp_.position);    // 初始构造同样归一化锚点大小写
    }
    ~LayerView() override;

    ElementType type() const override { return ElementType::LayerView; }
    const LayerProps &layerProps() const { return lp_; }
    std::string getProperty(const char *name) const override;
    bool setPropertyTyped(const char *name, const TypedProp &value) override;

    void draw(Graphics &g) override;

    /** @brief 增量 reconcile 同步：整体覆盖 LayerProps 并处理 active 状态迁移
     *  （ElementParser::reconcileNode 复用路径调用；active 变化内部走 activate/deactivate，
     *   其余字段变化触发重绘/重排） */
    void applyLayerProps(const LayerProps &lp);

    /** @brief 禁掉通用 ViewProps 自绘背景/边框/渐变/阴影。
     *  Layer 背景唯一来源是 lp_.background（onDraw 按 contentBounds 绘制）；
     *  drawSelfContent 的全屏 frame 通用背景在透传帧会覆盖子内容，故一律禁用。 */
    void stripGenericBackground();

    /** @brief 主题 token 解析 + 遮罩/容器背景哨兵回填 */
    void resolveThemeDefaults() override;

    /** @brief 树服务接线后尝试激活初始 active=true 的层（KwikRuntime 在服务槽接线后调用） */
    void tryActivate();

protected:
    Size onMeasure(Constraints constraints) override;
    void onLayout() override;
    void onDraw(Graphics &g) override;
    EventTarget *hitTest(Point p) override;
    bool onEvent(const DispatchEvent &event) override;
    void onTreeServicesReady() override { tryActivate(); }
    /** H6：ESC 显式查询——仅激活的模态浮层消费 ESC（非模态放行给聚焦控件） */
    bool acceptsEscape() const override { return lp_.active && lp_.modal; }
    /** H7：激活的模态浮层是焦点陷阱（Tab 焦序只在层内循环） */
    bool trapsFocus() const override { return lp_.active && lp_.modal; }
    /** H7：未激活层不贡献焦序（deactivate 延迟注销窗口期内也必须跳过） */
    void collectFocusables(std::vector<EventTarget *> &out) override;

private:
    LayerProps lp_;
    LayerProps lastParsedProps_;    // 上轮解析原件（零动作/主题重放基准）
    // 受控回写门基准（同 StackIndex.lastParsedIndex_/Slider.lastParsedValue_ 惯例）：
    // 上一轮 reconcile 解析的声明式 active 字面量，显式构造时取构造值初始化。
    // rebuild 未声明新 active（无关 State 写/首帧字面量重放）→ 保留命令式运行值
    bool lastParsedActive_ = false;
    bool registered_ = false;
    bool focusPushed_ = false;     // 本层是否已向 FocusManager 压入模态归还帧（防重复压/弹）
    Rect contentBounds_;           // 容器模式：内容区边界（全局坐标）

    View *findTarget();            // anchor 目标查找：经 LayerStack::instance().base()->findById
    void activate();
    void deactivate();
    void close();                  // 关闭：active=false + 注销 + onClose
    void fireClose();
    void beginModalFocus();        // 模态激活：压入焦点归还帧 + 焦点移入层内首个可聚焦项（无则失焦）
    void endModalFocus();          // 模态关闭/失效：弹出焦返回帧（目标销毁由 popFocus 活性闸兜底）

    // 容器模式定位算法（复用 Dialog/Tip）
    bool isContainerMode() const { return lp_.width > 0 || lp_.height > 0 || !lp_.anchor.empty(); }
    float calcContentX(float cw, float rw) const;   // 视口 9 锚点 X
    float calcContentY(float ch, float rh) const;   // 视口 9 锚点 Y
    Rect calcAnchorRect(float cw, float ch);        // anchor 锚定（out-top/bottom/left/right/center）
};
#endif // KWIK_ELEMENT_LAYER_VIEW_H
