// ============================================================================
// scope.js — 四通道数字示波器界面示例（运行：example.exe scope）
//
// 演示 Trend 多系列 + 图例 + 双轴（四通道叠放）在「仪器界面」中的实际使用：
//   · 宿主 test/example.cpp 的 ScopeDemo：4 路 TimedSeriesWriter 以 1kHz 等效
//     采样率批量写入（每 10ms 写入 10 点），预填 2s 数据；4096 点定长环。
//   · JS 侧只下 Trend 配置（series[] 颜色/线宽/可见性/时间窗/量程/网格），
//     自动测量值由宿主经 HostState 直写（ref 绑定，不触发整树重建）。
//   · 交互：通道卡片显隐切换、时基 −/+ 改变 timeWindow、Run/Stop 经 Channel
//     命令宿主启停采集（C++ 停写后趋势画面冻结）。
//
// 四路信号：CH1 40Hz 时钟正弦 / CH2 15Hz PWM / CH3 60Hz 突发载波 / CH4 25Hz 斜坡。
// ============================================================================
import {
    Root, Flex, View, Text, Trend, State, HostState, ref, channel,
    setInterval, frameStats,
} from 'kwikui';

// ── 宿主自动测量（HostState：C++ ScopeDemo::publishMetrics 更新 12 个 key）──
const metrics = new HostState('scopeMetrics', {
    ch1Vpp: '1.54 V', ch1Rms: '0.51 V', ch1Freq: '40.00 Hz',
    ch2Vpp: '1.40 V', ch2Rms: '0.40 V', ch2Freq: '15.00 Hz',
    ch3Vpp: '1.05 V', ch3Rms: '0.24 V', ch3Freq: '60.00 Hz',
    ch4Vpp: '1.52 V', ch4Rms: '0.41 V', ch4Freq: '25.00 Hz',
});

// ── 页面状态（模块顶层；reconcile 时保留交互状态）──
const ui = new State({
    running: true,
    tbIndex: 1,          // 0=0.2s / 1=0.5s / 2=1.0s / 3=2.0s
    ch1: true, ch2: true, ch3: true, ch4: true,
});

// 底部帧耗时读数（ref 直写，不触发根重建；只显示 UI 帧开销，不折算易误导的 fps）
const foot = new State({ frame: 'frame — ms' });
setInterval(() => {
    const s = frameStats();
    if (s && s.total > 0) {
        foot.update({ frame: 'frame ' + s.avgMs.toFixed(1) + ' ms' });
    }
}, 500);

const TIME_WINDOWS = [0.2, 0.5, 1.0, 2.0];
const TIME_LABELS = ['20 ms/div', '50 ms/div', '100 ms/div', '200 ms/div'];

const CHANNELS = [
    { id: 'CH1', name: '时钟信号', color: '#FFD447', meta: '1.00 V/div · DC 1MΩ · 偏移 +3.0 V' },
    { id: 'CH2', name: 'PWM 驱动', color: '#3ED6FF', meta: '1.00 V/div · DC 1MΩ · 偏移 +1.0 V' },
    { id: 'CH3', name: '突发载波', color: '#FF5FB8', meta: '1.00 V/div · AC 1MΩ · 偏移 -1.0 V' },
    { id: 'CH4', name: '斜坡扫描', color: '#64E572', meta: '1.00 V/div · DC 1MΩ · 偏移 -3.0 V' },
];

const C = {
    bg: '#070B10',
    panel: '#0B131C',
    card: '#0E1722',
    cardBorder: '#1D2C3B',
    text: '#E8F1FA',
    body: '#D7E2EE',
    sub: '#7F93A8',
    faint: '#5E7388',
    accent: '#FFB454',
    green: '#6CF0A0',
    red: '#FF9A9A',
};

function channelCard(ch, on, onToggle) {
    return Flex({
        direction: 'row', alignItems: 'center', height: 62, padding: [0, 10, 0, 10], gap: 10,
        background: on ? '#0E1722' : '#0A1119',
        borderWidth: 1, borderColor: on ? '#263A4F' : '#16222F', borderRadius: 9,
        opacity: on ? 1 : 0.55, cursor: 'pointer',
        hover: { background: on ? '#122031' : '#0D1620' },
        onClick: onToggle,
    }, [
        View({ width: 4, height: 38, borderRadius: 2, background: ch.color }),
        Flex({ direction: 'column', flexGrow: 1, gap: 4 }, [
            Flex({ direction: 'row', alignItems: 'center', gap: 6 }, [
                Text({ text: ch.id, fontSize: 12, fontWeight: 'bold', color: ch.color }),
                Text({ text: ch.name, fontSize: 12, color: C.body }),
            ]),
            Text({ text: ch.meta, fontSize: 9.5, color: C.sub }),
        ]),
        Flex({
            width: 30, height: 18, borderRadius: 9, alignItems: 'center', justifyContent: 'center',
            background: on ? '#173A28' : '#141E28',
            borderWidth: 1, borderColor: on ? '#286145' : '#1D2B39',
        }, [
            Text({
                text: on ? 'ON' : 'OFF', fontSize: 8.5, fontWeight: 'bold',
                color: on ? C.green : '#6C7E91',
            }),
        ]),
    ]);
}

function measureRow(ch, prefix) {
    return Flex({
        direction: 'row', alignItems: 'center', height: 30, padding: [0, 4, 0, 4], gap: 6,
        borderRadius: 5, background: '#0B131C',
    }, [
        Flex({ direction: 'row', alignItems: 'center', width: 38, gap: 5 }, [
            View({ width: 6, height: 6, borderRadius: 3, background: ch.color }),
            Text({ text: ch.id, fontSize: 10, fontWeight: 'bold', color: ch.color }),
        ]),
        Text({ text: ref(metrics, prefix + 'Vpp'), width: 70, fontSize: 10.5, color: C.body }),
        Text({ text: ref(metrics, prefix + 'Rms'), width: 70, fontSize: 10.5, color: C.body }),
        Text({ text: ref(metrics, prefix + 'Freq'), flexGrow: 1, fontSize: 10.5, color: '#9FB3C7' }),
    ]);
}

function topButton(label, onClick, bg, border, color) {
    return Flex({
        width: 26, height: 28, borderRadius: 5, alignItems: 'center', justifyContent: 'center',
        background: bg, borderWidth: 1, borderColor: border, cursor: 'pointer',
        hover: { background: '#1A2838' }, onClick,
    }, [Text({ text: label, fontSize: 14, fontWeight: 'bold', color: color })]);
}

function timebaseStep(delta) {
    const next = ui.tbIndex + delta;
    if (next >= 0 && next < TIME_WINDOWS.length) ui.tbIndex = next;
}

function toggleRun() {
    const next = !ui.running;
    ui.running = next;
    channel.send('scope:run', next ? 'run' : 'stop');
}

const series = () => [
    { source: 'scopeCh1', label: 'CH1 时钟 40Hz', color: '#FFD447', lineWidth: 2.0, showArea: false, visible: ui.ch1, axis: 'left' },
    { source: 'scopeCh2', label: 'CH2 PWM 15Hz', color: '#3ED6FF', lineWidth: 2.0, showArea: false, visible: ui.ch2, axis: 'left' },
    { source: 'scopeCh3', label: 'CH3 突发 60Hz', color: '#FF5FB8', lineWidth: 2.0, showArea: false, visible: ui.ch3, axis: 'left' },
    { source: 'scopeCh4', label: 'CH4 斜坡 25Hz', color: '#64E572', lineWidth: 2.0, showArea: false, visible: ui.ch4, axis: 'left' },
];

export default () => Root(Flex({
    direction: 'column', width: 1280, height: 800, background: C.bg,
    padding: [10, 12, 10, 12], gap: 8,
}, [
    // ── 顶栏：品牌 / 状态 / 时基 / Run-Stop ─────────────────────────
    Flex({ direction: 'row', alignItems: 'center', height: 42, gap: 10, padding: [0, 2, 0, 2] }, [
        Flex({ width: 28, height: 28, borderRadius: 7, background: C.accent, alignItems: 'center', justifyContent: 'center' }, [
            Text({ text: 'K', fontSize: 16, fontWeight: 'bold', color: '#11161D' }),
        ]),
        Flex({ direction: 'column', gap: 1 }, [
            Text({ text: 'KwiK Instruments', fontSize: 13.5, fontWeight: 'bold', color: C.text }),
            Text({ text: 'DSO-4C · 四通道数字示波器界面示例', fontSize: 9.5, color: C.faint }),
        ]),
        View({ width: 1, height: 24, background: '#22303E' }),
        Text({ text: 'CH1 时钟 · CH2 PWM · CH3 突发 · CH4 斜坡', fontSize: 10.5, color: '#889DB1' }),
        Flex({ flexGrow: 1, height: 1 }),
        // 触发状态胶囊
        Flex({
            direction: 'row', alignItems: 'center', gap: 6, height: 28, padding: [0, 10, 0, 10], borderRadius: 14,
            background: ui.running ? '#10291C' : '#2C2313',
            borderWidth: 1, borderColor: ui.running ? '#1E5637' : '#5A4420',
        }, [
            View({ width: 6, height: 6, borderRadius: 3, background: ui.running ? C.green : C.accent }),
            Text({ text: ui.running ? "TRIG'D" : 'STOP', fontSize: 10, fontWeight: 'bold', color: ui.running ? C.green : C.accent }),
        ]),
        // 时基控制
        Flex({ direction: 'row', alignItems: 'center', gap: 6 }, [
            Text({ text: '时基', fontSize: 10, color: C.sub }),
            topButton('−', () => timebaseStep(-1), '#121C27', '#22303E', '#C9D6E4'),
            Flex({
                width: 78, height: 28, borderRadius: 5, alignItems: 'center', justifyContent: 'center',
                background: '#0E1722', borderWidth: 1, borderColor: '#22303E',
            }, [
                Text({ text: TIME_LABELS[ui.tbIndex], fontSize: 10.5, fontWeight: 'bold', color: C.body }),
            ]),
            topButton('+', () => timebaseStep(1), '#121C27', '#22303E', '#C9D6E4'),
        ]),
        // Run / Stop
        Flex({
            direction: 'row', alignItems: 'center', justifyContent: 'center', gap: 6, width: 86, height: 30, borderRadius: 6,
            background: ui.running ? '#3A1D23' : '#173D29',
            borderWidth: 1, borderColor: ui.running ? '#6B2E38' : '#2A6D48',
            cursor: 'pointer', hover: { background: ui.running ? '#48242B' : '#1D4C33' },
            onClick: toggleRun,
        }, [
            Text({ text: ui.running ? '■' : '▶', fontSize: 9, color: ui.running ? C.red : C.green }),
            Text({ text: ui.running ? 'STOP' : 'RUN', fontSize: 10.5, fontWeight: 'bold', color: ui.running ? '#FFB3B3' : '#83F2AE' }),
        ]),
    ]),

    // ── 主体：左波形区（Trend 多系列）+ 右控制/测量侧栏 ─────────────
    Flex({ direction: 'row', gap: 10, height: 700 }, [
        // 波形卡片（Trend 本体绘制网格/4 条曲线/图例/刻度）
        View({
            width: 946, height: 700, background: C.panel, borderRadius: 10,
            borderWidth: 1, borderColor: C.cardBorder, padding: 8,
        }, [
            Trend({
                id: 'scopeTrend',
                width: 928, height: 680,
                timeWindow: TIME_WINDOWS[ui.tbIndex],
                maxColumns: 900,
                yMin: -4, yMax: 4,
                gridDivisions: 8,
                showArea: false,
                showGrid: true,
                showLabels: true,
                showLegend: true,
                legendPosition: 'top',
                smoothScroll: true,
                showTooltip: true,
                enableZoomPan: true,
                valueFormat: '%.1f',
                labelFontSize: 11,
                lineWidth: 2.0,
                gridColor: '#203246',
                labelColor: '#8FA6BC',
                series: series(),
            }),
        ]),

        // 右侧栏
        Flex({ direction: 'column', width: 300, height: 700, gap: 8 }, [
            channelCard(CHANNELS[0], ui.ch1, () => { ui.ch1 = !ui.ch1; }),
            channelCard(CHANNELS[1], ui.ch2, () => { ui.ch2 = !ui.ch2; }),
            channelCard(CHANNELS[2], ui.ch3, () => { ui.ch3 = !ui.ch3; }),
            channelCard(CHANNELS[3], ui.ch4, () => { ui.ch4 = !ui.ch4; }),

            // 自动测量表
            Flex({
                direction: 'column', flexGrow: 1, padding: 10, gap: 6,
                background: C.card, borderWidth: 1, borderColor: C.cardBorder, borderRadius: 9,
            }, [
                Flex({ direction: 'row', alignItems: 'center', justifyContent: 'space-between' }, [
                    Text({ text: '自动测量', fontSize: 12, fontWeight: 'bold', color: C.body }),
                    Flex({ height: 18, padding: [0, 7, 0, 7], borderRadius: 4, background: '#10291C', alignItems: 'center', justifyContent: 'center' }, [
                        Text({ text: 'AUTO · 500 pts', fontSize: 8.5, fontWeight: 'bold', color: C.green }),
                    ]),
                ]),
                Flex({ direction: 'row', alignItems: 'center', height: 16, padding: [0, 4, 0, 4], gap: 6 }, [
                    Text({ text: '通道', width: 38, fontSize: 9.5, color: C.faint }),
                    Text({ text: 'Vpp', width: 70, fontSize: 9.5, color: C.faint }),
                    Text({ text: 'RMS(AC)', width: 70, fontSize: 9.5, color: C.faint }),
                    Text({ text: '频率', flexGrow: 1, fontSize: 9.5, color: C.faint }),
                ]),
                measureRow(CHANNELS[0], 'ch1'),
                measureRow(CHANNELS[1], 'ch2'),
                measureRow(CHANNELS[2], 'ch3'),
                measureRow(CHANNELS[3], 'ch4'),
                Flex({ flexGrow: 1, height: 1 }),
                Flex({ direction: 'column', gap: 2 }, [
                    Text({ text: 'HostState → ref 直写：测量值 5Hz 刷新；悬停十字线读数', fontSize: 9, color: C.faint }),
                    Text({ text: '滚轮缩放 · 拖动平移回放历史 · 双击回实时 · 点击图例切换显隐', fontSize: 9, color: C.faint }),
                ]),
            ]),

            // 触发与采集
            Flex({
                direction: 'column', height: 96, padding: 10, gap: 6,
                background: C.card, borderWidth: 1, borderColor: C.cardBorder, borderRadius: 9,
            }, [
                Flex({ direction: 'row', alignItems: 'center', justifyContent: 'space-between' }, [
                    Text({ text: '触发与采集', fontSize: 12, fontWeight: 'bold', color: C.body }),
                    Flex({ height: 16, padding: [0, 6, 0, 6], borderRadius: 4, background: '#2C2313', alignItems: 'center', justifyContent: 'center' }, [
                        Text({ text: 'AUTO', fontSize: 8.5, fontWeight: 'bold', color: C.accent }),
                    ]),
                ]),
                Flex({ direction: 'row', alignItems: 'center', gap: 6 }, [
                    View({ width: 6, height: 6, borderRadius: 3, background: C.accent }),
                    Text({ text: 'CH1 ↑ 0.00 V · 上升沿 · 直流耦合', fontSize: 10, color: '#B9C8D8' }),
                ]),
                Text({ text: '采样 1.0 kSa/s · 深度 4096 pts · 窗外自动降采样', fontSize: 9.5, color: C.sub }),
            ]),

            Text({ text: 'Native Source (TimedSeries) → Trend 多系列 · 空闲零帧', fontSize: 9, color: C.faint }),
        ]),
    ]),

    // ── 底栏 ────────────────────────────────────────────────────────
    Flex({ direction: 'row', alignItems: 'center', justifyContent: 'space-between', height: 20, padding: [0, 2, 0, 2] }, [
        Flex({ direction: 'row', alignItems: 'center', gap: 8 }, [
            View({ width: 6, height: 6, borderRadius: 3, background: ui.running ? C.green : C.accent }),
            Text({
                text: (ui.running ? 'RUN' : 'STOP') + ' · 4 CH × 1 kHz 模拟采集 · 时间窗 '
                    + Math.round(TIME_WINDOWS[ui.tbIndex] * 1000) + ' ms · 每通道 10ms 批量写入',
                fontSize: 9.5, color: C.sub,
            }),
        ]),
        Flex({ direction: 'row', alignItems: 'center', gap: 10 }, [
            Text({ text: 'Trend · 多系列 / 图例 / 最小最大降采样', fontSize: 9.5, color: C.faint }),
            Text({ text: ref(foot, 'frame'), fontSize: 9.5, color: C.sub }),
        ]),
    ]),
]));
