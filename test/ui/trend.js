// 实时趋势示例：宿主两个 TimedSeriesWriter 以 50Hz 写入（sensorTrend / pressureTrend），
// JS 只下多系列/双轴/图例配置；点击图例可切换对应系列显隐。
// 宿主：test/example.cpp 的 TrendDemo::setup()（./example.exe trend）
import { Root, Flex, View, Text, Trend } from 'kwikui';

const CARD = {
    padding: 12, background: "#161b22", borderRadius: 8,
    borderWidth: 1, borderColor: "#30363d", gap: 6,
};

export default () => Root(Flex({
    direction: "column", width: 1280, height: 800,
    background: "#0d1117", padding: 14, gap: 10,
}, [
    Text({ text: "Trend 实时趋势 · 双通道 50Hz · 多系列 / 图例 / 双轴", fontSize: 18, fontWeight: "bold", color: "#e6edf3" }),
    Text({
        text: "宿主 C++ 定长环写入；20s 窗口 + 列级 min/max 降采样；左轴温度 / 右轴压力，点击图例显隐，悬停十字线读数，滚轮缩放 / 拖动回放，双击回实时",
        fontSize: 12, color: "#8b949e",
    }),
    Flex({ direction: "column", ...CARD, flexGrow: 1 }, [
        Text({ text: "sensorTrend（温度 · 左轴） + pressureTrend（压力 · 右轴） · 相对时间轴", fontSize: 13, color: "#58a6ff" }),
        Trend({
            id: "sensorTrendView",
            width: 1180, height: 560,
            timeWindow: 20,
            maxColumns: 480,
            yMin: 0, yMax: 100,
            y2Min: 0, y2Max: 10,
            valueFormat: "%.0f",
            rightValueFormat: "%.2f",
            showLegend: true,
            legendPosition: "top",
            smoothScroll: true,
            showTooltip: true,
            enableZoomPan: true,
            series: [
                {
                    source: "sensorTrend", label: "温度 (°C)",
                    color: "#4FC3F7", areaColor: [79, 195, 247, 46],
                    lineWidth: 1.6, showArea: true, axis: "left",
                },
                {
                    source: "pressureTrend", label: "压力 (bar)",
                    color: "#FFB74D", areaColor: [255, 183, 77, 40],
                    lineWidth: 1.6, showArea: true, axis: "right",
                },
            ],
            gridColor: "#30363d",
            labelColor: "#8b949e",
        }),
    ]),
    Text({
        text: "配置项：series[{source,label,color,areaColor,lineWidth,showArea,visible,axis}] / showLegend / legendPosition / yMin,yMax / y2Min,y2Max / rightValueFormat",
        fontSize: 11, color: "#8b949e",
    }),
]));
