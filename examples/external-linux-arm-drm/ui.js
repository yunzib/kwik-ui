/**
 * KwiK UI · Linux ARM DRM 裸屏示例界面（480×800 参考机，布局自适应任意面板）
 *
 * 只依赖内置组件：View / Text / Button / Flex / State / ref / Root。
 * 与 Wayland 示例同构，但状态卡明确标注 DRM/KMS 直出，便于现场区分两套后端。
 * 触摸/键盘走 evdev（无合成器），接线后 onClick 即可用。
 */
import { View, Text, Button, State, Root, Flex, ref, getWindowSize } from 'kwikui';

// 运行时逻辑尺寸（density 模型：物理 ÷ 显示密度）；用于状态行展示，
// 也验证窗口尺寸确实跟随面板而不是固定设计稿
const win = getWindowSize();
const winLabel = win ? (win.width + "×" + win.height) : "自适应";

// 面板尺寸自适应：v1 百分比只支持 View/Flex（Button 不支持），统一按
// 运行时逻辑尺寸算数值宽度——换 1024×600/1280×800 面板自动跟随
const W = win ? win.width : 480;
const H = win ? win.height : 800;
const PAD = 24;
const CARD_PAD = 22;
const CARD_W = W - PAD * 2;
const INNER_W = CARD_W - CARD_PAD * 2;

const state = new State({
    count: 0,
    hint: "等待点击…"
});

function onTap() {
    state.count++;
    state.hint = "已点击 " + state.count + " 次";
}

// 状态行：左标签 + 右值
// 注意：margin 四元数组是 CSS 顺序 [top, right, bottom, left]（props_parser）
function row(label, value) {
    return Flex({ direction: "row", width: INNER_W, justifyContent: "spaceBetween", margin: [0, 0, 12, 0] }, [
        Text({ text: label, fontSize: 20, color: "#7C8BA1" }),
        Text({ text: value, fontSize: 20, color: "#E2E8F0" })
    ]);
}

export default () => Root(
    View({ width: W, height: H, background: "#0B1220", padding: [30, PAD, PAD, PAD] }, [
        // ── 标题 ──
        Text({ text: "KwiK UI · DRM", fontSize: 46, fontWeight: "bold", color: "#F8FAFC" }),
        Text({
            text: "Linux ARM · RK3566 · 裸屏直出 · " + winLabel,
            fontSize: 18,
            color: "#7C8BA1",
            margin: [8, 0, 28, 0]
        }),

        // ── 运行状态卡 ──
        View({ width: CARD_W, background: "#131C2E", borderRadius: 16, padding: CARD_PAD, margin: [0, 0, 20, 0] }, [
            Text({ text: "运行状态", fontSize: 23, fontWeight: "bold", color: "#E2E8F0", margin: [0, 0, 18, 0] }),
            row("显示输出", "DSI-1 · " + winLabel),
            row("图形后端", "Vulkan · PanVK"),
            row("窗口后端", "DRM/KMS（无合成器）"),
            row("呈现方式", "dma-buf 零拷贝 · 页翻转"),
            row("字体", "Noto Sans SC")
        ]),

        // ── 交互自检卡 ──
        View({ width: CARD_W, background: "#131C2E", borderRadius: 16, padding: CARD_PAD, margin: [0, 0, 20, 0] }, [
            Text({ text: "交互自检", fontSize: 23, fontWeight: "bold", color: "#E2E8F0", margin: [0, 0, 18, 0] }),
            Flex({ direction: "row", justifyContent: "spaceBetween", margin: [0, 0, 18, 0] }, [
                Text({ text: "点击计数", fontSize: 20, color: "#7C8BA1" }),
                Text({ text: ref(state, "count"), fontSize: 44, fontWeight: "bold", color: "#818CF8" })
            ]),
            Button({
                text: "点击 +1",
                width: INNER_W,
                height: 78,
                background: "#6366F1",
                color: "#FFFFFF",
                fontSize: 22,
                fontWeight: "medium",
                borderRadius: 12,
                pressedBackground: "#4338CA",
                pressedScale: 0.97,
                onClick: onTap
            })
        ]),

        // ── 底部提示 ──
        Text({ text: ref(state, "hint"), fontSize: 16, color: "#7C8BA1" }),
        Text({
            text: "触摸 / 键盘走 evdev（无合成器）",
            fontSize: 16,
            color: "#475569",
            margin: [6, 0, 0, 0]
        })
    ])
);
