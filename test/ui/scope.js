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
//   · 应用层覆盖：双 X 垂直 / 双 Y 水平测量光标（X1/X2 · ΔX · 1/ΔX · Y1/Y2 · ΔY）
//     用 View/Text 绝对定位叠在 Trend 上，拖动不影响 Trend 自身缩放/平移/跟随。
//
// 四路信号：CH1 40Hz 时钟正弦 / CH2 15Hz PWM / CH3 60Hz 突发载波 / CH4 25Hz 斜坡。
// ============================================================================
import {
    Root, Flex, View, Text, Trend, State, HostState, ref, channel, getProp,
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
    cursors: true,       // 双 X / 双 Y 测量光标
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

// ── 应用层：示波器测量光标（双 X 垂直 / 双 Y 水平）────────────────────────────
// 定位约定：Trend 固定配置（928×680、yMin=-4/yMax=4、8 分度、labelFontSize=11、
// valueFormat="%.1f"、无右轴、顶部图例），其绘图区在 Trend frame 内恒为下列矩形；
// 缩放/平移/平滑滚动不改变绘图区，因此覆盖层可用绝对坐标稳定对齐。光标语义
// （ΔX / 1/ΔX / ΔY / 单位 V）属于本示例应用层，不进入通用 Trend 组件。
const PLOT = { x: 26, y: 25, w: 902, h: 636, yMin: -4, yMax: 4 };
const CURSOR_COLOR = '#FF9F43';

// 光标位置：X 为绘图区归一化比例（0..1），Y 为左轴电压值（V）
const cur = new State({ x1: 0.28, x2: 0.68, y1: -1.44, y2: 1.44, effWin: 0.5 });
const dragState = { start: 0 };

// 轮询 Trend 当前有效时间窗（滚轮/双指缩放后更新 ΔX / 1/ΔX 读数）
setInterval(() => {
    try {
        const v = parseFloat(getProp('scopeTrend', 'effectiveTimeWindow'));
        if (isFinite(v) && v > 0 && Math.abs(v - cur.effWin) > 0.0005) cur.effWin = v;
    } catch (e) { /* 节点尚未挂载时忽略 */ }
}, 120);

const clampV = (v, lo, hi) => Math.max(lo, Math.min(hi, v));
const cursorPx = (ratio) => PLOT.x + clampV(ratio, 0, 1) * PLOT.w;
const cursorPy = (value) => {
    const v = clampV(value, PLOT.yMin, PLOT.yMax);
    return PLOT.y + (1 - (v - PLOT.yMin) / (PLOT.yMax - PLOT.yMin)) * PLOT.h;
};
const beginDragX = (which) => { dragState.start = which === 1 ? cur.x1 : cur.x2; };
const moveDragX = (e, which) => {
    const r = clampV(dragState.start + (e.dx || 0) / PLOT.w, 0, 1);
    if (which === 1) cur.x1 = r; else cur.x2 = r;
};
const beginDragY = (which) => { dragState.start = which === 1 ? cur.y1 : cur.y2; };
const moveDragY = (e, which) => {
    const span = PLOT.yMax - PLOT.yMin;
    const v = clampV(dragState.start - (e.dy || 0) / PLOT.h * span, PLOT.yMin, PLOT.yMax);
    if (which === 1) cur.y1 = v; else cur.y2 = v;
};

function fmtCursorTime(ratio, winSec) {
    const sec = (ratio - 1) * winSec;
    if (winSec >= 5) return (sec < 0 ? '' : '+') + sec.toFixed(2) + 's';
    return Math.round(sec * 1000) + 'ms';
}
function fmtCursorSpan(spanSec, winSec) {
    if (winSec >= 5) return spanSec.toFixed(2) + 's';
    return Math.round(spanSec * 1000) + 'ms';
}
function fmtCursorFreq(spanSec) {
    if (!(spanSec > 1e-9)) return '—';
    const hz = 1 / spanSec;
    if (hz >= 1e6) return (hz / 1e6).toFixed(2) + 'MHz';
    if (hz >= 1e3) return (hz / 1e3).toFixed(2) + 'kHz';
    return hz.toFixed(2) + 'Hz';
}
function fmtCursorVolt(v, signed) {
    return (signed && v >= 0 ? '+' : '') + v.toFixed(2) + ' V';
}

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
    if (next >= 0 && next < TIME_WINDOWS.length) {
        ui.tbIndex = next;
        cur.effWin = TIME_WINDOWS[next];    // Trend 切 timeWindow 会清除滚轮缩放覆盖
    }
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

// 应用层测量光标覆盖节点：实线细线 + 线端抓手 + 深色胶囊读数；最后放 4 个透明抓取条
// （pointerEvents auto，消耗 Pan 事件直接移动光标；其它区域 box-none 透传给 Trend）。
function cursorOverlayNodes() {
    if (!ui.cursors) return [];
    const x1 = cursorPx(cur.x1);
    const x2 = cursorPx(cur.x2);
    const y1 = cursorPy(cur.y1);
    const y2 = cursorPy(cur.y2);
    const win = cur.effWin > 0 ? cur.effWin : TIME_WINDOWS[ui.tbIndex];
    const x1Text = 'X1 ' + fmtCursorTime(cur.x1, win);
    const x2Text = 'X2 ' + fmtCursorTime(cur.x2, win);
    const dxSec = Math.abs(cur.x2 - cur.x1) * win;
    const dxText = 'ΔX ' + fmtCursorSpan(dxSec, win) + ' · 1/ΔX ' + fmtCursorFreq(dxSec);
    const y1Text = 'Y1 ' + fmtCursorVolt(cur.y1, true);
    const y2Text = 'Y2 ' + fmtCursorVolt(cur.y2, true);
    const dyText = 'ΔY ' + fmtCursorVolt(Math.abs(cur.y2 - cur.y1), false);

    const pillH = 20;
    const xPillW = 86;
    const dxPillW = 172;
    const yPillW = 90;
    const closeX = Math.abs(x2 - x1) < 132;
    const x1Left = clampV(x1 - xPillW / 2, PLOT.x + 2, PLOT.x + PLOT.w - xPillW - 2);
    const x2Left = clampV(x2 - xPillW / 2, PLOT.x + 2, PLOT.x + PLOT.w - xPillW - 2);
    const dxLeft = clampV((x1 + x2) / 2 - dxPillW / 2, PLOT.x + 2, PLOT.x + PLOT.w - dxPillW - 2);
    const x1Top = PLOT.y + 4;
    const x2Top = PLOT.y + (closeX ? 26 : 4);
    const dxTop = PLOT.y + (closeX ? 48 : 26);
    const yRightLeft = PLOT.x + PLOT.w - yPillW - 6;
    const y1Top = clampV(y1 - 23, PLOT.y + 2, PLOT.y + PLOT.h - pillH - 2);
    const y2Top = clampV(y2 + 3, PLOT.y + 2, PLOT.y + PLOT.h - pillH - 2);
    const dyTop = clampV((y1 + y2) / 2 - pillH / 2, PLOT.y + 2, PLOT.y + PLOT.h - pillH - 2);

    const line = (left, top, width, height) => View({
        position: 'absolute', left, top, width, height,
        background: CURSOR_COLOR, opacity: 0.78, pointerEvents: 'none',
    });
    const grip = (left, top, width, height) => View({
        position: 'absolute', left, top, width, height, borderRadius: 2,
        background: CURSOR_COLOR, pointerEvents: 'none',
    });
    const pill = (id, text, left, top, width) => Flex({
        id, position: 'absolute', left, top, width, height: pillH,
        alignItems: 'center', justifyContent: 'center',
        background: '#0C121A', borderWidth: 1, borderColor: CURSOR_COLOR, borderRadius: 4,
        pointerEvents: 'none',
    }, [Text({ text, fontSize: 9.5, fontWeight: 'bold', color: '#FFE2C4' })]);
    const grabX = (id, which, px) => View({
        id, position: 'absolute', left: px - 6, top: PLOT.y, width: 12, height: PLOT.h,
        cursor: 'ew-resize', background: 'rgba(255,159,67,0.001)',
        onPanBegin: () => beginDragX(which),
        onPanMove: (e) => moveDragX(e, which),
        onPanEnd: () => {},
    });
    const grabY = (id, which, py) => View({
        id, position: 'absolute', left: PLOT.x, top: py - 6, width: PLOT.w, height: 12,
        cursor: 'ns-resize', background: 'rgba(255,159,67,0.001)',
        onPanBegin: () => beginDragY(which),
        onPanMove: (e) => moveDragY(e, which),
        onPanEnd: () => {},
    });

    return [
        // 两条 X 垂直 + 两条 Y 水平细线与线端抓手
        line(x1, PLOT.y, 1, PLOT.h), line(x2, PLOT.y, 1, PLOT.h),
        line(PLOT.x, y1, PLOT.w, 1), line(PLOT.x, y2, PLOT.w, 1),
        grip(x1 - 5, PLOT.y - 2, 10, 4), grip(x2 - 5, PLOT.y - 2, 10, 4),
        grip(x1 - 5, PLOT.y + PLOT.h - 2, 10, 4), grip(x2 - 5, PLOT.y + PLOT.h - 2, 10, 4),
        grip(PLOT.x - 2, y1 - 5, 4, 10), grip(PLOT.x + PLOT.w - 2, y1 - 5, 4, 10),
        grip(PLOT.x - 2, y2 - 5, 4, 10), grip(PLOT.x + PLOT.w - 2, y2 - 5, 4, 10),
        // 读数胶囊
        pill('curLblX1', x1Text, x1Left, x1Top, xPillW),
        pill('curLblX2', x2Text, x2Left, x2Top, xPillW),
        pill('curLblDX', dxText, dxLeft, dxTop, dxPillW),
        pill('curLblY1', y1Text, yRightLeft, y1Top, yPillW),
        pill('curLblY2', y2Text, yRightLeft, y2Top, yPillW),
        pill('curLblDY', dyText, PLOT.x + 6, dyTop, yPillW),
        // 抓取条（最上层；拖动只更新光标，不透传 Trend 平移/缩放）
        grabX('curGrabX1', 1, x1), grabX('curGrabX2', 2, x2),
        grabY('curGrabY1', 1, y1), grabY('curGrabY2', 2, y2),
    ];
}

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
        // 测量光标开关（双 X 垂直 / 双 Y 水平，可拖动）
        Flex({
            direction: 'row', alignItems: 'center', justifyContent: 'center', gap: 5, width: 72, height: 30, borderRadius: 6,
            background: ui.cursors ? '#33260F' : '#111922',
            borderWidth: 1, borderColor: ui.cursors ? '#6E4C1C' : '#22303E',
            cursor: 'pointer', hover: { background: ui.cursors ? '#423014' : '#1A2838' },
            onClick: () => { ui.cursors = !ui.cursors; },
        }, [
            Text({ text: 'X/Y', fontSize: 8.5, fontWeight: 'bold', color: ui.cursors ? '#FFB454' : '#7F93A8' }),
            Text({ text: '光标', fontSize: 10, fontWeight: 'bold', color: ui.cursors ? '#FFB454' : '#8FA3B8' }),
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
        // 波形卡片（Trend 本体绘制网格/4 条曲线/图例/刻度；应用层光标覆盖其后）
        View({
            width: 946, height: 700, background: C.panel, borderRadius: 10,
            borderWidth: 1, borderColor: C.cardBorder, padding: 8,
        }, [
            View({ width: 928, height: 680 }, [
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
                // 应用层示波器测量光标（不进入通用 Trend；空白区 box-none 透传交互）
                View({
                    position: 'absolute', left: 0, top: 0, width: 928, height: 680,
                    pointerEvents: 'box-none',
                }, cursorOverlayNodes()),
            ]),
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
                    Text({ text: '拖动橙色 X/Y 光标测量 ΔX / 1/ΔX / ΔY；悬停十字线读数', fontSize: 9, color: C.faint }),
                    Text({ text: '滚轮缩放 · 拖动平移回放历史 · 双击回实时 · 点击图例切换显隐', fontSize: 9, color: C.faint }),
                    Text({ text: 'HostState → ref 直写：测量值 5Hz 刷新，不重建界面树', fontSize: 9, color: C.faint }),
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
