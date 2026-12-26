---
group: layout
status: 已完成
docsite: scrollview（四节：垂直视口与滚动条 / x·y 自由摆放 / 水平滚动 / 定制与命令式读写）
---
# ScrollView — 通用滚动视口

通用滚动视口（CSS `overflow:auto` 等价物）。不干预子节点布局：子节点在内容原点按 `x`/`y`
自由摆放（也支持 `position:"absolute"` 走统一 out-of-flow 定位，inset 相对内容区），
内容总尺寸按全部子节点**实际 frame** 包围盒并集计算；超出视口部分经裁剪 + 滚动偏移显示。
内置比例滚动条（拖拽 / 点轨道跳转），滚轮经事件阶段② applyScroll 单次应用。

与 List 的分工：[List](list.md) = 自动堆叠 + 单轴滚动（无滚动条）；
ScrollView = 不干预布局 + 裁剪视口 + 滚动 + 比例滚动条。

## 专有属性

```json
{
    "direction": "\"vertical\" | \"horizontal\" | \"both\"",  // 滚动方向 (默认 "vertical")
    "showScrollbar": "boolean",          // 是否显示滚动条 (默认 true)
    "scrollbarThickness": "number",      // 滚动条粗细 px (默认 8)
    "scrollbarColor": "#rrggbb | @token", // 滑块颜色 (默认透明哨兵 → onSurfaceVariant 半透明 190 alpha)
    "scrollbarTrackColor": "#rrggbb | @token", // 轨道颜色 (默认透明=不画轨道；可 @token/字面覆盖)
    "scrollStep": "number",              // 滚轮每格滚动像素 (默认 30)
    "reachEndThreshold": "number"        // onReachEnd 触发阈值 px (默认 32)
}
```

## 滚动事件（观察面）

```js
ScrollView({
    onScroll: (e) => {},      // 每次偏移变化（同位置去重）
    onReachEnd: (e) => {},    // 进入末尾阈值瞬间一次；回滚/内容增长后重新武装
    reachEndThreshold: 32,
})
```

载荷（逻辑像素）：

```js
{ x, y, contentWidth, contentHeight, viewportWidth, viewportHeight, inertia }
```

- `x`/`y` 当前滚动偏移；`content*` 内容总尺寸；`viewport*` 可视区尺寸
  （已扣 padding 与滚动条条带），`contentHeight - viewportHeight` 即可滚范围。
- `inertia=true` 表示本帧偏移变化来自惯性 fling / 回弹物理；拖拽/滚轮/命令式为 false。
- 拖拽、惯性、滚轮、滚动条、`setProp("scrollY")`/`ensureVisible` 均通报；
  布局期 clamp（内容缩短）不通报，只重新武装触底判定。
- 内容不足以滚动时不触发 `onReachEnd`；LazyList 同载荷、同语义。

## 滚动方向与测量约束

- `vertical`（默认）：宽 = 视口（有界）、高无界；仅垂直滚动条
- `horizontal`：高 = 视口（有界）、宽无界；仅水平滚动条
- `both`：双轴无界大画布；垂直 + 水平滚动条
- 子节点测量约束按方向取有界/无界轴（Vertical→宽有界高无界，Horizontal→反向，Both→双轴无界）

## 滚动条行为

- 比例滑块：长度 = 视口/内容 比例（最小 24px），仅内容溢出时显示
- 拖拽：抓取偏移 1:1 跟随（抓滑块任意位置不跳）；指针移出条带即冻结，回到条带内继续
- 拖拽中滑块颜色压暗作为按下反馈（滚动条是特殊子区域，不走组件级单态）
- 点轨道：滑块居中跳到指针处并进入拖拽
- 滚轮：win32 无水平滚轮，`horizontal` 方向滚轮回退用垂直 delta（`dx != 0 ? dx : dy`）
- 滚轮增量归一：`deltaMode` 0=Pixel（直滚像素）/ 1=Line（×`scrollStep`，平台滚轮默认）/
  2=Page（×视口页）；Win32 `WM_MOUSEHWHEEL` 右倾取负与 Wayland 同号；Wayland 同一
  `wl_pointer.frame` 的 `axis`/`axis_discrete` 聚合为一条 Scroll（离散优先）。
- `onWheel`（通用 View 槽）可观察/消费滚轮：`e={x,y,gx,gy,deltaX,deltaY,deltaMode,inertia}`；
  返回 true 阻断滚动链，false/undefined 继续由本 ScrollView 滚动。

## 属性读写与示例

- 子项自由摆放：普通子项按内容原点 + `x`/`y` 摆放；`position:"absolute"` 相对内容区
  （padding 内可用区，缺省轴 0、同轴双边拉伸、显式尺寸优先、末尾叠加 `x`/`y`），
  并计入内容包围盒；内容尺寸在执行布局后按实际 frame 刷新。
- `getProp`/`setProp` 支持 `scrollX` / `scrollY` / `direction`
- 通用尺寸：`width` / `height` 支持显式 px 与百分比（`widthPct`/`heightPct`，基准 = 父 content），
  `minWidth` / `maxWidth` / `minHeight` / `maxHeight` 钳制视口尺寸；
  `padding` / `margin` 支持百分比字符串（基准 = 父内容宽）
- disabled 容器不响应滚轮 / 拖拽交递（事件链跳过禁用节点继续上探）
- JS 示例（完整布局见 `test/ui/scrollview.js`）：

```js
ScrollView({ direction: "both", height: 330, background: "#FFFFFF", borderRadius: 12 },
    [View({ position: "absolute", width: 920, height: 500, x: 0, y: 0 }, cells)])
```

## 关联

- 分工对比：[list.md](list.md)（自动堆叠 + 单轴滚动）、[lazylist.md](lazylist.md)（虚拟化大数据列表）
- 通用属性与数据类型格式：[View 篇（通用属性完备实例）](view.md)
