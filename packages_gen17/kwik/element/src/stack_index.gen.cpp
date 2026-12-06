// ============================================================================
// stack_index.cpp — StackIndex 按索引切换的面板容器实现
//
// 只显示 index 指向的一个子面板 (参照 Tabs 内容面板模式):
//   - 非活跃面板保持空 frame, 不参与布局/绘制/命中
//   - setIndex 手动 measure+layout 新面板 (框架 requestLayout 不被主循环消费)
// ============================================================================

// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>


#include "kwik/element/stack_index.h"

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"
#include "kwik/core/log.h"

#include "kwik/std_umbrella.h"

// ============================================================================
// onMeasure — 尺寸跟随选中面板
// ============================================================================
Size StackIndex::onMeasure(Constraints constraints) {
    // 越界/无有效面板 → 坍缩为显式尺寸或 0, 不占布局空间
    int idx = activeChild_();
    if (idx < 0) { return constraints.constrain(Size{props.width.value_or(0), props.height.value_or(0)}); }
    // 有选中面板 → 尺寸跟随该面板内容 (决策 A)
    float w = props.width.value_or(constraints.maxWidth);
    float h = props.height.value_or(constraints.maxHeight);
    Size cs = children[idx]->measure(Constraints::loose(Size{w, h}));
    if (!props.width) w = cs.width + props.padding.horizontal();
    if (!props.height) h = cs.height + props.padding.vertical();
    return constraints.constrain(Size{w, h});
}

// ============================================================================
// onLayout — 仅布局选中面板, 其余保持空 frame
// ============================================================================
void StackIndex::onLayout() {
    int idx = activeChild_();
    Rect area{frame.x + props.padding.left, frame.y + props.padding.top, frame.width - props.padding.horizontal(),
              frame.height - props.padding.vertical()};
    for (std::size_t i = 0; i < children.size(); ++i) {
        // 选中面板铺满内容区; 非活跃面板空 frame (0,0,0,0) → 不参与绘制/命中
        children[i]->layout(static_cast<int>(i) == idx ? area : Rect{0, 0, 0, 0});
    }
}

// ============================================================================
// onDraw — 仅绘制选中面板, 裁剪防止内容溢出容器
//
// 不得调用 View::onDraw：其子级迭代会把全部面板当普通兄弟遍历，
// 非活跃面板根 frame 为空但子树坐标有效（窗口原点系），启动全脏帧会被
// 无裁剪画出 → 内容压到 SideNav 等区域上（幽灵绘制泄漏）。
// 这里在装饰域内只画自身装饰层，再单独裁剪呈现活动面板。
// drawSelfContent 已无 save（纯装饰应用）——本函数仅需管理自己的裁剪配对。
// ============================================================================
void StackIndex::onDraw(Graphics &graphics) {
    graphics.save();              // 装饰域：本函数自平衡
    drawSelfContent(graphics);    // 纯装饰应用（零状态操作）

    int idx = activeChild_();
    if (idx < 0) {
        graphics.restore();       // 收装饰域
        return;
    }

    graphics.save();              // 面板裁剪域
    graphics.clipRoundedRect(frame, props.borderRadius);
    children[idx]->draw(graphics);
    graphics.restore();           // 弹面板裁剪
    graphics.restore();           // 收装饰域
}

// ============================================================================
// setIndex — 切换面板 + 立即 measure/layout + 触发 onChange
// ============================================================================
void StackIndex::setIndex(int index) {
    if (index == sp_.index) return;
    sp_.index = index;
    int idx = activeChild_();
    if (idx >= 0) {
        // 新面板可能从未参与测量（启动只测 index 指向的面板）
        children[static_cast<std::size_t>(idx)]->measure(Constraints::loose(Size{frame.width, frame.height}));
        onLayout();    // 立即交换各面板 frame；固定尺寸下框架布局门(moved||childChanged, view.cpp:51)不会触发
    }
    markDirty();
    requestLayout();    // 常规通道保留：下一帧全树校准
    if (handlers.onChange) { handlers.onChange(ChangeArgs{TypedProp{}, sp_.index}); }
}

// ============================================================================
// applyStackIndexProps — reconcile 增量同步（同 SpinBox/Dropdown 的受控回写门）
// ============================================================================
void StackIndex::applyStackIndexProps(StackIndexProps sp) {
    // index 门控：本次解析值与上轮相同 = rebuild 未声明新 index（onChange/getProp
    // 回显写 State、无关 State 变更等触发 rebuild 的常见路径）→ 保留命令式
    // 运行值。门控缺失时声明式初值（JS 字面量 index:0）在每次 reconcile 强制
    // 接管：setProp 切到 B → onChange 写 State → rebuild 立刻弹回 A，命令式
    // 通路形同虚设（docsite stackindex "命令式读写" 演示即此症状）
    bool indexFresh = (sp.index != lastParsedIndex_);
    lastParsedIndex_ = sp.index;
    int runtime = sp_.index;    // 命令式运行值（setProp/setIndex 写入；须在覆盖前捕获）
    sp_ = std::move(sp);
    if (!indexFresh || sp_.index == runtime) {
        sp_.index = runtime;    // 未声明新值：恢复运行值（同 SpinBox）；解析值即运行值：还原无变化
        return;
    }
    // 声明式 index 实际变更 → 切换：measure 新面板（此前可能从未参与测量）+
    // 立即 layout（与 setIndex 同理由，框架布局门不必然触发）；不发 onChange
    // ——非用户操作，State 源已持有同一值（回声链由 State 端自行闭环）
    int idx = activeChild_();
    if (idx >= 0) {
        children[static_cast<std::size_t>(idx)]->measure(Constraints::loose(Size{frame.width, frame.height}));
        onLayout();    // 立即交换各面板 frame
    }
    markDirty();
    requestLayout();    // 常规通道保留：下一帧全树校准
}

// ============================================================================
// getProperty / setProperty — getProp("sid","index") / setProp("sid","index",n)
// ============================================================================
std::string StackIndex::getProperty(const char *name) const {
    if (strcmp(name, "index") == 0) { return std::to_string(sp_.index); }
    return View::getProperty(name);
}

// ============================================================================
// setPropertyTyped — 属性写入唯一入口（index）
// ============================================================================
bool StackIndex::setPropertyTyped(const char *name, const TypedProp &value) {
	if (strcmp(name, "index") == 0) {
		auto v = typedToFloat(value);     // int64/double/数字串均可
		if (!v) { return false; }
		setIndex(static_cast<int>(*v));
		return true;
	}
	return View::setPropertyTyped(name, value);
}
