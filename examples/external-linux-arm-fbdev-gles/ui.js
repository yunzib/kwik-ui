/**
 * KwiK UI · Linux ARM fbdev 兼容输出 GLES 3.0 示例界面（480×800 参考机，布局自适应）
 *
 * 验证点：fbdev（/dev/fb0）兼容输出 + GBM/EGL 离屏渲染 + 整帧拷入 framebuffer；
 * 图形后端为 vendor libmali（Mali-G52）的 OpenGL ES 3.0，不经过 Vulkan/PanVK。
 * 触摸/键盘走 evdev，点击按钮触发 State 更新。
 */
import { View, Text, Button, State, Root, Flex, Stack, ref, getWindowSize, setProp } from 'kwikui';
import { comprehensiveView } from './comprehensive.js';

const win = getWindowSize();
const winLabel = win ? (win.width + "×" + win.height) : "自适应";

const W = win ? win.width : 480;
const H = win ? win.height : 800;
const PAD = 24;
const CARD_PAD = 18;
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

// 状态行：margin 四元数组为 CSS 顺序 [top, right, bottom, left]
function row(label, value) {
    return Flex({ direction: "row", width: INNER_W, justifyContent: "spaceBetween", margin: [0, 0, 10, 0] }, [
        Text({ text: label, fontSize: 18, color: "#7C8BA1" }),
        Text({ text: value, fontSize: 18, color: "#E2E8F0" })
    ]);
}

function homeView(visible = true) {
    return View({ width: W, height: H, background: "#0B1220", padding: [24, PAD, 20, PAD], visible }, [
        // ── 标题 ──
        Text({ text: "KwiK UI · FBDev GLES", fontSize: 40, fontWeight: "bold", color: "#F8FAFC" }),
        Text({
            text: "Linux ARM · RK3566 · 裸屏 · " + winLabel,
            fontSize: 18,
            color: "#7C8BA1",
            margin: [6, 0, 16, 0]
        }),

        // ── 运行状态卡 ──
        View({ width: CARD_W, background: "#131C2E", borderRadius: 16, padding: CARD_PAD, margin: [0, 0, 12, 0] }, [
            Text({ text: "运行状态", fontSize: 21, fontWeight: "bold", color: "#E2E8F0", margin: [0, 0, 10, 0] }),
            row("显示输出", "/dev/fb0 · " + winLabel),
            row("图形后端", "OpenGL ES 3.0 · Mali-G52"),
            row("渲染运行时", "vendor libmali · GBM 离屏"),
            row("窗口后端", "fbdev（/dev/fb0）"),
            row("呈现方式", "CPU 拷贝 · 单缓冲直扫")
        ]),

        // ── 交互自检卡 ──
        View({ width: CARD_W, background: "#131C2E", borderRadius: 16, padding: CARD_PAD, margin: [0, 0, 12, 0] }, [
            Text({ text: "交互自检", fontSize: 21, fontWeight: "bold", color: "#E2E8F0", margin: [0, 0, 10, 0] }),
            Flex({ direction: "row", justifyContent: "spaceBetween", margin: [0, 0, 12, 0] }, [
                Text({ text: "点击计数", fontSize: 19, color: "#7C8BA1" }),
                Text({ text: ref(state, "count"), fontSize: 38, fontWeight: "bold", color: "#818CF8" })
            ]),
            Button({
                text: "点击 +1",
                width: INNER_W,
                height: 64,
                background: "#6366F1",
                color: "#FFFFFF",
                fontSize: 21,
                fontWeight: "medium",
                borderRadius: 12,
                pressedBackground: "#4338CA",
                pressedScale: 0.97,
                onClick: onTap
            })
        ]),

        // ── 底部跳转按钮：进入综合测试示例 ──
        Stack({
            width: CARD_W, height: 64, borderRadius: 18,
            gradient: "linear 135 #6366F1 #22D3EE",
            shadow: "0 10 24 rgba(99,102,241,0.28)",
            cursor: "pointer", margin: [0, 0, 12, 0],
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
                direction: "row", width: CARD_W, height: 64,
                alignItems: "center", justifyContent: "center", gap: 10
            }, [
                Text({ text: "进入综合测试示例", fontSize: 19, fontWeight: "bold", color: "#FFFFFF" }),
                Flex({
                    direction: "row", alignItems: "center", justifyContent: "center",
                    width: 32, height: 32, borderRadius: 16, background: "#FFFFFF2E"
                }, [Text({ text: "→", fontSize: 18, color: "#FFFFFF" })])
            ])
        ]),

        // ── 底部提示 ──
        Text({ text: ref(state, "hint"), fontSize: 15, color: "#7C8BA1" }),
        Text({
            text: "GLES 3.0 · ESSL 300 · fbdev 输出 · 触摸 / 键盘走 evdev",
            fontSize: 14,
            color: "#475569",
            margin: [4, 0, 0, 0]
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
