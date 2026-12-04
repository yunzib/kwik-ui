import { Root, View, Text, Gauge, Flex, Button, State, ref } from 'kwikui';

// 仪表控制按钮统一样式：语义色背景 + 悬停变亮 + 按下变深
const makeBtn = (label, color, onClick) => Button({
    text: label, width: 110, height: 32, fontSize: 13,
    background: color,
    textColor: [255, 255, 255, 255],
    borderRadius: 6,
    hoverBackground: [100, 190, 240, 255],
    pressedBackground: [13, 71, 161, 255],
    onClick,
});

// 指针模式共用的阈值分段（绿/橙/红 三色带）
const thrSegments = [
    { value: 60, color: [76, 175, 80, 255] },    // 绿（正常）
    { value: 85, color: [255, 152, 0, 255] },    // 橙（警戒）
    { value: 100, color: [244, 67, 54, 255] },   // 红（危险）
];

// Gauge 仪表盘 — 独立扩展元素版（自 Chart type:"gauge" 迁出）
//   首行：弧式仪表（内置中心读数 detail + title；不再叠子组件文字）
//   次行：指针模式（pointer:true，4 种造型并排，独立 speed State + 按钮联动；
//         内置读数自动下沉避让针体/hub）
// 阻尼动画：value 更新经 ref 绑定走 setPropertyTyped，视觉值逐帧趋近不跳变
// ── State 必须在模块顶层创建（与 checkbox/event/slider demo 同约定）──
// expandRootView 每次 State 变更都会重调用组件工厂：State 写在函数体内会
// 每次重建都被全新初始值实例替换（点击按钮 → 值永远弹回初始 68）。
// 弧式仪表 State（驱动指示弧 + 内置读数），按钮同时更新两者
const cpu = new State({ v: 68 });

const water = new State({ v: 62 });

const mem = new State({ v: 5.2 });

// 指针模式独立动态控制（与首行弧式仪表解耦，各自 State 独立驱动）
const speed = new State({ v: 68 });

export default () => Root(View({ width: 960, height: 860, background: [245, 245, 245, 255], padding: 24 }, [
        Text({ text: "仪表盘 (Gauge) — 独立扩展元素", fontSize: 18, margin: [0, 0, 4, 0] }),
        Text({ text: "弧式 + 指针式(pointer) · State+ref 绑定 · 阻尼动画 · 阈值分段实时跟随 · 主次刻度(minorTicks) · 立体倒角(bevel) · 内置读数/标题(detail/title)",
              fontSize: 12, color: [120, 120, 120, 255], margin: [0, 0, 16, 0] }),

        // ── 弧式仪表控制按钮（蓝=随机 / 绿=步进 / 红=归零），仅驱动首行 ──
        Flex({ direction: "row", gap: 8, margin: [0, 0, 16, 0] }, [
            makeBtn("随机值", [33, 150, 243, 255], () => { cpu.v = Math.round(Math.random() * 100); }),
            makeBtn("+10", [56, 142, 60, 255], () => { cpu.v = (cpu.v + 10) % 101; }),
            makeBtn("归零", [211, 47, 47, 255], () => { cpu.v = 0; }),
        ]),

        // ══ 首行：弧式仪表（指示弧 + 内置中心读数/标题）══
        Flex({ direction: "row", gap: 24 }, [
            // ── ① 270° 性能仪表：绿/橙/红阈值 + 每刻度值 + 内置读数（%）──
            Gauge({
                id: "gaugeCpu",
                width: 240, height: 260, value: ref(cpu, "v"),
                title: "CPU",
                min: 0, max: 100, ticks: 10, labelEvery: 1,
                minorTicks: 4,                      // 主刻度间 4 条次刻度
                detailUnit: "%", detailDecimals: 0,
                segments: thrSegments,
            }),

            // ── ② 180° 半圆水位仪：水位随机按钮（青）──
            Flex({ direction: "column", gap: 8, alignItems: "flex-start" }, [
                Gauge({
                    id: "gaugeWater",
                    width: 240, height: 260, value: ref(water, "v"),
                    title: "水位",
                    min: 0, max: 100, startAngle: 180, sweep: 180,
                    detailUnit: "%", detailDecimals: 0,
                    indicatorColor: [0, 151, 167, 255],
                    segments: [
                        { value: 75, color: [66, 165, 245, 255] },
                        { value: 100, color: [100, 181, 246, 255] },
                    ],
                }),
                makeBtn("水位随机", [0, 151, 167, 255], () => { water.v = Math.round(Math.random() * 100); }),
            ]),

            // ── ③ 270° 内存仪表：步进按钮（橙）；角度渐变指示弧（color→color2）──
            Flex({ direction: "column", gap: 8, alignItems: "flex-start" }, [
                Gauge({
                    id: "gaugeMem",
                    width: 240, height: 260, value: ref(mem, "v"),
                    title: "内存",
                    min: 0, max: 8, ticks: 8, labelEvery: 1,
                    trackRatio: 0.27,
                    indicatorColor: [66, 165, 245, 255],
                    indicatorColor2: [255, 167, 38, 255],    // 满盘偏琥珀（固定角度渐变）
                    detailDecimals: 1, detailUnit: "GB",
                    segments: [
                        { value: 6, color: [66, 165, 245, 255] },
                        { value: 8, color: [255, 167, 38, 255] },
                    ],
                }),
                makeBtn("内存+1", [245, 124, 0, 255], () => { mem.v = Math.min(8, mem.v + 1); }),
            ]),
        ]),

        Text({ text: "指针模式 (pointer:true) — 独立动态控制 · 4 种造型并排 · 归零落 min 角",
              fontSize: 12, color: [120, 120, 120, 255], margin: [24, 0, 8, 0] }),

        // ── 指针模式控制按钮（蓝=随机 / 绿=步进 / 红=归零），驱动 speed 联动 4 针 ──
        Flex({ direction: "row", gap: 8, margin: [0, 0, 12, 0] }, [
            makeBtn("指针随机", [33, 150, 243, 255], () => { speed.v = Math.round(Math.random() * 100); }),
            makeBtn("指针+10", [56, 142, 60, 255], () => { speed.v = (speed.v + 10) % 101; }),
            makeBtn("指针归零", [211, 47, 47, 255], () => { speed.v = 0; }),
        ]),

        // ══ 次行：指针式仪表（pointer:true 替换指示弧，4 造型；内置读数自动避让）══
        Flex({ direction: "row", gap: 24 }, [
            // ── ④ triangle 细长三角 + hub 圆盘 ──
            Gauge({
                id: "ptrTriangle",
                width: 200, height: 240, value: ref(speed, "v"),
                title: "triangle",
                min: 0, max: 100, ticks: 10, labelEvery: 1,
                pointer: true, needleStyle: "triangle",
                detail: false,                       // 造型名即标题，关闭中央读数
                segments: thrSegments,
            }),

            // ── ⑤ torpedo 圆底梭形（一体式，无独立 hub）──
            Gauge({
                id: "ptrTorpedo",
                width: 200, height: 240, value: ref(speed, "v"),
                title: "torpedo",
                min: 0, max: 100, ticks: 10, labelEvery: 1,
                pointer: true, needleStyle: "torpedo",
                needleBaseRatio: 0.11,    // 底座圆加大（默认 0.075）
                detail: false,
                segments: thrSegments,
            }),

            // ── ⑥ counterweight 配重尾针（尾部穿出 hub 后方）──
            Gauge({
                id: "ptrCounter",
                width: 200, height: 240, value: ref(speed, "v"),
                title: "counterweight",
                min: 0, max: 100, ticks: 10, labelEvery: 1,
                pointer: true, needleStyle: "counterweight",
                needleTailRatio: 0.45,    // 配重尾加长（默认 0.30）
                detail: false,
                segments: thrSegments,
            }),

            // ── ⑦ blade 宽刀片梯形（内置中央读数：hub 下方实时值随阻尼动画同步走）──
            Gauge({
                id: "ptrBlade",
                width: 200, height: 240, value: ref(speed, "v"),
                title: "blade",
                min: 0, max: 100, ticks: 10, labelEvery: 1,
                pointer: true, needleStyle: "blade",
                detailUnit: "%", detailDecimals: 0,
                segments: thrSegments,
            }),
        ]),
    ]));
