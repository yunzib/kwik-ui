// 四通道数据面演示：HostState / Native Source / C++ setProp / Channel
// 宿主：test/example.cpp 的 DataPlaneDemo::setup()（./example.exe dataplane）
//
// 约定：
//   - HostState 的 5 个 key 都绑定 dataOnly，C++ 直写不触发 reconcile；
//   - Native Source 的数据由 C++ Writer 写，JS 只传 source 名字/配置；
//   - setProp 目标只由 C++ 写（id 在 JS 侧声明），页面不重建故不会被覆盖；
//   - Channel 只走命令/事件，结果写回 State 的 dataOnly key。
import {
    Flex, View, Text, Button, Checkbox, ProgressBar, State, HostState, ref,
    channel, Chart, Table, LazyList, getSourceSnapshot,
} from 'kwikui';

// ── 通道 1：HostState（宿主直写顶层标量）────────────────────────────
// 模块顶层创建：HMR 后重新执行模块顶部再挂回同一个宿主名字。
const plc = new HostState("plc", {
    temp: 20, running: false, speed: 0, status: "待机", label: "T=20.0°C",
});

// 页面本地状态（Channel / 快照回显）；dataOnly 绑定避免任何 reconcile。
const ui = new State({
    status: "就绪", result: "—", tick: "等待 C++ 心跳…", snap: "—",
});

// ── 通道 4：Channel 接收（C++ → JS 通知；回调写 State 的 dataOnly key）──
channel.on("demo:notify", (d) => {
    ui.status = "C++ 通知：" + d;
});
channel.on("demo:tick", (d) => {
    ui.tick = "C++ 心跳：" + d;
});

const CARD = {
    flexGrow: 1, padding: 12, background: "#161b22", borderRadius: 8,
    borderWidth: 1, borderColor: "#30363d", gap: 6,
};
const BTN = {
    height: 30, padding: [0, 10, 0, 10], background: "#1f6feb", color: "#ffffff",
    borderRadius: 4, fontSize: 12,
};

const card = (title, children) => Flex({ direction: "column", ...CARD }, [
    Text({ text: title, fontSize: 13, fontWeight: "bold", color: "#58a6ff" }),
    ...children,
]);

function itemRow(item, i) {
    return Flex({
        direction: "row", height: 28, alignItems: "center", gap: 12, padding: [0, 6, 0, 6],
    }, [
        Text({ text: (i + 1) + ". " + item.name, fontSize: 13, color: "#e6edf3", width: 100 }),
        Text({ text: item.temp.toFixed(1) + " °C", fontSize: 13, color: item.ok ? "#3fb950" : "#f85149" }),
    ]);
}

export default () => Flex({
    direction: "column", width: 1280, height: 800, background: "#0d1117", padding: 14, gap: 8,
}, [
    Text({
        text: "四通道数据面：HostState / Native Source / C++ setProp / Channel",
        fontSize: 18, fontWeight: "bold", color: "#e6edf3",
    }),
    Text({
        text: "宿主 test/example.cpp · DataPlaneDemo 驱动；JS 只声明配置与只读展示",
        fontSize: 12, color: "#8b949e",
    }),

    // ── 第一行：HostState + C++ setProp ────────────────────────────
    Flex({ direction: "row", gap: 10 }, [
        card("① HostState · rt.state('plc').setNumber/setBool/setString", [
            Text({
                text: ref(plc, "label", { dataOnly: true }),
                fontSize: 24, fontWeight: "bold", color: "#58a6ff",
            }),
            Flex({ direction: "row", alignItems: "center", gap: 8 }, [
                Checkbox({ checked: ref(plc, "running", { dataOnly: true }), disabled: true }),
                Text({ text: ref(plc, "status", { dataOnly: true }), fontSize: 13, color: "#3fb950" }),
            ]),
            ProgressBar({
                value: ref(plc, "temp", { dataOnly: true }), min: 0, max: 50,
                width: 240, trackHeight: 8, color: "#58a6ff", trackColor: "#21262d",
            }),
            ProgressBar({
                value: ref(plc, "speed", { dataOnly: true }), min: 0, max: 100,
                width: 240, trackHeight: 8, color: "#3fb950", trackColor: "#21262d",
            }),
            Text({ text: "5 个 key 均 dataOnly 绑定：宿主直写不触发根 reconcile", fontSize: 11, color: "#8b949e" }),
        ]),
        card("③ C++ setProp · rt.setPropString/Number/Bool（瞬时属性）", [
            Text({ id: "hostPropText", text: "等待 C++ setProp…", fontSize: 15, color: "#e6edf3" }),
            View({ width: 240, height: 10, background: "#21262d", borderRadius: 5 }, [
                View({ id: "hostPropBar", width: 12, height: 10, background: "#f0883e", borderRadius: 5 }),
            ]),
            Button({
                id: "hostPropBtn", text: "宿主可禁用此按钮", width: 180, height: 30,
                background: "#30363d", color: "#e6edf3", borderRadius: 4, fontSize: 12,
                onClick: () => { ui.status = "按钮被点击（禁用时不触发）"; },
            }),
            Text({ text: "id 在 JS 声明，C++ 按 id 直写；页面不重建则不会被字面量覆盖", fontSize: 11, color: "#8b949e" }),
        ]),
    ]),

    // ── 第二行：Native Source（Series → Chart，Table → Table）──────
    Flex({ direction: "row", gap: 10 }, [
        card("② Native Source · Series → Chart({ source:'liveSeries' })", [
            Chart({
                type: "line", source: "liveSeries", width: 560, height: 176,
                animateOnData: false, axis: { yMin: 0, yMax: 100 },
                showLabels: false, style: { lineAreaOpacity: 0.15 },
            }),
        ]),
        card("② Native Source · Table({ source:'alarms' })", [
            Table({
                source: "alarms", width: 560, height: 176,
                // 深色卡片配色：默认浅色表格的 rowTextColor/stripeColor 在深底上不可读
                headerColor: "#21262d", headerTextColor: "#e6edf3",
                stripeColor: "#1c2128", rowTextColor: "#e6edf3",
                borderColor: "#30363d",
                columns: [
                    { title: "时间", key: "time", width: 90 },
                    { title: "设备", key: "device", width: 70 },
                    { title: "等级", key: "level", width: 56 },
                    { title: "消息", key: "message", flex: 1 },
                ],
            }),
        ]),
    ]),

    // ── 第三行：Value → LazyList + Channel ─────────────────────────
    Flex({ direction: "row", gap: 10 }, [
        card("② Native Source · Value → LazyList({ source:'devices', itemBuilder })", [
            LazyList({
                source: "devices", width: 560, height: 130, itemHeight: 28,
                itemBuilder: itemRow,
            }),
        ]),
        card("④ Channel · channel.send/on/call（命令与事件）", [
            Text({ text: ref(ui, "tick", { dataOnly: true }), fontSize: 12, color: "#8b949e" }),
            Flex({ direction: "row", gap: 8 }, [
                Button({
                    ...BTN, text: "send 通知", width: 96,
                    onClick: () => {
                        channel.send("demo:cmd", { action: "bump", at: Date.now() });
                        ui.status = "已 send demo:cmd（对象 → JSON 字符串）";
                    },
                }),
                Button({
                    ...BTN, text: "call 同步", width: 96,
                    onClick: async () => {
                        ui.status = "call demo:echo…";
                        try {
                            const r = await channel.call("demo:echo", { msg: "ping" });
                            ui.result = String(r);
                            ui.status = "call 完成";
                        } catch (e) {
                            ui.result = "错误";
                            ui.status = "call 失败: " + e;
                        }
                    },
                }),
                Button({
                    ...BTN, text: "读快照", width: 96,
                    onClick: () => {
                        const s = getSourceSnapshot("alarms");
                        ui.snap = s
                            ? "alarms: " + s.rows.length + " 行 · rev " + s.revision + "（已冻结）"
                            : "alarms: null";
                    },
                }),
            ]),
            Text({ text: ref(ui, "status", { dataOnly: true }), fontSize: 13, color: "#e6edf3" }),
            Text({ text: ref(ui, "result", { dataOnly: true }), fontSize: 12, color: "#58a6ff" }),
            Text({ text: ref(ui, "snap", { dataOnly: true }), fontSize: 12, color: "#8b949e" }),
        ]),
    ]),
]);
