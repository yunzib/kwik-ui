// ── Gauge 仪表盘文档页 ──
// 页契约同 view / propbus。手稿 = docs/components/gauge.md。
// 两节结构镜像 test/ui/gauge.js（上位机验证可用的动态 demo）：
// ① 弧式仪表（State+ref 绑定 / 阈值分段 / 内置中心读数）
// ② 指针模式（pointer:true，needleStyle 四造型并排、一 State 联动）。
// Gauge 为独立扩展元素（自 Chart type:"gauge" 迁出）：扁平 props、
// 内置 detail/title/阻尼动画；demo 侧改动必须同步本页（reverse 也一样）。
import { Text, Flex, Button, Gauge, State, ref } from 'kwikui';
import { t } from '../lang.js';
import { pageTitle, pageDesc } from '../ui/page_parts.js';
import { propsTable } from '../ui/props_table.js';
import { section } from '../ui/page_kit.js';

export const meta = {
    id: 'gauge',
    group: 'data',
    title: { zh: 'Gauge 仪表盘', en: 'Gauge' },
    desc: {
        zh: 'SDF 圆环管线的弧形仪表（独立扩展元素 Gauge）：①底槽轨道 ②立体倒角 ③阈值分段 '
            + '④主次刻度 ⑤指示弧（或指针）⑥内置中心读数/标题。value 支持 ref(State) 绑定——'
            + '写 State 即改值，视觉值按 damping 逐帧趋近（阻尼动画，高频刷新不跳变）。',
        en: 'SDF-ring arc gauge (standalone Gauge element): groove track, bevel, threshold segments, '
            + 'major/minor ticks, indicator arc (or needle), built-in center readout/title. value '
            + 'accepts ref(State) binding — writes damp toward the target per frame (no jumps).',
    },
    props: [
        { title: { zh: '值与几何', en: 'Value & geometry' }, rows: [
            ['value', 'number', '0', { zh: '当前值（支持 ref 绑定增量更新；animate=true 时阻尼趋近）'
                , en: 'Current value (ref-bindable; damped approach when animate=true)' }],
            ['min / max', 'number', '0 / 100', { zh: '量程', en: 'Range' }],
            ['startAngle / sweep', 'number', '135 / 270', { zh: '起始角 / 扫过角（度，默认缺口朝下）', en: 'Start / sweep angle (deg)' }],
            ['animate / damping', 'boolean / number', 'true / 0.22', { zh: '阻尼动画开关 / 每帧趋近比例（越大越快）', en: 'Damping animation toggle / per-frame approach ratio' }],
        ] },
        { title: { zh: '轨道与刻度', en: 'Track & ticks' }, rows: [
            ['trackRatio / innerRatio', 'number', '0.23 / 0.18', { zh: '轨道 / 指示弧带宽占 r（外缘 outerRatio 默认 0.95）', en: 'Track / indicator band ratios of r' }],
            ['ticks / labelEvery / minorTicks', 'number', '10 / 1 / 0', { zh: '主刻度段数 / 标签间隔 / 主刻度间次刻度数', en: 'Major ticks / label interval / minors per major' }],
            ['tickInnerOffset / tickLength / tickLabelOffset', 'number', '6 / 8 / 22', { zh: '刻度线起点距外缘 / 线长（次刻度半长）/ 值标签距外缘', en: 'Tick start offset from rim / tick length / label offset' }],
            ['labelDecimals', 'number', '-1', { zh: '刻度标签小数位（-1 = 按值域自适应）', en: 'Tick label decimals (-1 = auto)' }],
            ['bevel', 'boolean', 'true', { zh: '轨道立体倒角（外缘高光 + 内缘阴影）', en: 'Track bevel (outer highlight + inner shade)' }],
            ['segments', '{value, color}[]', '-', { zh: '阈值分段（铺在轨道外带）', en: 'Threshold segments (outer band)' }],
        ] },
        { title: { zh: '指示与读数', en: 'Indicator & readout' }, rows: [
            ['indicatorColor / indicatorColor2', '"@token" | 数组', '主题 primary', { zh: '指示弧起/终色（相等=单色；终色按值比例预混，扫入时色标不漂移）', en: 'Indicator arc start/end colors (fixed angular gradient)' }],
            ['pointer', 'boolean', 'false', { zh: '指针模式（指示弧替换为指针+hub）', en: 'Pointer mode (arc → needle + hub)' }],
            ['needleStyle', 'triangle | torpedo | counterweight | blade', 'triangle', { zh: '指针造型', en: 'Needle style' }],
            ['needleColor / hubColor', '"@token" | 数组', '#D32F2F / #141E2D', { zh: '指针 / 中心 hub 颜色（可 @token）', en: 'Needle / hub colors (@token aware)' }],
            ['hubRadius / needleWidth', 'number', '0 / 0', { zh: '0 = 按造型自动', en: '0 = auto per style' }],
            ['needleTailRatio / needleBaseRatio', 'number', '0.30 / 0.075', { zh: 'counterweight 尾长 / torpedo 底座半径占 r', en: 'Counterweight tail / torpedo base radius ratio' }],
            ['needleShadow', 'boolean', 'true', { zh: '指针投影（针浮于盘面）', en: 'Needle drop shadow' }],
            ['detail / detailUnit', 'boolean / string', 'true / -', { zh: '中心读数开关 / 单位（小号字同行）', en: 'Center readout toggle / unit suffix' }],
            ['detailDecimals / detailFontSize', 'number', '-1 / 0', { zh: '读数小数位 / 字号（-1/0 = 自适应）', en: 'Readout decimals / font size (auto)' }],
            ['title', 'string', '-', { zh: '标题（画在缺口区）', en: 'Title (in the gap sector)' }],
        ] },
    ],
};

const L = {
    s1: { zh: '弧式仪表（value ref 绑定 + 阈值分段 + 内置读数）', en: 'Arc gauges (value ref binding + segments + built-in readout)' },
    s2: { zh: '指针模式（pointer:true · 四造型）', en: 'Pointer mode (pointer:true · 4 styles)' },
    rand: { zh: '随机值', en: 'Random' },
    zero: { zh: '归零', en: 'Zero' },
    waterRand: { zh: '水位随机', en: 'Random water' },
    memUp: { zh: '内存+1', en: '+1 GB' },
    ptrRand: { zh: '指针随机', en: 'Random needle' },
    ptrUp: { zh: '指针+10', en: 'Needle +10' },
    ptrZero: { zh: '指针归零', en: 'Needle → 0' },
    water: { zh: '水位', en: 'Water' },
    memory: { zh: '内存', en: 'Memory' },
    hint1: { zh: 'value 走 ref(State, "key") 绑定：写 State 即改值——视觉值按 damping 逐帧趋近'
               + '（阻尼动画，高频刷新不跳变），归零恒落 min 角；中心读数/标题为内置渲染'
               + '（detail/title），不再需要 children 叠文字；segments 阈值带铺在轨道外带、'
               + '段间 1px 软边衔接。内存表演示角度渐变指示弧（indicatorColor→indicatorColor2）'
               + '与 detailDecimals 一位小数读数。',
            en: 'value ref-binds (State, "key"): the visual value damps toward the target per frame '
               + '(no jumps on high-frequency updates); at zero the needle rests at the min angle. '
               + 'The center readout/title are rendered internally (detail/title) — no children '
               + 'text stacking. The memory gauge demos the angular indicator gradient '
               + '(indicatorColor→indicatorColor2) and one-decimal readout.' },
    hint2: { zh: 'pointer:true 时指示弧替换为指针 + hub（外缘 0.95r，尾部穿出 hub 后方）；'
               + 'needleStyle 四造型并排、同一 State ref 联动四针；blade 表内置读数自动下沉'
               + '避让针体/hub。',
            en: 'With pointer:true the arc becomes needle + hub; four needleStyle variants side by '
               + 'side, one State ref drives all; the blade gauge readout sinks below the hub.' },
};

// ── 控制按钮统一样式（demo makeBtn 照抄：语义色 + hover 变亮 + pressed 变深）──
const makeBtn = (label, color, onClick) => Button({
    text: label, width: 110, height: 32, fontSize: 13,
    background: color,
    color: '#FFFFFF',    // TextContent 键是 color（textColor 不存在，静默忽略后点击 rebuild 即翻黑）
    borderRadius: 6,
    hoverBackground: [100, 190, 240, 255],
    pressedBackground: [13, 71, 161, 255],
    onClick,
});

// 指针模式共用阈值分段（demo thrSegments 照抄：绿 / 橙 / 红 三色带）
const thrSegments = [
    { value: 60, color: [76, 175, 80, 255] },    // 绿（正常）
    { value: 85, color: [255, 152, 0, 255] },    // 橙（警戒）
    { value: 100, color: [244, 67, 54, 255] },   // 红（危险）
];

// ── 弧式三表 State（内置读数后每表只需一个值 State；按钮直接写值）──
const cpu = new State({ v: 68 });
const water = new State({ v: 62 });
const mem = new State({ v: 5.2 });

// 指针模式独立 Speed State（与弧式解耦，一 State ref 联动四针）
const speed = new State({ v: 68 });

// ── ① 弧式仪表（demo 首行镜像：指示弧 + 内置中心读数/标题）──
const demo1 = () => [
    Flex({ direction: 'row', gap: 8, margin: [0, 0, 16, 0], flexWrap: 'wrap' }, [
        makeBtn(t(L.rand), [33, 150, 243, 255], () => { cpu.v = Math.round(Math.random() * 100); }),
        makeBtn('+10', [56, 142, 60, 255], () => { cpu.v = (cpu.v + 10) % 101; }),
        makeBtn(t(L.zero), [211, 47, 47, 255], () => { cpu.v = 0; }),
    ]),
    Flex({ direction: 'row', gap: 24, flexWrap: 'wrap' }, [
        // ── ① 270° 性能仪表：绿/橙/红阈值 + 次刻度 + 内置读数（%）──
        Gauge({
            id: 'ds-gauge-cpu',
            width: 240, height: 260, value: ref(cpu, 'v'),
            title: 'CPU',
            min: 0, max: 100, ticks: 10, labelEvery: 1,
            minorTicks: 4,
            detailUnit: '%', detailDecimals: 0,
            segments: thrSegments,
        }),
        // ── ② 180° 半圆水位仪（startAngle/sweep 调弧形）+ 水位随机按钮 ──
        Flex({ direction: 'column', gap: 8, alignItems: 'flex-start' }, [
            Gauge({
                id: 'ds-gauge-water',
                width: 240, height: 260, value: ref(water, 'v'),
                title: t(L.water),
                min: 0, max: 100, startAngle: 180, sweep: 180,
                detailUnit: '%', detailDecimals: 0,
                indicatorColor: [0, 151, 167, 255],
                segments: [
                    { value: 75, color: [66, 165, 245, 255] },
                    { value: 100, color: [100, 181, 246, 255] },
                ],
            }),
            makeBtn(t(L.waterRand), [0, 151, 167, 255], () => { water.v = Math.round(Math.random() * 100); }),
        ]),
        // ── ③ 270° 内存仪表：步进按钮；角度渐变指示弧（color→color2）+ 一位小数读数 ──
        Flex({ direction: 'column', gap: 8, alignItems: 'flex-start' }, [
            Gauge({
                id: 'ds-gauge-mem',
                width: 240, height: 260, value: ref(mem, 'v'),
                title: t(L.memory),
                min: 0, max: 8, ticks: 8, labelEvery: 1,
                trackRatio: 0.27,
                indicatorColor: [66, 165, 245, 255],
                indicatorColor2: [255, 167, 38, 255],
                detailDecimals: 1, detailUnit: 'GB',
                segments: [
                    { value: 6, color: [66, 165, 245, 255] },
                    { value: 8, color: [255, 167, 38, 255] },
                ],
            }),
            makeBtn(t(L.memUp), [245, 124, 0, 255], () => { mem.v = Math.min(8, mem.v + 1); }),
        ]),
    ]),
    Text({ text: t(L.hint1), fontSize: 11, color: '#94A3B8', width: 440, wordWrap: true, margin: [2, 0, 0, 0] }),
];

// ── ② 指针模式（demo 次行镜像：4 造型并排，一 State ref 联动四针）──
const demo2 = () => [
    Flex({ direction: 'row', gap: 8, margin: [0, 0, 12, 0], flexWrap: 'wrap' }, [
        makeBtn(t(L.ptrRand), [33, 150, 243, 255], () => { speed.v = Math.round(Math.random() * 100); }),
        makeBtn(t(L.ptrUp), [56, 142, 60, 255], () => { speed.v = (speed.v + 10) % 101; }),
        makeBtn(t(L.ptrZero), [211, 47, 47, 255], () => { speed.v = 0; }),
    ]),
    Flex({ direction: 'row', gap: 24, flexWrap: 'wrap' }, [
        // ── ① triangle 细长三角 + hub 圆盘 ──
        Gauge({
            id: 'ds-gauge-ptr-tri',
            width: 200, height: 240, value: ref(speed, 'v'),
            title: 'triangle',
            min: 0, max: 100, ticks: 10, labelEvery: 1,
            pointer: true, needleStyle: 'triangle',
            detail: false,
            segments: thrSegments,
        }),
        // ── ② torpedo 圆底梭形（一体式，无独立 hub）——底座半径加大演示 ──
        Gauge({
            id: 'ds-gauge-ptr-torp',
            width: 200, height: 240, value: ref(speed, 'v'),
            title: 'torpedo',
            min: 0, max: 100, ticks: 10, labelEvery: 1,
            pointer: true, needleStyle: 'torpedo',
            needleBaseRatio: 0.11,    // 底座圆加大（默认 0.075）
            detail: false,
            segments: thrSegments,
        }),
        // ── ③ counterweight 配重尾针（尾部穿出 hub 后方）——尾长加长演示 ──
        Gauge({
            id: 'ds-gauge-ptr-cw',
            width: 200, height: 240, value: ref(speed, 'v'),
            title: 'counterweight',
            min: 0, max: 100, ticks: 10, labelEvery: 1,
            pointer: true, needleStyle: 'counterweight',
            needleTailRatio: 0.45,    // 配重尾加长（默认 0.30）
            detail: false,
            segments: thrSegments,
        }),
        // ── ④ blade 宽刀片梯形（内置读数自动下沉避让针体/hub）──
        Gauge({
            id: 'ds-gauge-ptr-blade',
            width: 200, height: 240, value: ref(speed, 'v'),
            title: 'blade',
            min: 0, max: 100, ticks: 10, labelEvery: 1,
            pointer: true, needleStyle: 'blade',
            detailUnit: '%', detailDecimals: 0,
            segments: thrSegments,
        }),
    ]),
    Text({ text: t(L.hint2), fontSize: 11, color: '#94A3B8', width: 440, wordWrap: true, margin: [2, 0, 0, 0] }),
];

// 代码卡（与上方演示逐行同源；改动演示同步这里）
const C1 = `// 弧式仪表：value 走 ref(State) 绑定——写 State 即改值，
// 视觉值按 damping 逐帧趋近（阻尼动画）；中心读数/标题内置渲染
const cpu = new State({ v: 68 });

Gauge({
    id: 'ds-gauge-cpu',
    width: 240, height: 260, value: ref(cpu, 'v'),
    title: 'CPU',
    min: 0, max: 100, ticks: 10, labelEvery: 1,
    minorTicks: 4,                           // 主刻度间次刻度
    detailUnit: '%', detailDecimals: 0,      // 内置读数：值+% 同行
    segments: [                              // 绿/橙/红阈值带（铺轨道外带）
        { value: 60, color: [76, 175, 80, 255] },
        { value: 85, color: [255, 152, 0, 255] },
        { value: 100, color: [244, 67, 54, 255] },
    ],
});

// 弧形可调：180° 半圆 startAngle:180, sweep:180
// 指示弧角度渐变：indicatorColor→indicatorColor2（按值比例预混，色标不漂移）
// 控制按钮写 State 即全链联动（cpu.v = … → ref → 阻尼扫动 + 读数同步）`;

const C2 = `// 指针模式：pointer:true → 指示弧替换为指针 + hub；needleStyle 四造型并排
// （同一 State ref 联动四针）；归零恒落 min 角；blade 表内置读数自动避让
const speed = new State({ v: 68 });

Gauge({
    id: 'ds-gauge-ptr-tri',
    width: 200, height: 240, value: ref(speed, 'v'),
    title: 'triangle',
    min: 0, max: 100, ticks: 10, labelEvery: 1,
    pointer: true,
    needleStyle: 'triangle',     // torpedo/counterweight/blade 同构换名
    detail: false,               // 造型名即标题，关中央读数
    segments: [
        { value: 60, color: [76, 175, 80, 255] },
        { value: 85, color: [255, 152, 0, 255] },
        { value: 100, color: [244, 67, 54, 255] },
    ],
});`;

export const content = (innerW = 884) => [
    pageTitle(meta),
    pageDesc(meta),
    ...section(t(L.s1), demo1(), C1, innerW),
    ...section(t(L.s2), demo2(), C2, innerW),
    propsTable(t, meta.props, innerW),
];
