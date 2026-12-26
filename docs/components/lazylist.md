---
group: layout
status: 已完成
docsite: lazylist（四节：固定模式 / 可变行高 / header·footer / 横向虚拟化）
---
# LazyList — 虚拟化滚动列表

大数据集虚拟化滚动列表。仅构建"可视窗口"内的行（视口 + 双向 overscan），
滚动时按 index 做窗口 diff：在窗行复用、出窗行 discard、缺行 buildItem，
首帧与滚动开销恒为 O(窗口)，适配千/万行数据集。行内容由
`itemBuilder(item, index)` 回调按需返回元素描述符，经解析器建立与主树同构的
C++ View（ref/[State](../2.%20State.md)/事件全部可用）。

## 专有属性

```json
{
    "items": "Array",                              // 数据数组 (与 source 二选一)
    "source": "string",                            // Native Source 名字（LazyListSource / ValueSource 根数组；配合 itemBuilder，见 docs/9 数据面）
    "itemBuilder": "(item, index) => View",        // 行内容构建回调 (必需)
    "direction": "\"vertical\" | \"horizontal\"",  // 滚动主轴 (默认 "vertical")
    "itemHeight": "number",                        // 固定行高 px (纵向, >0 启用固定模式)
    "itemWidth": "number",                         // 固定行宽 px (横向, >0 启用固定模式)
    "estimatedItemSize": "number",                 // 可变模式未实测行估计长度 px (默认 40)
    "overscan": "number",                          // 视口外预构建行数 (默认 2)
    "dividerHeight": "number",                     // 行分割线厚度 px (默认 0=不画)
    "dividerColor": "#rrggbb | @token",            // 分割线颜色 (默认透明哨兵 → 主题 divider；仅 dividerHeight>0 绘制)
    "header": "View",                              // 固定首栏（垂直在顶部 / 水平在左侧，不随滚动）
    "footer": "View",                              // 固定尾栏（垂直在底部 / 水平在右侧，不随滚动）
    "showScrollbar": "boolean",                    // 是否显示比例滚动条 (默认 true)
    "scrollbarThickness": "number",                // 滚动条粗细 px (默认 8)
    "scrollbarColor": "#rrggbb | @token",          // 滑块颜色 (默认透明哨兵 → onSurfaceVariant 半透明)
    "scrollbarTrackColor": "#rrggbb | @token",     // 轨道颜色 (默认透明=不画轨道；可 @token/字面覆盖)
    "reachEndThreshold": "number"                  // onReachEnd 触发阈值 px (默认 32)
}
```

## 滚动事件与增量刷新

```js
import { LazyList, refreshItems } from 'kwikui';

LazyList({
    id: "rows", items: rows, itemBuilder: (item, i) => Row(item),
    onScroll: (e) => {},      // 载荷同 ScrollView：{x,y,content*,viewport*}（逻辑像素）
    onReachEnd: (e) => {      // 触底一次（回滚/内容增长后重新武装）
        rows.push(...);       // 数据数组原地变更
        refreshItems("rows"); // 显式刷新：按最新 count 重开行窗（不换数据源）
    },
})
```

- `onReachEnd` 在进入末尾阈值（距可滚末端 `reachEndThreshold` px）瞬间通报一次；
  内容不足以滚动时不触发。要"贴底加载"后再滚一次即可再次触发。
- `refreshItems(id)`：`items` 数组原地 `push/splice/clear` 后调用，按最新
  `length` 重置尺寸缓存并重开行窗；滚动偏移由内部 clamp 收口。
- reconcile 路径（State 触发重建）本身会重跑窗口，原地变更同样可见；显式
  刷新用于**没有重建**的命令式路径（onReachEnd 回调里直接 push 的场景）。

## 双模式（互斥）

- **固定模式**：纵向传 `itemHeight`、横向传 `itemWidth`（>0）→ 所有行等长，
  定位 O(1)、零测量、纯前缀和。等高大数据列表首选。
- **可变模式**：未传行高/行宽 → `estimatedItemSize` 兜底 + 实测长度缓存 + 前缀和，
  窗口行逐个实测、滚过即收敛（找首行/前缀和为线性扫描，量级上千可接受）。

## 与 List / ScrollView 的分工

| 组件 | 定位 | 数据来源 | 构建/测量时机 | 节点数/内存 | 滚动条 | 适用 |
|------|------|----------|--------------|------------|--------|------|
| [List](list.md) | 自动堆叠布局 | JS 传 children (全部) | 一次性全建全测 | O(N) | 无 | 静态/少量/内容自适应高度列表 |
| LazyList | 虚拟化列表 | items + itemBuilder | 仅窗口行 | O(窗口) | 比例滚动条（主轴） | 大数据集（千/万行） |
| [ScrollView](scrollview.md) | 通用滚动视口 | JS 传 children (自由摆放) | 全建 | O(N) | 比例滚动条 | 任意可滚动内容、双轴画布 |

> 三者滚轮均经事件阶段② `applyScroll` 单次应用（路由：hitTest → 沿父链找第一个
> `scrollable()` 祖先）；disabled 容器不响应滚轮与拖拽交递。

## 实现说明

- 行节点为 `LazyListRow`（`drawnElsewhere_=true` 借根）：父级 base 循环跳过，
  其绘制/命中由 LazyList 自身在 clip+translate 内执行，杜绝未裁剪鬼影行。
- `itemBuilder` 在布局期经解析器（`ElementParser::parseNode`）建 C++ View，
  错过树级 `markAllDirty` → 行重绘前对内容子树 `markAllDirty` 保证子节点恒绘制。
- items/itemBuilder 变更走 reconcile 全量重出窗（`itemBuilder` 函数身份变化也会重建
  数据源与窗口；`applyLazyListProps` 清窗 + `setDataSource` 重建）；移除 `items` / `source`、
  命名源失配或非数组 items 时清空旧源并先按旧源解绑在窗行；children 替换豁免
  （虚拟行不可被 JS children 覆盖，非数组/缺失 children 不误清行窗口）。
- header/footer 独立于 children，纳入解绑、挂载/卸载通知、主题解析、整树标脏/
  重排清理与树服务通知；reconcile 移除或替换时旧子树先解绑再销毁。
- 数据源经 `LazyListSource` 抽象接口隔离 JS 引擎；工厂由 `kwik.bridge.bindings`
  在 `register_kwikui_module` 显式注册（非静态初始化——曾因无引用对象文件被链接器丢弃）。
- 定位边界：虚拟行槽位由数据源与窗口算法驱动，**仅支持流内**（item 根节点的
  `position:"absolute"` 不参与脱流；根节点 x/y 仅作为最终位置偏移叠加在行槽位上）；
  行内子节点正常接入统一 absolute 定位与 x/y 最终偏移。
- 通用尺寸扩展：`width` / `height` 支持显式 px 与百分比（`widthPct`/`heightPct`，基准 = 父 content），
  `minWidth` / `maxWidth` / `minHeight` / `maxHeight` 钳制视口尺寸；
  `padding` / `margin` 支持百分比字符串（基准 = 父内容宽，无界回退 0）。
- 滚动交互：滚轮 / 触摸 Pan 拖拽 / 比例滚动条（`showScrollbar`、`scrollbarThickness`、
  `scrollbarColor`、`scrollbarTrackColor`；滑块拖拽 1:1、点轨道跳转）；
  `getProp`/`setProp` 读写 `scrollX` / `scrollY`。
- 轴口径：垂直模式行宽 = 视口交叉轴宽（扣 padding 与滚动条条带），header/footer 占上下；
  水平模式行高 = 视口交叉轴高，header/footer 分别固定左/右栏，行沿 x 排列，
  `contentSize` 主轴 = header 宽 + 行总长 + footer 宽。
- 已知取舍：方向切换全量重建；header/footer 仅滚动区外固定、不随主轴滚动。

## 示例

```js
import { View, Text, Root, LazyList } from 'kwikui';

const rows = [];
for (let i = 0; i < 1000; i++) rows.push(i);

export default () => Root(
    View({ id: "root", width: 1280, height: 800 }, [
        // 固定模式：itemHeight=44 + divider + header/footer
        LazyList({
            position: "absolute", id: "fixed", width: 480, height: 620, x: 20, y: 20,
            direction: "vertical", itemHeight: 44,
            dividerHeight: 1, dividerColor: "#eeeeee",
            header: Text({ text: "列表 (1000 项)", height: 40 }),
            footer: Text({ text: "—— 到底了 ——", height: 36 }),
            items: rows,
            itemBuilder: (item, index) => View(
                { height: 44, background: index % 2 ? "#fafafa" : "#ffffff" },
                [Text({ position: "absolute", text: "第 " + index + " 行", x: 12, y: 14, fontSize: 14 })]
            )
        })
    ])
);
```

## 关联

- demo：`test/ui/lazylist.js`（`example.exe lazylist`）
- 分工对比：见上文「与 List / ScrollView 的分工」与 [list.md](list.md)、[scrollview.md](scrollview.md)
- 通用属性与数据类型格式：[View 篇（通用属性完备实例）](view.md)
