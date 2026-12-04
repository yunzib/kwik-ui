group: data
status: 已完成
docsite: gauge（两节：弧式仪表 value ref 绑定 / 指针模式四造型——
结构镜像 test/ui/gauge.js 动态 demo，含 State/ref 双向联动）
---
# Gauge — 仪表盘

独立扩展元素 `Gauge({...})`（自 Chart `type:"gauge"` 迁出，扁平 props）：SDF
圆环管线（fillRing，fragment 像素级圆度/渐变/端帽）绘制的弧形仪表。分层叠加：
①底槽轨道（trackColor 全扫角平头）②立体倒角（bevel：外缘高光+内缘阴影）
③阈值分段（segments 铺轨道外带，段间 1px 软边衔接）④主次刻度（minorTicks）
⑤指示弧（固定角度渐变）或指针+hub（pointer:true）⑥内置中心读数/标题。

## 专有属性（扁平，无子对象）

```json
{
    "value": "number",             // 当前值（默认 0；ref 绑定动态更新——阻尼趋近不跳变）
    "min": 0, "max": 100,          // 量程
    "startAngle": 135, "sweep": 270,          // 起始角/扫过角（度，默认缺口朝下）
    "trackRatio": 0.23, "innerRatio": 0.18,   // 轨道/指示弧带宽占 r 比例
    "outerRatio": 0.95,                       // 外缘占 r（轨道/指示弧/刻度的基准缘）
    "ticks": 10,                              // 主刻度段数（0=不画刻度）
    "labelEvery": 1,                          // 刻度值标签间隔（1=每个刻度都显示；0=不显）
    "minorTicks": 0,                          // 两主刻度之间的次刻度数（半长，细线）
    "tickInnerOffset": 6, "tickLength": 8,    // 刻度线起点距外缘 / 线长
    "tickLabelOffset": 22,                    // 刻度值标签距外缘
    "tickFontSize": 0,                        // 刻度标签字号（0=按尺寸自适应）
    "labelDecimals": -1,                      // 刻度标签小数位（-1=按值域自适应）
    "trackColor": "#E0E4EA",                  // 底槽轨道色（默认哨兵→主题 divider；可 "@token"）
    "tickColor": "#788290",                   // 刻度线色（可 "@token"）
    "labelColor": "#606A78",                  // 刻度标签色（哨兵→主题 onSurfaceVariant）
    "indicatorColor": "#2196F3",              // 指示弧起色（哨兵→主题 primary；可 "@token"）
    "indicatorColor2": "#2196F3",             // 指示弧终色（相等=单色；按值比例预混不漂移）
    "pointer": false,                         // 指针模式：⑤指示弧替换为指针+hub
    "needleStyle": "triangle",                // 指针造型: triangle/torpedo/counterweight/blade
    "needleColor": "#D32F2F",                 // 指针颜色（支持 "@token"；默认经典红）
    "hubColor": "#141E2D",                    // 中心 hub 颜色（支持 "@token"）
    "hubRadius": 0,                           // hub 半径（0=自动 0.07r）
    "needleWidth": 0,                         // 指针基准半宽（0=按造型自动）
    "needleTailRatio": 0.30,                  // counterweight 尾长占 r
    "needleBaseRatio": 0.075,                 // torpedo 底座圆半径占 r
    "needleShadow": true,                     // 指针投影（平移暗影副本，针浮于盘面）
    "bevel": true,                            // 轨道立体倒角
    "detail": true,                           // 中央数值读数（内置渲染；false 关闭）
    "detailUnit": "",                         // 单位后缀（小号字与数值同行）
    "detailFontSize": 0,                      // 读数字号（0=自动 0.16r，clamp 11..44）
    "detailDecimals": -1,                     // 读数小数位（-1=按值域自适应）
    "detailColor": "#20262E",                 // 读数色（哨兵→主题 onSurface；可 "@token"）
    "detailOffsetY": 0,                       // 读数中心 y 偏移 px（指针模式 0=自动下沉避让 hub）
    "title": "",                              // 标题（画在缺口区，盘心下方）
    "titleFontSize": 0,                       // 标题字号（0=自适应 0.085r）
    "titleColor": "#606A78",                  // 标题色（哨兵→主题 onSurfaceVariant）
    "segments": [{ "value": 60, "color": "#4CAF50" }],  // 阈值分段（铺轨道外带）
    "animate": true,                          // 阻尼动画开关（false=立即落位）
    "damping": 0.22                           // 每帧趋近比例 0..1（越大越快）
}
```

## 动态面（value 绑定 + 阻尼动画）

- `value: ref(State, "key")` 绑定——写 State 即改值：视觉值按 `damping`
  逐帧指数趋近目标（CoreTimer 绘制外驱动，收敛自停）；高频实时刷新不跳变、
  不重置动画；归零恒落 min 角（无残留）。
- 中心读数内置：`detail: true`（默认）盘心当前值 + `detailUnit` 单位同行
  （数值随阻尼动画同步走；指针模式自动下沉避让 hub，`detailOffsetY` 可覆盖）。
- `title` 标题画在缺口区（270° 表正落在下方缺口内缘），替换旧 children 叠
  文字方案；children 组合仍可用（Gauge 是 View，子组件照常叠加）。
- 主题跟随：trackColor/labelColor/titleColor/detailColor/indicatorColor 的
  默认哨兵解析为主题语义色；显式 `"@token"` 全字段支持。

## 指针造型

| needleStyle | 形态 |
| --- | --- |
| `triangle` | 细长三角 + hub 圆盘 |
| `torpedo` | 圆底梭形（一体式，无独立 hub；底座半径 needleBaseRatio，默认 0.075r） |
| `counterweight` | 配重尾针（尾部穿出 hub 后方；尾长 needleTailRatio，默认 0.30r） |
| `blade` | 宽刀片梯形 |

刻度几何：`outerRatio`（外缘，默认 0.95r）+ `tickInnerOffset`/`tickLength`/
`tickLabelOffset`（刻度线起点/长度/值标签距外缘，默认 6/8/22）可调；
`minorTicks` 次刻度（1px 半长）；标签小数位 `labelDecimals`（-1 自动：
值域 ≤10 一位小数，否则取整）。

## 示例

- demo：test/ui/gauge.js（example.exe gauge，弧式×3 动态 + 指针 4 造型并排联动）
- docsite 页：数据 → Gauge 仪表盘

## 关联

- 图表组件本体（pie/bar/line 与通用装饰属性）：[chart](chart.md)
- 独立圆环进度（非仪表盘）用 [progressring](progressring.md)
- 通用属性与数据类型格式：[View 篇（通用属性完备实例）](view.md)
