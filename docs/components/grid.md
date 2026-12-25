---
group: layout
status: 已完成
docsite: grid（六节：基础与间距 / 自动排布 / 定位与留空 / 跨行跨列 / 格内对齐 / 组合实例）
---
# Grid — 网格布局

二维网格布局：columns × rows 定义显式轨道（数字等分或
`100px` / `1fr` / `auto` / `50%` / `minmax(a,b)` 轨道列表），columnGap / rowGap
控制列间 / 行间距。子项可用 gridRow / gridColumn 显式定位，也可省略坐标按
gridAutoFlow 自动排布；gridRowSpan / gridColumnSpan 跨行跨列（占位含中间
gap），justifyItems / alignItems 控制格内对齐（默认 stretch 填满格子），
子项可用 justifySelf / alignSelf 覆盖；有界高度下 auto 行按内容、fr 行分剩余、
fixed 行定值，无显式 height 且父无界时按每行内容高自动测高。

## 容器属性

```json
{
    "columns": "number | string | array",        // 显式列数或轨道列表，如 "100px 1fr auto" / [80, "1fr"] (默认 1)
    "rows": "number | string | array",           // 显式行数或轨道列表 (默认 1)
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
    "justifySelf / alignSelf": "\"auto\" | \"start\" | \"center\" | \"end\" | \"stretch\"", // 覆盖 justifyItems / alignItems（auto 继承）
    "minWidth / maxWidth / minHeight / maxHeight": "number | \"120px\"",  // 尺寸上下限 px（min 优先）
    "margin": "number | [四向] | 百分比"       // 在格内内缩；百分比基准 = 父内容宽
}
```

## 语义要点

- **轨道尺寸**：数字 `columns` / `rows` 等价等分 `1fr` 轨道（旧语义，无界轴
  fr 回退内容高）；显式轨道支持 `100` / `100px`（固定）、`1fr`（弹性权重）、
  `auto`（按内容自然尺寸）、`50%`（容器内容区占比）、`minmax(a,b)`（min 固定/
  auto、max 固定/fr/auto）。字符串或数组传入；显式轨道不足时自动补隐性 auto 轨道。
- **轨道分配**：固定 / 百分比 / auto 先占位，fr 轨道按权重分配剩余空间；
  子项默认 stretch 填满所在格（margin 在格内内缩），也支持 start / center /
  end 按子项测量尺寸对齐；子项 `justifySelf` / `alignSelf` 优先于容器
  `justifyItems` / `alignItems`（auto 继承容器）。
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
- **自动行高**：行轨道为 auto / fr / fixed 时，有界高度（显式 height / 百分比 /
  有界父高）下 auto 行取内容高、fr 行分剩余空间、fixed 行取定值；无显式 height
  且父无界（如 ScrollView）时，容器高 = 各行内容高的包络 + rowGap + padding，
  各行按自身内容高排（跨行项不足时把缺口补给其末行，保证跨格矩形 ≥ 子项高度）；
  仅写数字 rows 时保持旧行为（有界等高均分，无界按内容高）。
- **alignItems 双语义**：Grid 的 `alignItems` 控制格内垂直对齐（默认
  stretch）；Flex 容器同名属性仍控制交叉轴对齐（默认 start），两者互不
  影响。
- **absolute 脱离流**：`position:"absolute"` 子项不占格、不参与自动排布/行高/自动宽高，
  按共享 out-of-flow 规则相对 Grid 内容区定位（缺省轴 0、双边拉伸、显式尺寸优先、末尾叠加 x/y）；
  流式子项在格内对齐结果之上叠加 x/y 最终偏移。
- demo：test/ui/grid.js（example.exe grid）。

## 运行时属性总线

容器属性 `columns / rows / gridAutoFlow / justifyItems / alignItems / columnGap /
rowGap` 均支持 `setProp` / `getProp` / ref 运行期修改（轨道字符串非法时拒绝并
保持原值，修改触发重排）。

## 关联

- 同类布局：[flex.md](flex.md) · [stack.md](stack.md)
- 通用属性与数据类型格式：[View 篇（通用属性完备实例）](view.md)
