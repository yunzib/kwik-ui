/**
 * KwiK UI · Linux ARM 嵌入式 GLES 3.0 示例界面（480×800 参考机，布局自适应）
 *
 * 验证点：Wayland + libdecor 原生窗口、OpenGL ES 3.0 渲染后端（ESSL 300）、
 * 圆角/渐变/阴影、中文文本、State 双向绑定与触摸点击。
 * 图形后端固定为 vendor libmali（Mali-G52）的 EGL/GLES，不经过 Vulkan/PanVK。
 */
import { View, Text, Button, State, Root, Flex, Stack, ref, getWindowSize, setProp } from 'kwikui';
import { comprehensiveView } from './comprehensive.js';

const win = getWindowSize();
const winLabel = win ? (win.width + "×" + win.height) : "自适应";

const W = win ? win.width : 480;
const H = win ? win.height : 800;
const PAD = 24;
const CARD_PAD = 16;
const CARD_W = W - PAD * 2;
const INNER_W = CARD_W - CARD_PAD * 2;

const state = new State({
    count: 0,
    hint: "等待点击…",
    page: "home"
});

function onTap() {
    state.count++;
    state.hint = "已点击 " + state.count + " 次";
}

// 状态行：左标签 + 右值（margin 四元数组为 CSS 顺序 [top, right, bottom, left]）
function row(label, value) {
    return Flex({ direction: "row", width: INNER_W, justifyContent: "spaceBetween", margin: [0, 0, 10, 0] }, [
        Text({ text: label, fontSize: 17, color: "#7C8BA1" }),
        Text({ text: value, fontSize: 17, color: "#E2E8F0" })
    ]);
}

function homeView(visible = true) {
    return View({ width: W, height: H, background: "#0B1220", padding: [22, PAD, 18, PAD], visible }, [
        // ── 标题 ──
        Text({ text: "KwiK UI · GLES", fontSize: 41, fontWeight: "bold", color: "#F8FAFC" }),
        Text({
            text: "Linux ARM · RK3566 · " + winLabel,
            fontSize: 17,
            color: "#7C8BA1",
            margin: [5, 0, 14, 0]
        }),

        // ── 运行状态卡：GLES 3.0 / vendor libmali / Wayland ──
        View({ width: CARD_W, background: "#131C2E", borderRadius: 16, padding: CARD_PAD, margin: [0, 0, 12, 0] }, [
            Text({ text: "运行状态", fontSize: 20, fontWeight: "bold", color: "#E2E8F0", margin: [0, 0, 8, 0] }),
            // 渐变条：验证 GLES 线性渐变 + 圆角 AA
            View({
                width: INNER_W,
                height: 8,
                borderRadius: 4,
                gradient: "linear 45 #6366F1 #22D3EE",
                margin: [0, 0, 10, 0]
            }),
            row("显示输出", "DSI-1 · " + winLabel),
            row("图形后端", "OpenGL ES 3.0 · Mali-G52"),
            row("EGL 运行时", "vendor libmali"),
            row("窗口后端", "Wayland + libdecor")
        ]),

        // ── 交互自检卡 ──
        View({ width: CARD_W, background: "#131C2E", borderRadius: 16, padding: CARD_PAD, margin: [0, 0, 12, 0] }, [
            Text({ text: "交互自检", fontSize: 20, fontWeight: "bold", color: "#E2E8F0", margin: [0, 0, 8, 0] }),
            Flex({ direction: "row", justifyContent: "spaceBetween", margin: [0, 0, 10, 0] }, [
                Text({ text: "点击计数", fontSize: 18, color: "#7C8BA1" }),
                Text({ text: ref(state, "count"), fontSize: 36, fontWeight: "bold", color: "#818CF8" })
            ]),
            Button({
                text: "点击 +1",
                width: INNER_W,
                height: 60,
                background: "#6366F1",
                color: "#FFFFFF",
                fontSize: 20,
                fontWeight: "medium",
                borderRadius: 12,
                pressedBackground: "#4338CA",
                pressedScale: 0.97,
                onClick: onTap
            })
        ]),

        // ── 底部跳转按钮：进入综合测试示例 ──
        Stack({
            width: CARD_W, height: 62, borderRadius: 18,
            gradient: "linear 135 #6366F1 #22D3EE",
            shadow: "0 10 24 rgba(99,102,241,0.28)",
            cursor: "pointer", margin: [0, 0, 10, 0],
            onClick: () => {
                // 每次进入综合测试页回到顶部（首页/综合页常驻 Stack，需显式复位滚动）
                setProp("compScroll", "scrollY", "0");
                state.page = "test";
            }
        }, [
            View({
                position: "absolute", x: CARD_W - 58, y: -26,
                width: 96, height: 96, borderRadius: 48, background: "#FFFFFF1F"
            }),
            Flex({
                direction: "row", width: CARD_W, height: 62,
                alignItems: "center", justifyContent: "center", gap: 10
            }, [
                Text({ text: "进入综合测试示例", fontSize: 18, fontWeight: "bold", color: "#FFFFFF" }),
                Flex({
                    direction: "row", alignItems: "center", justifyContent: "center",
                    width: 30, height: 30, borderRadius: 15, background: "#FFFFFF2E"
                }, [Text({ text: "→", fontSize: 17, color: "#FFFFFF" })])
            ])
        ]),

        // ── 底部提示 ──
        Text({ text: ref(state, "hint"), fontSize: 14, color: "#7C8BA1" }),
        Text({
            text: "GLES 3.0 · ESSL 300 · 触摸 / 键盘 / 鼠标均可操作",
            fontSize: 13,
            color: "#475569",
            margin: [3, 0, 0, 0]
        })
    ]);
}

export default () => Root(
    // 首页与综合测试页常驻 Stack，用 visible 切换：避免整棵树销毁重建时
    // 旧绘制清单引用已释放节点（返回闪退），也避免 StackIndex 隐藏页被扣成
    // 0 尺寸布局导致返回后卡片内行文本丢失。
    Stack({ id: "pageStack", width: W, height: H, background: "#0B1220" }, [
        homeView(state.page !== "test"),
        comprehensiveView(() => { state.page = "home"; }, state.page === "test")
    ])
);
