#ifndef KWIK_ELEMENT_LAYER_STACK_H
#define KWIK_ELEMENT_LAYER_STACK_H

#include "kwik/core/types.h"
#include "kwik/element/view.h"
#include "kwik/event/event.h"
#include "kwik/render/graphics.h"

#include "kwik/std_umbrella.h"

/**
 * @brief LayerStack — 层树管理（多图层：base 树 + 有序弹层）
 *
 * S2-2 自 layer_view 模块拆出为独立模块：View::layers() 上行访问要求
 * view.cppm 能引用本类型（layer_view import view，反向即循环依赖）。
 *
 * 多呈现：每棵 UI 树一份（KwikRuntime 成员），经 View 基类
 * 服务槽接线（根节点 setTreeService），组件经 View::layers() 上行访问。
 *
 * 职责（只管绘制顺序 + 事件路由根；事件/模态语义留 widget 级）：
 *   1. 持有 base 视图树根 + 有序 LayerView 列表（borrowed 非拥有指针）
 *   2. drawAll(): base 绘制 → 逐层底→顶绘制
 *   3. hitTest(): 顶→底遍历 layers 再 base（事件路由根）
 *   4. 作为 EventTarget 挂到 EventRouter（setRootTarget）
 */
class LayerStack : public EventTarget {
public:
    LayerStack() = default;

    // ── base 树管理（KwikRuntime 在 init/rebuild/HMR 后注入）──
    void setBase(View *base) { base_ = base; }
    View *base() const { return base_; }

    // ── 图层注册（LayerView/Keyboard/Dropdown/DateTimePicker 调用）──
    /** 注册图层（底→顶顺序，后注册在上层 = z 序） */
    void registerLayerView(View *layer);
    /** 注销图层 */
    void unregisterLayerView(View *layer);
    /** 清空图层列表（HMR tree_.reset() 前调用，防 borrowed 指针悬空） */
    void clear();
    /** 当前图层数 */
    std::size_t layerCount() const { return layers_.size(); }
    /** 底→顶遍历各图层（清单接线：KwikRuntime 组装复合根清单用） */
    void forEachLayer(const std::function<void(View *)> &fn) {
        for (auto *l : layers_) fn(l);
    }

    // ── 帧绘制入口 ──
    /**
     * @brief 统一绘制所有层
     * @param g           图形上下文（与单树模式共用，复用层树缓存）
     * @param dirtyAccum  脏矩形累加器（保留参数，历史兼容）
     */
    void drawAll(Graphics &g, Rect *dirtyAccum);

    // ── EventTarget 实现（事件路由根）──
    EventTarget *hitTest(Point point) override;
    /** WindowResize/WindowBack/KeyAction/KeyUp 根直投转发：全局视口/系统返回/
     *  无焦点键盘事实 → base 树根（RootView 声明 onWindowResize/onBack/
     *  onKeyDown/onKeyUp 的唯一落点）。KeyAction/KeyUp 仅无焦点时由 EventRouter
     *  投根；指针/手势类事件不经此函数——走 hitTest 穿透（阶段③自行寻目标）；
     *  焦点走 FocusManager presetTarget 直投。浮层不转发——浮层根生命周期
     *  由弹层自管，且窗口尺寸/返回消费事实以 base 为准 */
    bool onEvent(const DispatchEvent &event) override {
        if (base_ && (event.type == DispatchEvent::Type::WindowResize
                      || event.type == DispatchEvent::Type::WindowBack
                      || event.type == DispatchEvent::Type::KeyAction
                      || event.type == DispatchEvent::Type::KeyUp)) {
            return base_->onEvent(event);
        }
        return false;
    }
    EventTarget *parent() const override { return nullptr; }

    /** H6 ESC 显式查询：图层顶→底逐层下探（四类浮层组件均注册为图层），
     *  base 树不参与——ESC 消费语义限定浮层 */
    EventTarget *findEscapeConsumer() override {
        for (auto it = layers_.rbegin(); it != layers_.rend(); ++it) {
            if (auto *t = (*it)->findEscapeConsumer()) return t;
        }
        return nullptr;
    }

    /** H7 Tab 导航前瞬态浮层查询：顶→底；遇模态焦点陷阱层即停（Tab 不关闭
     *  模态层，仅在其内部循环），返回最顶层 dismissOnTab 消费者（Dropdown
     *  菜单 / DateTimePicker 面板） */
    EventTarget *findTabDismissConsumer() override {
        for (auto it = layers_.rbegin(); it != layers_.rend(); ++it) {
            if ((*it)->trapsFocus()) return nullptr;    // 顶层模态弹层：Tab 不关闭
            if (auto *t = (*it)->findTabDismissConsumer()) return t;
        }
        return nullptr;
    }

    /** H7 Tab 焦序：顶层存在模态焦点陷阱（LayerView modal）时只收集该层
     *  可聚焦节点（焦点锁在弹层内）；否则 base 顺 z 序 + 各活跃图层底→顶。
     *  base 子树中的 borrowed 图层节点被 View::collectFocusables 跳过，
     *  此入口统一经 layers_ 接管，避免重复入序。 */
    void collectFocusables(std::vector<EventTarget *> &out) override {
        for (auto it = layers_.rbegin(); it != layers_.rend(); ++it) {
            if ((*it)->trapsFocus()) {
                (*it)->collectFocusables(out);
                return;
            }
        }
        if (base_) base_->collectFocusables(out);
        for (auto *layer : layers_) layer->collectFocusables(out);
    }

private:
    View *base_ = nullptr;                // base 视图树根（非拥有；实为 RootView*，按 View 接口使用）
    std::vector<View *> layers_;          // 有序图层（底→顶，borrowed 非拥有）
};

/** @brief 取组件所在树的层树（类型安全收口：void* 槽唯一 cast 点）。
 *  组件在树内（parent 链有效）时使用；根未接线返回 nullptr（防御） */
inline LayerStack *layersOf(const View *v) {
    return static_cast<LayerStack *>(v->treeService(View::kSvcLayerStack));
}

/** @brief 取组件所在树的焦点管理器（经 kSvcEventRouter 槽；根未接线返回 nullptr）
 *  弹层组件打开时 pushFocus / 关闭时 popFocus 的共用通路 */
inline FocusManager *focusManagerOf(const View *v) {
    auto *router = static_cast<EventRouter *>(v->treeService(View::kSvcEventRouter));
    return router ? &router->focusManager() : nullptr;
}
#endif // KWIK_ELEMENT_LAYER_STACK_H
