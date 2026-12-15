---
group: data
status: 已完成
---
# Trend — 实时趋势

独立扩展元素 `Trend({...})`：宿主用 C++ `TimedSeriesWriter` 从采集线程写定长时间环，
JS 只下 `source` 与显示配置；View 按时间窗取快照、按绘图区列宽做 min/max 降采样，
用批量三角形（min/max 带 + last 折线）绘制。数据驱动标脏，无 60Hz 定时器，空闲零帧。

## 专有属性（扁平，无子对象）

```json
{
    "source": "sensorTrend",       // TimedSeriesSource 名字（空 = 无数据空图）
    "timeWindow": 20,              // 可见时间窗（秒，clamp 0.2..3600；右端锚定最新样本）
    "yMin": 0, "yMax": 100,        // 量程；双缺省/非有限 = 自动量程（1/2/5×10^n 对齐）
    "maxColumns": 0,               // 降采样列数上限（0 = 按绘图区宽度自适应，clamp 8..2048）
    "lineWidth": 1.5,              // 折线宽 px（clamp 0.5..8）
    "showArea": true,              // 绘制每列 min/max 伤害带
    "showGrid": true,              // 网格线
    "showLabels": true,            // y 轴数值 + 底部相对时间刻度
    "gridDivisions": 4,            // y 轴网格段数（clamp 1..12）
    "labelFontSize": 0,            // 标签字号（0 = 按高度自适应 9..12）
    "lineColor": [33, 150, 243, 255],   // 折线色（默认哨兵→主题 primary；可 "@token"）
    "areaColor": [33, 150, 243, 64],    // 伤害带色（哨兵→主题 primary alpha 64；可 "@token"）
    "gridColor": [230, 230, 230, 255],  // 网格线色（哨兵→主题 divider；可 "@token"）
    "labelColor": [120, 120, 120, 255], // 文字色（哨兵→主题 onSurfaceVariant；可 "@token"）
    "valueFormat": "%g"            // y 标签格式（printf 白名单：数字/宽度/精度/小数）
}
```

## C++ 写端（TimedSeriesWriter）

```cpp
import kwik.app;
import kwik.app.runtime;    // KwikRuntime::timedSeries / TimedSeriesWriter

auto &rt = app.createRuntime(*window, cfg);
auto writer = rt.timedSeries("sensorTrend", 4096);    // 容量固定，写满覆盖最旧

// 采集线程可直接写（内部加锁，通知按名字合并）
writer.append(42.5);                                   // steady_clock 自动打时间戳（ns）
writer.append(tNs, 42.5);                              // 指定时间戳（须非递减）
writer.appendBatch(values, 100, t0Ns, 20'000'000);     // double* / float*，一次提交一次通知
writer.clear();                                        // 清空（保留容量）
```

JS：

```js
import { Trend } from "kwikui";

Trend({
    source: "sensorTrend",
    timeWindow: 20,
    yMin: 0, yMax: 100,
    maxColumns: 480,
    lineColor: [79, 195, 247, 255],
    areaColor: [79, 195, 247, 46],
    gridColor: "#30363d",
    labelColor: "#8b949e",
    valueFormat: "%.0f",
});
```

- 数据面语义（环淘汰 / `snapshotRange` / `downsampleMinMax` / `niceTimeTicks`）见
  [9. 数据面](../9.%20数据面.md)。
- `TimedSeriesSource` 继承 `SeriesSource`：同一个源也可被 `Chart({ source })` 读取
  values（忽略时间戳）；同名源类型不可混用（`rt.series` 与 `rt.timedSeries` 互斥）。
- 降采样：窗口内样本按 `floor((t - t0) / (t1 - t0) * columns)` 分桶，保留每桶
  `min/max/last`；空桶保留用于断线（相邻非空列间隔 >2 空桶时断开折线），不跨间隙补带。
- 绘制：正常一帧 1 条 `FillTrianglesCmd`（min/max 带）+ 每段折线 1 条（通常仅 1 条），
  顶点量随可见列数增长而非环容量；不持有常驻 VBO，不新增 `DrawCommand` 类型。
- 刷新：仅 `SourceRegistry` 通知到达时按 `revision` 门重取窗口并 `markDirty`；
  `timeWindow` 变更强制刷新；无数据时以当前时间锚点画空网格。

## 限制

- 单系列/视图：一个 `Trend` 绑定一个 source；多笔叠加/图例/双轴后续扩展。
- 相对时间轴：刻度为 `-20s … 0`（右端锚定最新样本时间），不依赖墙钟。
- 无平滑滚动：数据到达才重绘，不挂定时器（空闲零帧）；平滑滚动与常驻 VBO 后续。
- 无交互：触摸 crosshair/tooltip、缩放平移、历史回放尚未提供。

## 示例

- demo：`test/ui/trend.js`（`./example.exe trend`，`TrendDemo` 50Hz 写入模拟传感器）
- 行为锁：`test/unit/series_probe.cpp`（数据面与数学）、`test/unit/js_tests.cpp`
  （Trend 解析/刷新/双命令绘制/reconcile/换源）

## 关联

- 四通道数据面与 Writer API：[9. 数据面](../9.%20数据面.md)
- 通用图表组件（pie/bar/line）：[chart](chart.md)
- 通用属性与数据类型格式：[View 篇（通用属性完备实例）](view.md)
