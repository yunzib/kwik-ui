// ============================================================================
// pointer_cursor.js — pointerEvents + cursor 桌面交互演示（冒烟可跑）
//
// 左侧：透明遮罩 pointerEvents:"none" 覆盖按钮，点击穿透到下层按钮；
//       box-none 容器空白区放行、子按钮照常命中。
// 右侧：cursor 形状一览——鼠标移入各色块，指针形状随悬停链最近声明切换。
// 点击计数实时回显，验证"命中给谁"与视觉一致。
// ============================================================================
import { Root, View, Flex, Text, Button, State } from 'kwikui';

const status = new State({ hits: "点击左侧按钮观察命中目标" });

const card = (x, y, title, body) => View(
    { position: "absolute", x, y, width: 400, height: 236, background: "#ffffff", borderRadius: 10, padding: 18 },
    [
        Text({ text: title, fontSize: 15, fontWeight: "bold", color: "#191919", margin: [0, 0, 0, 12] }),
        body,
    ]
);

const cursorChip = (label, cursor, bg) => View(
    { width: 120, height: 44, margin: [0, 8, 8, 0], background: bg, borderRadius: 8, cursor },
    [Text({ position: "absolute", text: label, x: 12, y: 12, fontSize: 13, color: "#333333" })]
);

export default () => {
    const hit = (who) => { status.hits = "命中：" + who; };
    return Root(
        View({ id: "root", width: 900, height: 620, background: "#f5f5f5", padding: 16 }, [
            Text({ position: "absolute", text: "pointerEvents / cursor", x: 16, y: 12, fontSize: 16, fontWeight: "bold" }),
            Text({ position: "absolute", id: "hud", x: 16, y: 38, text: status.hits, fontSize: 13, color: "#4285F4" }),

            // ── none：透明遮罩不挡下层 ──
            card(16, 72, "pointerEvents: none（遮罩点击穿透）", View(
                { width: 364, height: 160 },
                [
                    Button({
                        position: "absolute",
                        id: "under-none", x: 0, y: 0, width: 220, height: 48, text: "下层按钮（可点击）",
                        background: "#4285F4", textColor: "#ffffff", cursor: "pointer",
                        onClick: () => hit("none 遮罩下的按钮"),
                    }),
                    View({
                        position: "absolute",
                        id: "none-overlay", x: 80, y: 20, width: 260, height: 112,
                        background: "rgba(66,133,244,0.18)", borderRadius: 8,
                        pointerEvents: "none",
                    }),
                ]
            )),

            // ── box-none：自身放行、子级照常 ──
            card(16, 324, "pointerEvents: box-none（容器空白放行）", View(
                { width: 364, height: 160, pointerEvents: "box-none", background: "#fafafa", borderRadius: 8 },
                [
                    Button({
                        position: "absolute",
                        id: "box-child", x: 20, y: 40, width: 200, height: 48, text: "子按钮（命中）",
                        background: "#34A853", textColor: "#ffffff", cursor: "pointer",
                        onClick: () => hit("box-none 子按钮"),
                    }),
                ]
            )),

            // ── cursor 形状一览 ──
            card(440, 72, "cursor（悬停查看指针形状）", Flex(
                { direction: "row", width: 364, height: 160, flexWrap: "wrap" },
                [
                    cursorChip("pointer", "pointer", "#e8f0fe"),
                    cursorChip("text", "text", "#fce8e6"),
                    cursorChip("move", "move", "#e6f4ea"),
                    cursorChip("ew-resize", "ew-resize", "#fef7e0"),
                    cursorChip("ns-resize", "ns-resize", "#f3e8fd"),
                    cursorChip("not-allowed", "not-allowed", "#f1f3f4"),
                ]
            )),
        ])
    );
};
