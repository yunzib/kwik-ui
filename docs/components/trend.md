---
group: data
status: 已完成
---
# Trend — 实时趋势

独立扩展元素 `Trend({...})`：宿主用 C++ `TimedSeriesWriter` 从采集线程写定长时间环，
JS 只下 `series` / 显示配置；View 按公共时间窗取快照、按绘图区列宽做 min/max 降采样，
用批量三角形（min/max 带）+ SDF 胶囊线段（last 折线）绘制。支持多系列、图例（点击切换显隐）、
自动调色板与左右双 y 轴；数据驱动标脏，无 60Hz 定时器，空闲零帧。

## 专有属性（扁平 + series 数组）

```json
{
    "timeWindow": 20,              // 可见时间窗（秒，clamp 0.2..3600；右端锚定公共最新样本）
    "yMin": 0, "yMax": 100,        // 左轴量程；双缺省/非有限 = 自动量程（1/2/5×10^n 对齐）
    "y2Min": 0, "y2Max": 10,       // 右轴量程；任一系列 axis=="right" 时启用右轴（缺省自动）
    "valueFormat": "%.0f",         // 左轴 / 通用数值格式（严格 printf 浮点白名单，非法回退 "%g"）
    "rightValueFormat": "%.2f",    // 右轴数值格式（空 = 沿用 valueFormat）

    "series": [                    // 多系列配置；为空时兼容旧 source 单系列写法
        {
            "source": "sensorTrend",   // TimedSeriesSource 名字（空 = 无数据占位）
            "label": "温度 (°C)",       // 图例标签（空 = source 名 / "系列 N"）
            "color": "#4FC3F7",        // 折线色（缺省/透明 = 自动调色板；支持 #rgb/#rrggbb/[r,g,b,a]）
            "areaColor": [79, 195, 247, 46], // 面积带色（缺省 = 折线色 alpha 64）
            "lineWidth": 1.6,          // 折线宽（0/缺省 = 沿用全局 lineWidth）
            "showArea": true,          // 该系列是否绘制 min/max 面积带（同时受全局 showArea 控制）
            "visible": true,           // 显隐（图例点击切换）
            "axis": "left"             // "left"（默认）| "right"（绑定右轴）
        }
    ],

    "showLegend": true,            // 图例（有系列时显示；点击图例项切换显隐，消费 Tap）
    "legendPosition": "top",       // "top"（默认）| "bottom"；宽度不足自动换行
    "timeMode": "relative",        // "relative"（默认，相对窗口右端）| "clock"（UTC 墙钟，时间戳按 Unix epoch ns 解释）
    "smoothScroll": false,         // 60Hz 平滑滚动：CoreTimer 16ms 插值右端，追平后自停（空闲零帧）
    "showTooltip": true,           // 悬停/点击十字线 + 多系列数值 tooltip
    "enableZoomPan": true,         // 滚轮/双指缩放 + 拖动平移历史回放 + 双击回实时
    "followLatest": true,          // 跟随最新样本；false 冻结当前视窗
    "maxColumns": 0,               // 降采样列数上限（0 = 按绘图区宽度/样本数自适应，clamp 8..2048）
    "lineWidth": 1.5,              // 全局默认折线宽 px（clamp 0.5..8）
    "showArea": true,              // min/max 面积带总开关
    "showGrid": true,              // 网格线
    "showLabels": true,            // y 轴数值 + 底部相对时间刻度
    "gridDivisions": 4,            // y 轴网格目标段数（左右轴各自 nice-number，clamp 1..12）
    "labelFontSize": 0,            // 标签/图例字号（0 = 按高度自适应 9..12）
    "lineColor": [33, 150, 243, 255],   // legacy 单系列折线色（哨兵→主题 primary；可 "@token"）
    "areaColor": [33, 150, 243, 64],    // legacy 单系列面积带色（哨兵→主题 primary@64；可 "@token"）
    "gridColor": [230, 230, 230, 255],  // 网格线色（哨兵→主题 divider；可 "@token"）
    "labelColor": [120, 120, 120, 255], // 标签/图例文字色（哨兵→主题 onSurfaceVariant；可 "@token"）
    "source": "sensorTrend"        // legacy 单系列兼容（series 非空时忽略；label 回退源名）
}
```

### 多系列 / 图例 / 双轴语义

- **公共时间窗**：右端 `t1` = 所有已绑定源中最新样本时间戳（隐藏系列也参与，
  切换图例不会跳轴），左端 `t1 - timeWindow`；各系列按自身 revision 缓存窗口
  快照，只有发生更新的源才重新 `snapshotRange`。
- **多色**：系列未传 `color` 时按 `resolveThemeDefaults` 分配调色板——优先
  主题 `chartPalette`（`theme({ chartPalette: [...] })`），为空则用扩展内置 6 色
  （蓝 / 绿 / 琥珀 / 紫 / 青 / 红）；`areaColor` 缺省取折线色 alpha 64。
- **双轴**：系列 `axis:"right"` 绑定右轴；左轴用 `yMin/yMax/valueFormat`，右轴用
  `y2Min/y2Max/rightValueFormat`；两轴各自自动/显式量程与 nice-number 刻度，
  横向网格按左轴刻度绘制，右轴标签独立贴右缘；仅当存在右轴系列时绘制右轴标签。
- **图例**：顶部/底部横向排布、按宽度换行；隐藏系列色块与文字 40% 透明占位，
  点击图例项切换显隐（命中缓存来自最近一帧绘制，消费 Tap 不冒泡 `onClick`）；
  下一次 props reconcile / 主题重解析按 JS 输入恢复默认显隐。
- **格式安全**：`valueFormat` / `rightValueFormat` 仅放行单个浮点转换规格
  `%[flags][width][.precision][fFeEgGaA]`（长度 ≤16、宽/精各 ≤3 位），
  `"%s%f"` 等非法输入回退 `"%g"`，不进入 C printf。
- **legacy 兼容**：`series` 为空且 `source` 非空时合成单系列（label=source，
  颜色取 `lineColor/areaColor`，左轴），旧写法与 `sampleCount()` 语义保持。
- **平滑 60Hz 滚动（69b）**：`smoothScroll: true` 时，实时跟随用 16ms CoreTimer
  对显示右端做指数插值（τ≈75ms），取数时左侧多留 25%（至少 250ms）余量；
  持续数据写入期间逐帧平滑推进，源停止或追平 ≤1ms 后落位并清除定时器（空闲零帧）。
  大幅跳变（恢复/重启采集/切源）直接落位避免长追帧。每个源按 revision/区间覆盖
  增量取快照，未变化源不重新拷贝；折线复用共享静态 SDF 胶囊 VBO（无逐段顶点上传）。
- **十字线 / tooltip（69c）**：`showTooltip`（默认 true）悬停绘图区显示垂直十字线、
  各可见系列最近样本点白环标记与多系列数值浮层（时间 + 每行色块/系列名/格式化数值，
  自动避让边框）；HoverMove 不消费（冒泡），HoverLeave 隐藏（固定态保留）；点击绘图区
  固定/取消固定十字线（同位置 6px 内再点取消），消费 Tap。
- **缩放 / 平移 / 历史回放（69c）**：`enableZoomPan`（默认 true）
  - 滚轮（或触摸板）缩放时间窗：以指针位置为锚点（跟随实时时保持跟随；历史查看时
    保持锚点时刻不动），clamp 0.2..3600s；触摸双指 `PinchBegin/Move/End` 同语义
    （以双指中心时刻为锚点，转历史查看）。
  - 拖动平移：`PanBegin/Move/End` 横向拖动冻结跟随（`followLive_=false`）并按位移
    平移 `viewEnd`，范围限制在源环历史 `[oldest + window, latest]` 内，可回放环内历史。
  - 双击绘图区：重置缩放（恢复 prop `timeWindow`）并回到实时跟随。
  - `followLatest` prop：true→false 冻结在当前位置，false→true 恢复实时；外部也可调
    `resetViewToLive()` / `isFollowingLive()` / `effectiveTimeWindowSec()`。
  - 历史查看期间实时源通知不触发重绘/重取；恢复跟随后一次性刷新到最新窗口。
- **墙钟模式**：`timeMode: "clock"` 按 Unix epoch 纳秒解释时间戳，时间刻度显示 UTC
  `HH:MM[:SS[.mmm]]`（大窗口按需显示 `MM-DD HH:MM`），tooltip 时间同样使用墙钟格式；
  相对模式保持 `-timeWindow … 0`。宿主写时间戳时用 `system_clock` / 明确 epoch ns
  即可（默认 `steady_clock` 自动时间戳为非墙钟基准，clock 模式下会按 epoch 显示）。

## C++ 写端（TimedSeriesWriter）

```cpp
import kwik.app;
import kwik.app.runtime;    // KwikRuntime::timedSeries / TimedSeriesWriter

auto &rt = app.createRuntime(*window, cfg);
auto temperature = rt.timedSeries("sensorTrend", 4096);    // 容量固定，写满覆盖最旧
auto pressure = rt.timedSeries("pressureTrend", 4096);

// 采集线程可直接写（内部加锁，通知按名字合并）；多通道用同一时间基准即可对齐
temperature.append(tNs, 42.5);                             // 指定时间戳（须非递减）
pressure.append(tNs, 4.82);
temperature.appendBatch(values, count, t0Ns, 20'000'000);  // double* / float*，一次提交一次通知
pressure.appendBatch(pvalues, count, t0Ns, 20'000'000);
temperature.append(43.1);                                  // steady_clock 自动打点
temperature.clear();                                       // 清空（保留容量）
```

JS（多系列 + 图例 + 左/右双轴）：

```js
import { Trend } from "kwikui";

Trend({
    timeWindow: 20,
    maxColumns: 480,
    yMin: 0, yMax: 100, valueFormat: "%.0f",
    y2Min: 0, y2Max: 10, rightValueFormat: "%.2f",
    showLegend: true, legendPosition: "top",
    series: [
        { source: "sensorTrend", label: "温度 (°C)", color: "#4FC3F7",
          areaColor: [79, 195, 247, 46], lineWidth: 1.6, axis: "left" },
        { source: "pressureTrend", label: "压力 (bar)", color: "#FFB74D",
          areaColor: [255, 183, 77, 40], lineWidth: 1.6, axis: "right" },
    ],
    gridColor: "#30363d",
    labelColor: "#8b949e",
});
```

旧单系列写法（保持兼容）：

```js
Trend({
    source: "sensorTrend", timeWindow: 20,
    yMin: 0, yMax: 100, maxColumns: 480,
    lineColor: [79, 195, 247, 255], areaColor: [79, 195, 247, 46],
    valueFormat: "%.0f",
});
```

## 数据面与绘制细节

- 数据面语义（环淘汰 / `snapshotRange` / `downsampleMinMax` / `niceTimeTicks`）见
  [9. 数据面](../9.%20数据面.md)。
- `TimedSeriesSource` 继承 `SeriesSource`：同一个源也可被 `Chart({ source })` 读取
  values（忽略时间戳）；同名源类型不可混用（`rt.series` 与 `rt.timedSeries` 互斥）。
- 降采样：每个系列独立按列宽 `floor((t - t0) / (t1 - t0) * columns)` 分桶，保留每桶
  `min/max/last`；空桶保留用于断线（相邻非空列间隔 >2 空桶时断开折线），不跨间隙补带。
- 绘制：每系列正常一帧 1 条 `FillTrianglesCmd`（min/max 带）+ 每段折线 1 条
  `DrawSegmentCmd`（SDF 胶囊，与 Chart 折线 / G2D stroke 同源；圆头关节无三角条带
  断点），顶点/段数随可见列数增长而非环容量；折线复用共享静态 SDF 胶囊 VBO（无逐段
  顶点上传），不新增 `DrawCommand` 类型。图例色块走圆角矩形命令，不增加三角形命令。
- 刷新：仅 `SourceRegistry` 通知到达时按各槽 revision/区间覆盖门增量重取对应系列
  窗口并 `markDirty`；历史查看期间忽略实时通知；`timeWindow` / 缩放 / 平移变更强制
  重取；无数据时以当前时间锚点画空网格。平滑滚动定时器追平后自停，空闲零帧。
- 时间刻度：相对模式按当前窗口右端 `-timeWindow … 0` 做 1/2/5 步进对齐；
  `clock` 模式用 Unix epoch ns 的 UTC 墙钟格式化。

## 限制

- 历史回放边界 = 各 `TimedSeriesSource` 定长环当前保留的范围（更早样本已被覆盖后不可回放）。
- `timeMode: "clock"` 仅支持 UTC 显示且要求时间戳为 Unix epoch ns（不自动换算本地时区）。
- **功能边界**：Trend 只做通用时间序列显示与查看交互；示波器测量光标（双 X/双 Y、
  ΔX/1/ΔX/ΔY、单位）、触发系统、时基/采样控制、通道耦合与 V/div、自动测量、FFT、
  余辉等仪器语义属于应用层或独立 `Scope` 扩展，不进 Trend。四通道 scope 示例的
  双 X/双 Y 光标即由 `scope.js` 应用层用 `View`/`Text` 绝对定位覆盖层实现。
- 十字线为单条纵向 crosshair + 最近样本读数；未提供双游标测量/区间选择、坐标轴拖拽缩放手柄。
- 双轴以外不做每系列独立 y 缩放/偏移；不内置触发/时基等示波器语义（属应用层或
  独立 Scope 扩展）。

## 示例

- demo：`test/ui/trend.js`（`./example.exe trend`，`TrendDemo` 以 50Hz 同时写入
  `sensorTrend` 温度与 `pressureTrend` 压力，展示多系列、图例、双轴）
- 示波器界面示例：`test/ui/scope.js`（`./example.exe scope`，`ScopeDemo` 以 1kHz 等效
  采样率合成四路信号——CH1 40Hz 时钟 / CH2 15Hz PWM / CH3 60Hz 突发载波 / CH4 25Hz
  斜坡——写入 4 个定长环；Trend 四系列叠放 + 图例 + 4V 量程/8 分度网格 + 平滑滚动 /
  悬停十字线读数 / 滚轮缩放 / 拖动平移历史回放；侧栏通道卡片显隐切换、时基 −/+ 改
  `timeWindow`、Run/Stop 经 Channel 启停采集、HostState 5Hz 直写 4 通道 Vpp/RMS/频率
  自动测量；双 X/双 Y 测量光标作为**应用层覆盖组件**在 scope.js 中用 View/Text 叠加，
  不进入 Trend）
- 行为锁：`test/unit/series_probe.cpp`（数据面与数学）、`test/unit/js_tests.cpp`
  （`test_trend_extension_parse`：legacy 解析 / 刷新 / 面积带 + SDF 折线命令 /
  reconcile / 换源；`test_trend_multi_series`：多系列 / 自动调色板 / 双轴解析 /
  图例 Tap 切换 / 格式白名单回退；`test_trend_interactions_and_clock`：滚轮缩放 /
  拖动平移回放 / 双击回实时 / 十字线固定与取消 / 墙钟模式 / 平滑滚动属性 /
  followLatest 切换）

## 关联

- 四通道数据面与 Writer API：[9. 数据面](../9.%20数据面.md)
- 通用图表组件（pie/bar/line）：[chart](chart.md)
- 通用属性与数据类型格式：[View 篇（通用属性完备实例）](view.md)
