import { View, Flex, Grid, Text } from 'kwikui';

// 自动排布：子项省略 gridRow / gridColumn，默认 gridAutoFlow: "row" 依次填入
const AutoFlowGrid = Grid({ columns: 3, rows: 2, columnGap: 8, rowGap: 8, padding: 12,
    background: "#fafafa", borderRadius: 8, width: 380, height: 180 }, [
    View({ background: "#2196F3", borderRadius: 6 }),
    View({ background: "#4CAF50", borderRadius: 6 }),
    View({ background: "#FF5722", borderRadius: 6 }),
    View({ background: "#9C27B0", borderRadius: 6 }),
    View({ background: "#E91E63", borderRadius: 6 }),
    View({ background: "#00BCD4", borderRadius: 6 }),
]);

// 格内对齐：justifyItems 水平、alignItems 垂直；start/center/end 按子项测量尺寸摆放
const AlignGrid = Grid({ columns: 3, rows: 1, columnGap: 8, padding: 12,
    background: "#fafafa", borderRadius: 8, width: 380, height: 120,
    justifyItems: "center", alignItems: "center" }, [
    View({ width: 56, height: 36, background: "#2196F3", borderRadius: 6 }),
    View({ width: 72, height: 56, background: "#4CAF50", borderRadius: 6 }),
    View({ width: 40, height: 24, background: "#FF5722", borderRadius: 6 }),
]);

// 显式定位 2×3 网格
const Grid2x3 = Grid({ columns: 3, rows: 2, columnGap: 8, rowGap: 8, padding: 12,
    background: "#fafafa", borderRadius: 8, width: 380, height: 180 }, [
    View({ gridRow: 0, gridColumn: 0, background: "#2196F3", borderRadius: 6 }),
    View({ gridRow: 0, gridColumn: 1, background: "#4CAF50", borderRadius: 6 }),
    View({ gridRow: 0, gridColumn: 2, background: "#FF5722", borderRadius: 6 }),
    View({ gridRow: 1, gridColumn: 0, background: "#9C27B0", borderRadius: 6 }),
    View({ gridRow: 1, gridColumn: 1, background: "#E91E63", borderRadius: 6 }),
    View({ gridRow: 1, gridColumn: 2, background: "#00BCD4", borderRadius: 6 }),
]);

// Grid with span — 合并单元格（显式坐标，未放格子留空）
const SpanDemo = Grid({ columns: 3, rows: 2, columnGap: 8, rowGap: 8, padding: 12,
    background: "#fafafa", borderRadius: 8, width: 380, height: 180 }, [
    View({ gridRow: 0, gridColumn: 0, gridRowSpan: 2, background: "#FF9800", borderRadius: 6 }),  // 左侧占 2 行
    View({ gridRow: 0, gridColumn: 1, gridColumnSpan: 2, background: "#8BC34A", borderRadius: 6 }), // 右上占 2 列
    View({ gridRow: 1, gridColumn: 1, background: "#607D8B", borderRadius: 6 }),
    View({ gridRow: 1, gridColumn: 2, background: "#795548", borderRadius: 6 }),
]);

export default View({ width: 900, height: 600, background: "#ffffff", padding: 30, gap: 16 }, [
    Text({ text: "Grid Layout Demo", fontSize: 24, color: "#333", fontWeight: "bold" }),
    Flex({ direction: "row", gap: 20 }, [
        View({ width: 390 }, [
            Text({ text: "自动排布（gridAutoFlow: row）", fontSize: 14, color: "#999" }),
            AutoFlowGrid,
            Text({ text: "格内对齐（justifyItems / alignItems: center）", fontSize: 14, color: "#999", margin: [14, 0, 0, 0] }),
            AlignGrid,
        ]),
        View({ width: 390 }, [
            Text({ text: "显式定位 2×3 网格 (columns:3, rows:2)", fontSize: 14, color: "#999" }),
            Grid2x3,
            Text({ text: "单元格合并 — 橙色占2行, 绿色占2列", fontSize: 14, color: "#999", margin: [14, 0, 0, 0] }),
            SpanDemo,
        ]),
    ]),
]);
