// ── 性能门禁压测页（10 / 20 / 60Hz 分阶段）──
// 用途：驱动 JS render → reconcile → layout → paint 全链路，并读取扩展
// frameStats（各阶段 EMA / 数据延迟 / 队列深度 / GC 堆快照）输出 [perf]
// 日志；test/tools/perf_gate.py 解析日志并做阈值门禁。
// 数据延迟由宿主 C++ PerfDemo 以 16ms 节拍写 HostState("perfHost") 驱动。
import { Root, View, Text, Flex, ProgressBar, State, HostState, ref,
         frameStats, setTimeout, closeWindow } from 'kwikui';

const perf = new State({ tick: 0, phase: "warmup", hz: 0 });
const host = new HostState("perfHost", { counter: 0 });

const ROWS = 24;
const PHASES = [
    { name: "10hz", hz: 10, updates: 15 },
    { name: "20hz", hz: 20, updates: 20 },
    { name: "60hz", hz: 60, updates: 40 },
];

let phaseIndex = 0;

const logStats = (tag) => {
    const s = frameStats();
    console.log("[perf] " + tag + " " + JSON.stringify(s));
};

const runNextPhase = () => {
    if (phaseIndex >= PHASES.length) {
        // 等最后一帧渲染提交后再采样，然后结束窗口（脚本另有帧数上限兜底）
        setTimeout(() => {
            logStats("done");
            closeWindow();
        }, 120);
        return;
    }
    const p = PHASES[phaseIndex];
    const period = Math.max(1, Math.round(1000 / p.hz));
    let updates = 0;

    const tickPhase = () => {
        perf.update({ tick: perf.tick + 1, phase: p.name, hz: p.hz });
        updates++;
        if (updates >= p.updates) {
            setTimeout(() => {
                logStats("phase=" + p.name);
                phaseIndex++;
                runNextPhase();
            }, Math.max(30, period));
            return;
        }
        setTimeout(tickPhase, period);
    };
    setTimeout(tickPhase, period);
};

setTimeout(() => {
    logStats("start");
    runNextPhase();
}, 250);

export default () => Root(
    Flex({
        direction: "column", width: 1280, height: 800,
        background: "#0b1020", padding: 16, gap: 8,
    }, [
        Text({
            text: "性能门禁 · " + perf.phase + " " + perf.hz + "Hz · tick " + perf.tick,
            fontSize: 18, color: "#e6edf3",
        }),
        ProgressBar({
            width: 520, height: 10,
            value: ref(host, "counter"), min: 0, max: 10000,
        }),
        Flex({
            direction: "column", gap: 2, flexGrow: 1,
            background: "#111827", borderRadius: 8, padding: 8,
        }, Array.from({ length: ROWS }, (_, i) => View({
            height: 10, margin: [0, 0, 1, 0], borderRadius: 2,
            background: i % 2 ? "#1f2937" : "#273549",
        }, [
            Text({
                text: "row " + i + " · tick " + perf.tick,
                fontSize: 9, color: "#93c5fd",
            }),
        ]))),
    ])
);
