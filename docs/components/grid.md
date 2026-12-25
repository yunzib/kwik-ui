---
group: layout
status: 已完成
docsite: grid（六节：基础与间距 / 自动排布 / 定位与留空 / 跨行跨列 / 格内对齐 / 组合实例）
---
# Grid — 网格布局

二维网格布局：columns × rows 定义显式轨道，内容区按有效列数均分列宽；
columnGap / rowGap 控制列间 / 行间距。子项可用 gridRow / gridColumn 显式
定位，也可省略坐标按 gridAutoFlow 自动排布；gridRowSpan / gridColumnSpan
跨行跨列（占位含中间 gap），justifyItems / alignItems 控制格内对齐（默认
stretch 填满格子），无显式 height 且父无界时按每行内容高自动测高。

## 容器属性

```json
{
    "columns": "number",                         // 显式列数 (默认 1)
    "rows": "number",                            // 显式行数 (默认 1)
    "columnGap": "number",                       // 列间距 px (默认 0)
    "rowGap": "number",                          // 行间距 px (默认 0)
    "gridAutoFlow": "\"row\" | \"column\" | \"row dense\" | \"column dense\"", // 自动排布方向 (默认 "row")
    "justifyItems": "\"start\" | \"center\" | \"end\" | \"stretch\"",          // 格内水平对齐 (默认 "stretch")
    "alignItems": "\"start\" | \"center\" | \"end\" | \"stretch\"",           // 格内垂直对齐 (默认 "stretch")
    "width / height": "number | 百分比"           // 显式尺寸；不写 height 且父无界时按行内容包络测高
}
```

## 子项属性（写在子项上）

```json
{
    "gridRow / gridColumn": "number",          // 从 0 起的显式坐标；省略/负数 = auto 自动排布
    "gridRowSpan / gridColumnSpan": "number",  // 跨行 / 跨列数 (默认 1，占位含中间 gap)
    "margin": "number | [四向]"                // 在格内内缩
}
```

## 语义要点

- **单元格均分**：列宽按有效列数均分（含隐式扩出的列）；显式高度或有界
  父高时各行等高均分。子项默认 stretch 填满所在格（margin 在格内内缩），
  也支持 start / center / end 按子项测量尺寸对齐。
- **自动排布**：未写坐标（或坐标 < 0）的可见子项按 gridAutoFlow 放置：
  `row` 从左到右填满 columns 后换下一行（行数可按需扩展）；`column` 从上到
  下填满 rows 后换下一列（列数可按需扩展）。`row dense` / `column dense`
  对每个自动项从 (0,0) 回扫，优先回填前面留下的空洞；sparse 模式游标只向
  前推进。仅写 gridRow 或仅写 gridColumn 的项在锁定轴定位，另一轴扫首个
  空位，显式轨道占满时沿自动轴扩出隐式轨道。
- **显式定位与越界夹紧**：gridRow / gridColumn 从 0 起，双坐标显式项优先
  占格（0 是有效坐标，不会被当成 auto）；越界坐标夹紧到末行 / 末列，span
  夹紧到剩余轨道（不会溢出显式网格）。全部子项都写坐标时，未放置的格子
  保持留空。
- **span 占位含 gap**：跨行 / 跨列项按完整矩形占位，自动排布会跳过其占用
  的每个格子；占位尺寸 = 格子尺寸 × span + 中间的 gap。
- **自动行高**：无显式 height 且父无界（如 ScrollView）时，容器高 = 各行
  内容高的包络 + rowGap + padding，各行按自身内容高排（跨行项不足时把缺口
  补给其末行，保证跨格矩形 ≥ 子项高度）；显式 height / 百分比或有界父高
  时保持各行等高均分。
- **alignItems 双语义**：Grid 的 `alignItems` 控制格内垂直对齐（默认
  stretch）；Flex 容器同名属性仍控制交叉轴对齐（默认 start），两者互不
  影响。
- **absolute 脱离流**：`position:"absolute"` 子项不占格、不参与自动排布/行高/自动宽高，
  按共享 out-of-flow 规则相对 Grid 内容区定位（缺省轴 0、双边拉伸、显式尺寸优先、末尾叠加 x/y）；
  流式子项在格内对齐结果之上叠加 x/y 最终偏移。
- demo：test/ui/grid.js（example.exe grid）。

## 关联

- 同类布局：[flex.md](flex.md) · [stack.md](stack.md)
- 通用属性与数据类型格式：[View 篇（通用属性完备实例）](view.md)
