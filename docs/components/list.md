---
group: layout
status: 已完成
docsite: list（四节：垂直堆叠与分割线 / 水平列表 / 固定 header·footer / 命令式滚动）
---
# List — 滚动列表

子项沿指定方向堆叠，超出容器尺寸时自动启用滚轮滚动（到边界交给外层
滚动容器）。垂直模式行宽自动拉满内容区，水平模式行高自动拉满。

## 专有属性

```json
{
    "scrollDirection": "\"vertical\" | \"horizontal\" | \"both\"",  // 滚动方向 (默认 "vertical")
    "dividerColor": "#rrggbb | @token",               // 行间分割线颜色 (默认透明哨兵 → 主题 divider；仅 dividerHeight>0 绘制)
    "dividerHeight": "number",                        // 行间分割线粗细 px (默认 0；兼作行距)
    "header": "View",                                 // 固定首栏 (属性值，滚动区外)
    "footer": "View"                                  // 固定尾栏 (属性值，滚动区外)
}
```

注意：**List 不消费 gap**——行距用 dividerHeight 或子项 margin 实现。

容器属性 `scrollDirection` / `dividerColor` / `dividerHeight` 支持 `setProp` /
`getProp` / ref 运行期修改（修改触发重排）；通用 `minWidth` / `maxWidth` /
`minHeight` / `maxHeight` 与百分比 `padding` / `margin`（基准 = 父内容宽）同样生效。

## 语义要点

- **堆叠与拉伸**：垂直模式子项宽度 = 内容区宽（高度按内容测量）；
  水平模式高度 = 内容区高。
- **分割线**：只画在相邻行之间（末行后无线），水平模式为竖线
  （宽 = dividerHeight）。
- **absolute 子项**：`position:"absolute"` 脱离流（不占行位、不参与容器自适应高度），
  由共享 out-of-flow 规则相对滚动内容原点定位（缺省轴 0、双边拉伸、显式尺寸优先、末尾叠加 x/y），
  并按实际 frame 计入滚动范围（可定位到流外再滚到可见）。
- **LazyList 边界**：虚拟行由数据源驱动，仅支持流内；行内子节点可继续使用 absolute。
- **header / footer**：各传一个元素（`header: Flex({...})`），固定在滚动
  区外不随内容滚动；内容可视高 = 容器高 − 首栏 − 尾栏。首尾栏纳入完整生命周期
  （挂载/卸载通知、BindingRegistry 解绑、主题解析、整树标脏与树服务通知）；
  reconcile 更新/移除首尾栏时旧子树解绑并触发 `onUnmount`。
- **自适应高度**：不写 height（且父无界）时高度 = 内容高 + 首尾栏 +
  padding——此时不产生内部滚动。
- **滚动**：滚轮 / 触摸板由容器自动处理（disabled 时不响应）；命令式定位经
  `setProp(id, "scrollX" / "scrollY", v)`（超界自动 clamp，传大数即贴底）。
- **命中裁剪与 pointerEvents**：子项仅在滚动内容裁剪区（扣 padding 与首尾栏）内命中，
  padding 边带/首尾栏带不穿透子项；遵循 `pointerEvents` 三态（`none` 整体放行、
  `box-none` 仅子项命中、`auto` 空白命中自身）。
- **通用尺寸**：支持 `widthPct` / `heightPct`、min/max 宽高；padding/margin 百分比按父内容宽解析。
- demo：test/ui/list.js（example.exe list）。

## 关联

- 分工对比：[scrollview.md](scrollview.md)（不干预布局 + 裁剪视口 + 比例滚动条）与
  [lazylist.md](lazylist.md)（大数据集虚拟化列表），详见后者的「与 List / ScrollView 的分工」表
- 通用属性与数据类型格式：[View 篇（通用属性完备实例）](view.md)
