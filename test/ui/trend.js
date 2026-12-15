// 实时趋势示例：宿主 TimedSeriesWriter 50Hz 写入，JS 只下 Trend 配置。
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
    Text({ text: "Trend 实时趋势 · TimedSeriesWriter 50Hz", fontSize: 18, fontWeight: "bold", color: "#e6edf3" }),
    Text({
        text: "宿主 C++ 定长环写入，UI 按 20s 窗口快照 + 列级 min/max 降采样；JS 只下配置，空闲零帧",
        fontSize: 12, color: "#8b949e",
    }),
    Flex({ direction: "column", ...CARD, flexGrow: 1 }, [
        Text({ text: "sensorTrend · 相对时间轴（右端锚定最新样本）", fontSize: 13, color: "#58a6ff" }),
        Trend({
            id: "sensorTrendView",
            source: "sensorTrend",
            width: 1180, height: 560,
            timeWindow: 20,
            yMin: 0, yMax: 100,
            maxColumns: 480,
            lineWidth: 1.6,
            lineColor: [79, 195, 247, 255],
            areaColor: [79, 195, 247, 46],
            gridColor: "#30363d",
            labelColor: "#8b949e",
            valueFormat: "%.0f",
        }),
    ]),
    Text({
        text: "配置项：timeWindow / yMin / yMax / maxColumns / lineWidth / showArea / showGrid / showLabels / valueFormat",
        fontSize: 11, color: "#8b949e",
    }),
]));
