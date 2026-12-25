---
group: base
status: 已完成
docsite: pages/view.js
---
# View — 基础容器

最基础的矩形容器，所有组件的父类。支持背景、边框、圆角、阴影、子组件嵌套。

## 属性

**无专有属性** —— 全部为下方[通用 ViewProps](#通用属性viewprops)，
所有组件继承。
以下是对通用属性在 View 上行为的关键说明（详见各小节）：

- [transform 统一变换](#transform-统一变换)
- [gradient 背景渐变](#gradient-背景渐变)
- [transitionDuration 隐式过渡](#transitionduration-隐式过渡)
- [百分比尺寸](#百分比尺寸)
- [液态玻璃（backdropBlur 系列）](#液态玻璃liquid-glassbackdropblur-系列)

## 通用属性（ViewProps）

ViewProps 是 View 的基础属性， 所有组件继承以下属性：

```json
{
    // ── 尺寸（border-box：显式值 = 含 padding 的总尺寸；null/缺省 = 自适应 = 内容 + padding）──
    "width": "number | \"50%\" | null",    // 固定宽 px / 百分比(基准=父 content) / null=自动
    "height": "number | \"50%\" | null",   // 固定高 px / 百分比(基准=父 content) / null=自动
    "minWidth / maxWidth": "number | \"120px\" | null",    // 宽度上下限 px（缺省不限；最终尺寸先 max 后 min，min 优先）
    "minHeight / maxHeight": "number | \"120px\" | null",  // 高度上下限 px（同口径）

    // ── 显示 ──
    "id": "string",                    // 全局唯一标识
    "background": "#rrggbb",           // 背景色 (默认透明, 支持 @ 主题引用)
    "gradient": "\"linear 90 #rrggbb #rrggbb\" | \"radial #rrggbb #rrggbb\" | null",  // 背景渐变 (默认 null, 存在时替代 background)
    "borderRadius": "number",          // 圆角半径 px (默认 0, 支持 @ 主题引用)
    "borderWidth": "number",           // 边框线宽 px (默认 0)
    "borderColor": "#rrggbb",          // 边框颜色（支持 @ 主题引用）
    "borderStyle": "\"solid\" | \"dashed\" | \"none\"",  // 边框样式
    "overflow": "\"visible\" | \"hidden\"",              // 子级裁剪控制：仅 hidden 裁剪到内容盒（圆角随 borderRadius）；默认 visible
    "padding": "14 | [12,8] | {top,right,bottom,left} | \"10%\"",  // 内边距；布局容器支持百分比（基准=父内容宽）
    "margin": "14 | [12,8] | {top,right,bottom,left} | \"10%\"",   // 外边距；布局容器支持百分比（基准=父内容宽）
    "visible": "boolean",              // 是否可见 (默认 true)
    "opacity": "0.0-1.0",              // 透明度 (默认 1.0)
    "pointerEvents": "\"auto\" | \"none\" | \"box-none\"",  // 指针命中 (默认 auto；见下节)
    "cursor": "\"default\" | \"pointer\" | \"text\" | \"move\" | \"ew-resize\" | \"ns-resize\" | \"not-allowed\"",  // 桌面悬停指针 (默认 default)
    "transitionDuration": "number",    // 隐式过渡时长(秒, 默认 0=关闭)
    "rotate": "number",                // 独立旋转度数(绕中心, 可 ref 绑定自动补间)
    "translateY": "number",            // 独立垂直位移 px (可 ref 绑定自动补间)
    "transform": "tx,ty,rot,scale",    // 统一变换: 位移X,位移Y,旋转度,缩放倍率 (均绕中心)
    "hover": "{ background, borderColor, shadow }",        // 通用悬停态覆盖（独立嵌套对象；颜色支持 @token）
    "pressed": "{ background, borderColor, shadow, scale }", // 通用按下态覆盖（scale 默认 1=不缩放）
    "shadow": "\"0 3px 12px rgba(0,0,0,0.4)\" | null",  // 阴影
    "backdropBlur": "number",          // 液态玻璃背板高斯模糊 σ（px, 默认 0=关闭; >0 就地模糊下层内容作底色）
    "backdropRefraction": "number",    // 液态玻璃边缘折射偏移（px, 默认 0=关闭; 边缘带按法线弯折采样原始内容）
    "backdropSpecular": "0.0-1.0",     // 液态玻璃边缘 rim 高光强度（默认 0=关闭）
    "z": "number",                     // 同级层叠优先级 (默认 0；绘制升序、命中降序，同 z 保持声明序)

    // ── 定位（所有布局容器统一，见下方「定位模型」）──
    "position": "\"relative\" | \"absolute\"",  // 定位模式 (默认 "relative")；absolute 脱离所在容器流布局
    "top": "number",                   // 绝对定位上边距 inset (-1=自动；相对直接父内容区)
    "left": "number",                  // 绝对定位左边距 inset (-1=自动)
    "right": "number",                 // 绝对定位右边距 inset (-1=自动；同轴双边且无显式尺寸 → 拉伸)
    "bottom": "number",                // 绝对定位下边距 inset (-1=自动)
    "x": "number",                     // 最终位置偏移 X（叠加在流式/绝对定位结果上，不触发脱流）
    "y": "number",                     // 最终位置偏移 Y
    "align": "string",                 // 已废弃：保留解析以兼容旧代码，不再触发布局或脱离流
    "alignSelf": "\"auto\" | \"start\" | \"center\" | \"end\" | \"stretch\"",    // 子项级交叉轴/格内垂直对齐覆盖（默认 auto 继承容器）
    "justifySelf": "\"auto\" | \"start\" | \"center\" | \"end\" | \"stretch\"",  // Grid 格内水平对齐覆盖（默认 auto 继承容器）

    // ── Flex 子项 ──
    "flexGrow": "number",              // Flex 放大因子 (默认 0)
    "flexShrink": "number",            // Flex 收缩因子 (默认 0=不收缩)
    "flexBasis": "number | \"auto\"",  // Flex 主轴基准：数字 px；"auto"=按显式尺寸/内容自然主轴尺寸起步（默认 -1 旧语义）

    // ── Grid 子项 ──
    "gridRow": "number",               // 行索引
    "gridColumn": "number",            // 列索引
    "gridRowSpan": "number",           // 跨行数 (默认 1)
    "gridColumnSpan": "number",        // 跨列数 (默认 1)

    // ── 事件 ──
    "onClick": "(e) => {}",            // 点击回调 e={x,y 相对本视图 + gx,gy 窗口坐标}
    "onLongPress": "(e) => {}",        // 长按回调（同款 x/y + gx/gy 载荷）
    "onDoubleTap": "(e) => {}",        // 双击（同目标 400ms/6px 内两击；第二击 Tap 后补发；同指针载荷）
    "onPanBegin": "(e) => {}",         // 拖动开始（按住位移超 5px 阈值；e 同上载荷 + dx/dy=0）
    "onPanMove": "(e) => {}",          // 拖动中；e.dx/e.dy=相对按下点累计位移（基点+dx/dy 即跟手）
    "onPanEnd": "(e) => {}",           // 拖动结束（抬起/捕获被夺均触发；dx/dy 为终点累计位移）
    "onPinchBegin": "(e) => {}",       // 双指缩放开始（e.scale=1、dx/dy=0，位置=基线质心）
    "onPinchMove": "(e) => {}",        // 双指缩放中（e.scale=相对起点倍率；dx/dy=质心累计位移）
    "onPinchEnd": "(e) => {}",         // 双指缩放结束（scale/dx/dy=终点累计值；取消同路收尾）
    "onRotateBegin": "(e) => {}",      // 双指旋转开始（e.rotation=0）
    "onRotateMove": "(e) => {}",       // 双指旋转中（e.rotation=累计角度°，顺时针为正；dx/dy=质心位移）
    "onRotateEnd": "(e) => {}",        // 双指旋转结束（rotation/dx/dy=终点累计值）
    "onPointerCancel": "(e) => {}",    // 原始指针取消（捕获被夺/系统取消；载荷同原始指针）
    "onWheel": "(e) => {}",            // 滚轮/触控板 e={x,y,gx,gy,deltaX,deltaY,deltaMode,inertia}；返回 true=消费
    "onHoverEnter": "() => {}",        // 鼠标进入
    "onHoverLeave": "() => {}",        // 鼠标离开
    "onChange": "(e) => {}",           // 值变更回调
    "onMount": "() => {}",             // 挂载后回调（→ [运行时与生命周期](../8.%20运行时与生命周期.md)）
    "onUnmount": "() => {}"            // 卸载前回调（→ [运行时与生命周期](../8.%20运行时与生命周期.md)）
}
```

## 定位模型

所有布局容器（View / Flex / Grid / Stack / ScrollView / Layer / List）共用同一定位语义：

- **`position`**：`"relative"`（默认）参与所在容器流布局；`"absolute"` 脱离流
  （不占流位、不参与父自动宽高），由共享 out-of-flow 定位器相对**直接父内容区**
  （padding 内可用区）定位。
- **四边 inset（`top`/`left`/`right`/`bottom`）**：仅 absolute 消费，`-1` = 自动。
  缺省轴按 0 起（内容区左上角）；只写一侧贴该侧；同轴两侧都设且该轴无显式尺寸
  （px 或百分比）→ 拉伸填满两 inset 之间；**显式尺寸优先**（写了显式尺寸只锚定不拉伸）。
- **`x` / `y`**：最终位置偏移（默认 0），叠加在流式或绝对定位结果之上；不再触发
  脱离流，也不参与父级流测量。
- **`align`**：**已废弃**。为兼容旧代码保留解析与属性名（写入不报未知属性），但不再
  触发布局或脱离流；需要居中请用 Stack（默认居中）、Flex 对齐或 `position:"absolute"`。
- 容器差异：Stack 普通子项默认双向居中；ScrollView 普通子项按内容原点 + x/y 自由
  摆放，内容总尺寸按实际 frame 包围盒计算；Layer 自由模式以 base 内容原点为基准；
  LazyList 虚拟行仅支持流内（行根节点不脱流，行内子节点支持 absolute）。
- 旧代码中「View 子项写 `x`/`y` 即绝对定位」已迁移为 `position:"absolute"` + `x`/`y`
  （或 `top`/`left`）。

```js
// absolute 定位：缺省轴从内容区左上角 0 起；四角锚定与拉伸
Stack({ width: 200, height: 120 }, [
    View({ position: "absolute", top: 10, left: 10, width: 40, height: 40 }),
    View({ position: "absolute", bottom: 10, right: 10, width: 40, height: 40 }),
    View({ position: "absolute", left: 10, right: 10, top: 60, height: 20 }),  // 水平拉伸
]);
```

> **拖拽（pan 手势）**：`onPanBegin` → `onPanMove`（多次）→ `onPanEnd` 三段
> 构成一次拖动生命周期；`e.dx/e.dy` 为相对按下点的累计位移，配合脱离流子项的
> `x`/`y` 偏移即可实现自由拖动定位（docsite View 页「拖拽交互」有完整
> 示例）。绑定即消费；未消费的 pan 事件沿祖先上溯——在容器上声明
> `onPanMove` 即可接住子级上发起的拖动。Slider/滚动条/可选文本等自带
> 拖拽语义的组件自身消费 pan，这些槽位不会触发。

> **双击 / 双指手势**：手势载荷统一为
> `{x,y,gx,gy,dx,dy,pointerId,button,scale,rotation}`（local/global 坐标双载）。
> - **DoubleTap**：同一目标 400ms 内两次 Tap 且位移 ≤6px；第二击顺序为
>   `Tap` → `DoubleTap`（单击逻辑保持），三连击不连锁；不同目标/超时重置锚。
> - **Pinch / Rotate**：双指手势（需平台多指 pointerId：Android ACTION_POINTER_* /
>   Wayland wl_touch / 鸿蒙多点 touchPoints；Win32 触摸与 DRM 多点另见待办）。
>   双指间距变化 >6px 启动 Pinch，夹角累计变化 >3° 启动 Rotate，可同时复合；
>   Begin 为起点基准（`scale=1` / `rotation=0`，位置=基线质心），Move/End 为
>   相对起点累计值，`dx/dy` 为质心累计位移；`rotation` 屏幕坐标顺时针为正。
>   双指期间抑制单指 Pan/Tap；任一指抬起或 Cancel 均补 `End` 再收尾。
>   未消费的 DoubleTap/Pinch/Rotate 事件沿祖先链冒泡，消费即止。
> - **onWheel**：`deltaMode` 0=逻辑像素 / 1=行格 / 2=页（DOM WheelEvent 同序），
>   `inertia` 标记平台动量延续；返回 `true` 消费并阻断后续可滚容器链，
>   `false`/undefined 继续滚动。子级未消费时沿祖先链上探 `onWheel`。

> **主题颜色引用**：所有颜色属性支持 `"@primary"` `"@onSurface"` 等 `@` 前缀
> 引用主题色值，详见 [6. 主题系统](../6.%20主题系统.md)。

### 数据类型格式

- EdgeInsets（外边距/内边距）：
```
// 三种格式:
14                                        // 四边相同
[12, 8]                                   // [水平, 垂直]
{ "top": 2, "right": 8, "bottom": 5, "left": 3 }  // 四边分别
```
- Color（颜色）
```
// 十六进制字符串:
"#2196F3"          // RGB
"#F5F5F5CC"        // RGBA
"transparent"       // 透明
```
- Shadow（阴影）

格式：`"offsetX offsetY blur [spread] color"`（空格分隔，spread 可省略）

| 参数 | 含义 | 取值 |
|------|------|------|
| offsetX | 水平偏移 | px；正=向右，负=向左，0=不偏移 |
| offsetY | 垂直偏移 | px；正=向下，负=向上 |
| blur | 模糊半径 | px；0=硬边，越大越柔和（可见柔带 ≈ 1.5×blur） |
| spread | 轮廓扩张（可选，默认 0） | px；正=轮廓比本体大，负=收缩（圆角随同增减） |
| color | 阴影颜色 | `#RRGGBBAA`（末两位 alpha）或 `rgba(...)` |

常用配方：

```
"0 2 8 #00000033"      // 常规悬浮：小偏移小模糊
"0 8 20 #2563EB88"     // 抬升卡片：偏移+模糊同增
"0 14 6 -7 #33415599"  // 单边（底）：offsetY 拉开距离 + 负 spread 收掉其余三边
"0 0 28 #7C3AED66"     // 四边 glow：偏移 0 + 大 blur 均匀外发光
```

单边阴影要点：`offsetY > |spread|`（否则底边也收没了），且 `|spread|` 要够大
（≈ blur 量级）才能把上/左/右三边的高斯尾压到不可见；负 spread 同时收缩
圆角（radius − |spread|，钳 0）。

## hover / pressed 交互态

`View` 基类统一维护 hovered / pressed 状态（HoverEnter/HoverLeave、PointerDown/
PointerUp/PointerCancel；PointerUp 按滚动补偿后的指针位置回收 hovered，取消/禁用
清态），并支持通用嵌套样式对象：

```json
{
    "hover": {
        "background": "#rrggbb | @token",   // 悬停背景覆盖（显式 "transparent" 也是显式值）
        "borderColor": "#rrggbb | @token",  // 悬停边框色覆盖
        "shadow": "string"                  // 悬停阴影（同 View shadow 格式）
    },
    "pressed": {
        "background": "#rrggbb | @token",
        "borderColor": "#rrggbb | @token",
        "shadow": "string",
        "scale": 0.95                       // 按下缩放（仅 pressed 生效；默认 1=不缩放）
    }
}
```

- 通用交互样式走独立嵌套对象，**不复用**子区域同名键：Dropdown / DateTimePicker /
  Expansion / TreeMenu / SpinBox / ScrollView / Keyboard 等组件已有的
  `hoverBackground` 等仍只表示各自子区域（菜单项/日历格/头行带/树行/箭头/滚动条/
  按键），互不抢占。
- 普通容器与文本输入**默认不启用** hover/pressed 视觉（默认样式为空、默认状态层
  透明）；显式声明 `hover` / `pressed` 后才产生背景/边框/阴影/缩放变化。
- 交互控件自带轻量默认反馈：Checkbox / RadioButton 低透明状态层，Switch 轨道与
  Slider 激活段色阶，Tabs 标签子区域态层，Dropdown / DateTimePicker 触发区状态层，
  Expansion 头行带（`hoverBackground` 非透明时按下再压暗）、TreeMenu 行、SpinBox
  箭头、Dropdown 菜单项与 DateTimePicker 日历格的子区域 pressed 态，以及滚动条拖拽
  中的滑块压暗；Keyboard 多键独立按下与文本选区仍按各自子区域特例处理。
- `Button` 旧 7 键（`hoverBackground` / `pressedBackground` / `pressedScale` /
  `hoverBorderColor` / `pressedBorderColor` / `hoverShadow` / `pressedShadow`）继续
  兼容并保持零回归，由 Button 并入通用交互样式（显式嵌套 `hover`/`pressed` 字段优先）。

```js
View({
    width: 120, height: 40, background: "#2563EB", borderRadius: 8,
    hover: { background: "#1D4ED8" },
    pressed: { background: "#1E3A8A", scale: 0.97 },
})
```

## overflow 裁剪控制

`overflow: "visible"`（默认）不裁剪子级：越出父 frame 的子项仍正常绘制与命中；
`overflow: "hidden"` 将子级绘制与命中裁剪到内容盒（frame 内缩 padding，圆角随
`borderRadius - padding` 内缩，CSS 同款）。旧版 `borderRadius > 0` 的隐式子树裁剪
已移除——依赖裁剪的圆角容器需显式写 `overflow: "hidden"`。

```js
View({ width: 120, height: 72, borderRadius: 12, overflow: "hidden", padding: 8 }, [
    View({ position: "absolute", x: -20, y: 0, width: 200, height: 40, background: "#2563EB" }),
])
```

## pointerEvents 指针命中

控制元素是否参与指针命中（点击 / 滚轮 / 悬停 / 焦点点击同一套 hitTest）：

| 取值 | 语义 |
|------|------|
| `"auto"`（默认） | 自身与子树正常命中 |
| `"none"` | 自身与整棵子树**完全放行**——如同不存在，命中去往更下层元素 |
| `"box-none"` | **仅自身**不命中，子节点照常命中；自身空白区放行到下层 |

典型用法：透明遮罩 / 悬浮装饰层设 `none`，不挡下层按钮与滚动；
覆盖容器的外壳设 `box-none`，让容器空白区可点到背后内容，同时保留内部子控件。

```js
// 遮罩不挡下层按钮：点击穿透到 under（test/ui/pointer_cursor.js）
View({ id: "under", position: "absolute", x: 0, y: 0, width: 220, height: 48, /* Button */ }),
View({ position: "absolute", x: 80, y: 20, width: 260, height: 112,
       background: "rgba(66,133,244,0.18)", pointerEvents: "none" }),

// 容器空白区放行、子按钮照常命中
View({ width: 364, height: 160, pointerEvents: "box-none" }, [
    Button({ position: "absolute", x: 20, y: 40, width: 200, height: 48 }),
])
```

## cursor 鼠标指针

桌面平台鼠标悬停时的指针形状；移动端无鼠标，属性被忽略。

取值：`default` / `pointer` / `text` / `move` / `ew-resize`（亦接受 `resize-h`）/
`ns-resize`（`resize-v`）/ `not-allowed`；另接受 `col-resize` → `ew-resize`、
`row-resize` → `ns-resize` 别名。

解析规则：从**悬停链最近声明**开始向上找，第一个非 `default` 的值生效；
自绘控件（Button/Slider/Input 等）未显式声明时保持 `default`，由使用方按需声明。
形状仅在**变化时**下发平台（每次移动不做冗余系统调用）。悬停链与点击命中共用
`pointerEvents` 过滤后的 hitTest，因此 `none` 层上的 `cursor` 不会生效。

```js
Button({ text: "可点击", cursor: "pointer" })        // 手型
View({ width: 120, height: 44, cursor: "move" })     // 移动十字
Input({ cursor: "text" })                            // 输入框按需声明文本光标
```

示例：`example.exe pointer_cursor`（左侧点击穿透 + 右侧各形状色块）。

## transform / opacity 作用域

通用 `transform` 与 `opacity`（以及 `disabled` 的 0.45 置灰系数）统一包裹整个
`View::encodeList` 绘制域：组件覆写 `onDraw` 自绘的文字/图形、子级与统一焦点环
一并跟随变换与透明度，各组件不再各自重复应用。父级继承绘制状态变化时整棵子树
重编，从非默认值恢复默认值（如 `opacity:1` / 恒等 transform）不会残留旧缓存矩阵。

## transform 统一变换

`transform: "tx,ty,rot,scale"` 统一变换（见通用属性表）：`translateX/translateY`
位移 px、`rotate` 旋转（**单位：度**）、`scale` 缩放倍率（默认 1.0），**均绕自身
中心**；旋转/缩放的重绘脏区按变换后包围盒（AABB）计算，**子元素随变换**、
在旋转后的局部坐标内布局与裁剪（见下方示例②）。

**字符串格式与解析**（`props_parser.cpp:128-155`）：

| 写法 | 含义 |
|------|------|
| `"0,0,0,1"` | 四段全写：位移X，位移Y，旋转(度)，缩放 |
| `"0,0,45"` / `"0,0"` | 省略 scale（=1.0）/ 连 rotate 也省（=0）——逗号段数向后兼容 |
| 只写独立属性 | `rotate` / `translateY` / `scale` 独立 prop 会被**合并进 transform** 对应字段（`props_parser.cpp:108-126`），与 `transitionDuration` 补间配合的常规写法就是独立属性（见下文 transition 节） |

数值校验：任一段为 NaN/±Inf 时**整个 transform 静默不启用**（不报错不崩溃，
`props_parser.cpp:151-154`）。

示例（摘自 `test/ui/rotate.js`，跑 `example.exe rotate`）：

```js
// 45° 旋转的圆角矩形（填充+描边均旋转）
View({ position: "absolute", x: 60, y: 60, width: 120, height: 60,
       background: "#4CAF50", borderRadius: 12,
       borderWidth: 2, borderColor: "#2E7D32",
       transform: "0,0,45,1" }),

// 负角度 + 放大复合
View({ position: "absolute", x: 300, y: 240, width: 120, height: 60,
       background: "#9C27B0", borderRadius: 8,
       transform: "0,0,-20,1.2" }),

// 90° 指针（细长矩形绕中心转）
View({ position: "absolute", x: 300, y: 100, width: 100, height: 10,
       background: "#FF5722", borderRadius: 5,
       transform: "0,0,90,1" }),

// ② 旋转 30° 的卡片 + 子元素（子元素跟转、在旋转后的局部坐标内布局裁剪）
View({ position: "absolute", x: 60, y: 200, width: 160, height: 100,
       background: "#2196F3", borderRadius: 16,
       transform: "0,0,30,1" }, [
    View({ width: 80, height: 40, background: "#FFEB3B", borderRadius: 8,
           margin: [20, 20, 0, 0] }),
]),
```

## gradient 背景渐变

`gradient` 背景渐变（见通用属性表）：linear 沿角度渐变（0°=向上、90°=向右、
180°=向下，默认 180）、radial 中心辐射至矩形对角线顶点（cover），
均为两色（color0 → color1，支持 #rrggbb）。

**语法 token 契约**（`color_parser.cpp:149-171` parseGradient）：

| 写法 | 含义 |
|------|------|
| `"linear <角度> <色0> <色1>"` | linear：角度为度数；角度字段非法/非数字时**回退 180（向下）** |
| `"radial <色0> <色1>"` | radial：径向两色 |
| 空串 / 段数不足 | 渐变不启用（按 null 处理，不报错） |

组合行为：

- **圆角裁剪**：borderRadius 对渐变同样裁剪，渐变坐标处于组件本地坐标系，
  随 rotate/scale 变换一致（demo ⑤ 与 transform 同帧共存）
- ⚠ **仅基础 View 生效**（Button 等自绘背景组件不适用，见 [button](button.md)）
- 存在时替代 `background`

示例（摘自 `test/ui/gradient.js`，跑 `example.exe gradient`）：

```js
// ① 水平渐变（90°=向右）
View({ position: "absolute", x: 40, y: 40, width: 200, height: 80, borderRadius: 8,
       gradient: "linear 90 #ff6b6b #ffd93d" }),

// ③ 斜向渐变（45°）+ 大圆角
View({ position: "absolute", x: 40, y: 160, width: 200, height: 100, borderRadius: 16,
       gradient: "linear 45 #43e97b #38f9d7" }),

// ④ 径向渐变（中心→边缘 cover）
View({ position: "absolute", x: 280, y: 160, width: 200, height: 100, borderRadius: 12,
       gradient: "radial #f093fb #f5576c" }),

// ⑤ 渐变 + 边框 + 旋转组合
View({ position: "absolute", x: 40, y: 300, width: 180, height: 70, borderRadius: 10,
       borderWidth: 2, borderColor: "#333",
       transform: "0,0,15,1",
       gradient: "linear 90 #a18cd1 #fbc2eb" }),
```

## transitionDuration 隐式过渡

`transitionDuration` 隐式过渡（默认 0=关闭）：ref(state,key) 绑定的视觉属性
被状态增量更新时自动补间，时长 = transitionDuration 秒，缓动默认 Ease（平滑减速）。

| 约束 | 说明 |
|---|---|
| id 要求 | view 必须有非空 id |
| 可补间类型 | double / Color / EdgeInsets（background/opacity/rotate/translateY/scale 等） |
| 直接跳变 | 布局属性（width/height/padding/margin）与 bool/int/Transform |
| 中途更新 | 过渡中再次更新从当前插值位置平滑续插 |
| 触发条件 | 仅 ref 绑定触发（setProp 命令式与初始解析不触发） |
| 并存关系 | 与 animate() 显式动画并存（见 [动画系统](../5.%20动画系统.md)） |

示例（摘自 `test/ui/transition.js`，跑 `example.exe transition`；
独立 rotate/translateY 属性 + ref 绑定是补间的标准用法）：

```js
const state = new State({ bg: "#4facfe", rot: 0, ty: 0 });

// 有 transitionDuration → 状态变化时背景/旋转/位移自动补间 0.5s
View({
    id: "card", position: "absolute", x: 80, y: 140, width: 240, height: 140, borderRadius: 12,
    background: ref(state, "bg"),
    rotate:     ref(state, "rot"),
    translateY: ref(state, "ty"),
    transitionDuration: 0.5,
    onClick: () => {
        state.bg  = state.bg  === "#4facfe" ? "#ff6b6b" : "#4facfe";
        state.rot = state.rot === 0 ? 12 : 0;
        state.ty  = state.ty  === 0 ? 20 : 0;
    },
})

// 同用法的对照卡：不设 transitionDuration → 同样的 ref 更新直接跳变
```

## 百分比尺寸

`width / height: "50%"` = 父容器 content 尺寸（padding 内可用区域）的百分比。

- 父容器尺寸有界（固定宽/高或 tight 约束）才解析；父为自适应（无界约束）时
  百分比回退为内容自适应（CSS 同款，不报错）
- 布局容器（View / Flex / Grid / Stack / List / ScrollView / LazyList / Layer）的
  `margin` / `padding` 支持百分比字符串（单值/数组/对象任一侧均可写 `"10%"`），
  四边均以**父内容宽**为基准（CSS containing block 口径），无界父回退 0
- `minWidth` / `maxWidth` / `minHeight` / `maxHeight` 为 px 上下限（不支持百分比），
  对显式尺寸与内容自适应结果统一钳制（`min` 与 `max` 冲突时 `min` 优先）

示例（摘自 `test/ui/flex_wrap.js`，跑 `example.exe flexwrap`；
百分比常与 flexWrap 折行配合做流式布局）：

```js
// 容器宽 100%，子项 45%×5 自动折两行
Flex({ flexWrap: "wrap", gap: 10, padding: 16,
       width: "100%", background: "#fafafa", borderRadius: 8 }, [
    View({ width: "45%", height: 60, background: "#2196F3", borderRadius: 8 }),
    View({ width: "45%", height: 60, background: "#4CAF50", borderRadius: 8 }),
    View({ width: "45%", height: 60, background: "#FF5722", borderRadius: 8 }),
    // … 共 5 个 → 45%×2 + gap 折出第二行
])

// 混排：固定 px 与百分比同一行共存
Flex({ flexWrap: "wrap", gap: 8, padding: 16 }, [
    View({ width: 120,  height: 50, background: "#607D8B", borderRadius: 8 }),  // 固定 px
    View({ width: "30%", height: 50, background: "#03A9F4", borderRadius: 8 }), // 百分比
    View({ width: "60%", height: 50, background: "#795548", borderRadius: 8 }),
])
```

## 液态玻璃（Liquid Glass，backdropBlur 系列）

任意元素设置 `backdropBlur > 0` 即启用：绘制该元素时，就地把**绘制序在它之前**
的下层内容捕获、降采样（1/4）并做分离高斯模糊，作为元素底板合成回来——即
"毛玻璃"背板。三个属性均支持 setProperty / animate() / readProperty。

- `backdropBlur: number` — 高斯 σ，**像素**（逻辑 px，随渲染缩放换算），默认 0=关闭
  （零成本路径）。语义即"屏幕上的实际模糊量"：20 ≈ 20px 视觉模糊。封顶 64。
- `backdropRefraction: number` — 液态玻璃边缘折射偏移 px（默认 0=关闭）。合成
  shader 以圆角 SDF 边缘带构造法线，越靠边缘越向内弯折采样**未模糊**的原始内容，
  产生 Apple Liquid Glass 式的边缘翘曲。实际值会被 clamp 到 blur 外扩余量（3σ）内。
- `backdropSpecular: 0.0-1.0` — 边缘 rim 高光强度（默认 0=关闭），带左上受光偏置。

> ⚠ `backdropRefraction` / `backdropSpecular` 为 `backdropBlur` 的修饰项：
> 仅在 `backdropBlur > 0` 时生效，单独设置无效果（零路径直接跳过）。

用法要点：

- **着色/增亮**：不设单独 tint，沿用半透明 `background`（如 `#FFFFFF20`）叠在
  玻璃上；`gradient` 同样生效。
- **圆角**：玻璃形状跟随 `borderRadius`（圆角 SDF 蒙版），边缘干净无外扩光晕。
- **背板语义**：玻璃看到的是"绘制它之前"的画布内容——自身背景/边框/子组件
  绘制在玻璃之上；同级更早绘制的元素、父级背景都在玻璃之内。
- **裁剪兼容**：玻璃在圆角容器（stencil/scissor 裁剪）内正常显示，捕获域自动
  与裁剪区求交。
- **变换兼容**：translate/rotate/scale 下合成按世界坐标映射捕获纹理，不错位。
- **性能**：每个玻璃元素每帧 1 次 pass 中断 + 2 次全屏模糊（1/4 分辨率，成本很低）；
  玻璃存在期间引擎按全量重绘策略保证背板新鲜（正确性优先，v2 再做逐层缓存）。
  同帧多个玻璃元素成本线性叠加。

**综合示例**（`example.exe glass` 同款写法）：

```js
View({
    position: "absolute", x: 40, y: 40, width: 320, height: 200, borderRadius: 18,
    background: '#FFFFFF14',                       // 半透着色
    backdropBlur: 18,                              // 毛玻璃
    backdropRefraction: 12, backdropSpecular: 0.5, // + 液态玻璃边缘
})
```

## 关联

- 相关 demo：本篇各节示例均可在内置示例直接跑
  （`example.exe rotate / gradient / transition / flexwrap / glass`）
- 布局容器对尺寸模型的整体约定：[7. 布局系统](../7.%20布局系统.md)
- 隐式过渡与显式动画分工：[动画系统](../5.%20动画系统.md)
