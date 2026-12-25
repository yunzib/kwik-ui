---
group: layout
status: 已完成
docsite: flex（六节：方向与间距 / justifyContent / alignItems / grow·shrink·basis / flexWrap / 组合实例）
---
# Flex — 弹性布局

子项沿主轴方向排列的一维弹性容器：justifyContent 控制主轴分布、
alignItems 控制交叉轴对齐、flexWrap 换行；子项 flexGrow / flexShrink
按**行内权重**分配剩余 / 溢出空间，flexBasis 作 grow 项起步尺寸。
支持按轴向的 columnGap / rowGap、子项级 alignSelf 覆盖与 flexBasis: "auto"。

## 容器属性

```json
{
    "direction": "\"row\" | \"column\"",          // 主轴方向 (默认 "row")
    "flexWrap": "\"nowrap\" | \"wrap\"",          // 是否换行 (默认 "nowrap")
    "gap": "number",                               // 子项间距 px (默认 0, 换行时兼作行间距)
    "columnGap": "number",                         // 列向间距（row 主轴 / column 行间；缺省回退 gap）
    "rowGap": "number",                            // 行向间距（column 主轴 / row 行间；缺省回退 gap）
    "justifyContent": "\"start\" | \"center\" | \"end\" | \"spaceBetween\" | \"spaceAround\" | \"spaceEvenly\"",
    "alignItems": "\"start\" | \"center\" | \"end\" | \"stretch\""
}
```

## 子项属性（写在子项上）

```json
{
    "flexGrow": "number",       // 行内剩余空间按权重分配 (默认 0 = 不生长)
    "flexShrink": "number",     // 行内溢出按权重收缩, 下限 0 (默认 0 = 不收缩)
    "flexBasis": "number | \"auto\"",   // 数字=主轴起步尺寸；"auto"=按显式尺寸/内容自然主轴尺寸起步
    "alignSelf": "\"auto\" | \"start\" | \"center\" | \"end\" | \"stretch\"",  // 覆盖容器 alignItems（默认 auto 继承）
    "minWidth / maxWidth / minHeight / maxHeight": "number | \"120px\"",  // 尺寸上下限 px（min 优先）
    "width / height": "number | 百分比",  // 显式尺寸 = 含 padding 总尺寸（border-box）；百分比基准 = 父 content
    "margin": "number | [四向] | 百分比"   // 参与主轴占位与交叉轴定位（百分比基准 = 父内容宽）
}
```

## 分布与对齐语义

- **justifyContent**（主轴，多行时逐行生效）：start / center / end /
  spaceBetween（首尾贴边，中间均分）/ spaceAround（每项两侧等半距）/
  spaceEvenly（所有间隔相等）
- **alignItems**（交叉轴）：start / center / end / **stretch**——
  stretch 拉伸**不覆盖子项显式写的交叉轴尺寸**（显式高/宽保留原值，按 start
  摆放）；未写交叉轴尺寸的内容自适应子项才拉伸到行区。子项可用 `alignSelf`
  单独覆盖容器 alignItems（`auto` 默认继承）
- **gap 分轴**：`columnGap` 是列方向间距（row 主轴 / column 行间），`rowGap`
  是行方向间距（column 主轴 / row 行间）；未设置的轴回退 `gap`，显式 `0` 有效
- **flexGrow / flexShrink**：按"本行"权重分配（不是全局一次）——
  剩余为正按 grow 分、为负按 shrink 收；grow 项未显式指定主轴尺寸时
  按 `flexBasis: "auto"` 从显式尺寸或内容自然主轴尺寸起步（否则从 flexBasis
  起步测量，避免基类"填满约束"把 grow 项测成整行宽）
- **absolute 脱离流**：`position:"absolute"` 子项不参与分行/弹性分配/容器自动宽高，
  按共享 out-of-flow 规则相对内容区定位（缺省轴 0、双边拉伸、显式尺寸优先、末尾叠加 x/y）；
  流式子项的 x/y 作为最终位置偏移叠加，不占主轴/交叉轴空间。

## 换行与流式布局（flexWrap）

- `flexWrap: "wrap"`：子项主轴尺寸累计超过容器剩余空间时换行，行间间距 = gap。
  每行独立计算 flexGrow 弹性分配 / justifyContent 主轴对齐 / alignItems 交叉轴对齐；
  `stretch` 的拉伸基准在换行时 = 该行行区高度（单行时 = 整个 content，与旧版一致）。
  行高 = 行内最大子项交叉尺寸；主轴无界（父自适应 INF）时不换行，退化为单行。
  未换行（nowrap 或子项总宽不超过容器）时行为与旧版完全一致。
- 配合百分比尺寸可实现流式布局（demo：test/ui/flex_wrap.js，example.exe flexwrap）。

## 运行时属性总线

容器属性 `direction / flexWrap / justifyContent / alignItems / gap / columnGap /
rowGap` 均支持 `setProp` / `getProp` / ref 运行期修改（非法值拒绝并保持原值，
修改触发重排）。

## 关联

- 同类布局：[grid.md](grid.md) · [stack.md](stack.md)
- 通用属性与数据类型格式：[View 篇（通用属性完备实例）](view.md)
