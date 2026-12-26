// ============================================================================
// showcase.js — KwiK Studio 展示示例（运行：example.exe showcase）
//
// 原创设备管理面板，用来集中展示框架的日常使用形态：
//   · ThemeProvider + @token 亮/暗换肤（所有内置控件跟随主题，0.6.45 主题收口）
//   · State 响应式：分类筛选 / 左侧导航视图 / 选中设备 / 自动巡检开关
//   · Flex / Gap / 圆角 / 柔和阴影 / 渐变背景 / 自绘几何图标
//   · 纯声明式卡片布局（无外部图片资源，全部由 View/Flex/Text 组合）
//
// 交互：
//   · 左侧圆形导航：总览 / 运行中 / 待机
//   · 顶部胶囊筛选：全部 / 控制器 / 传感器 / 网关
//   · 点击卡片切换右侧设备详情；右上按钮切换浅色 / 深色主题
//   · 右下「自动巡检」Switch 使用 ref 双向绑定 State
// ============================================================================
import { Root, View, Flex, Text, Button, Switch, State, ThemeProvider, theme, ref } from 'kwikui';

// ── 主题：暖纸色底 + 墨色主色，亮暗两套均覆盖 12 个语义 token ──
const lightTheme = theme({
    mode: 'light',
    colors: {
        primary: '#1F2937', onPrimary: '#FFFFFF',
        surface: '#FFFFFF', onSurface: '#1F2937',
        surfaceVariant: '#F8F5F0', onSurfaceVariant: '#7A746C',
        error: '#D9776B', onError: '#FFFFFF',
        outline: '#EAE4DC', divider: '#EAE4DC',
        disabled: '#F2EEE8', disabledText: '#B6AEA4',
    },
    shape: { borderRadius: 12 },
});

const darkTheme = theme({
    mode: 'dark',
    colors: {
        primary: '#F3F4F6', onPrimary: '#17181C',
        surface: '#1D1D25', onSurface: '#F3F4F6',
        surfaceVariant: '#141419', onSurfaceVariant: '#9B9BA7',
        error: '#F0A29B', onError: '#17181C',
        outline: '#2D2D38', divider: '#2D2D38',
        disabled: '#22222C', disabledText: '#6F6F7C',
    },
    shape: { borderRadius: 12 },
});

// ── 页面状态（模块顶层：Web/State 更新时组件工厂重建但保留运行态）──
const ui = new State({
    dark: false,
    tab: 0,              // 0=总览 1=运行中 2=待机（左侧导航）
    filter: 'all',       // 卡片分类筛选
    selected: 'arm',     // 当前选中的设备 id
    autoScan: true,      // 自动巡检开关（ref 双向绑定）
});

// ── 设备数据 ──
const DEVICES = [
    {
        id: 'arm', name: 'A1 装配机械臂', cat: '控制器', icon: 'bars', tone: 0,
        status: '运行中', online: true,
        desc: '六轴协同 · 伺服状态平稳',
        meta: '已接入 2 分钟 · 12 个关节',
        metric: '98.2%', metricLabel: '今日可用率', badge: '+1.4%',
        bars: [54, 70, 62, 78, 74, 88, 82],
    },
    {
        id: 'green', name: '温室环境站', cat: '传感器', icon: 'ring', tone: 1,
        status: '在线', online: true,
        desc: '温湿度 / CO2 / 光照 24 路',
        meta: '采样周期 5 秒 · 24 个通道',
        metric: '24.6°C', metricLabel: '当前均温', badge: '稳定',
        bars: [62, 58, 66, 60, 68, 64, 70],
    },
    {
        id: 'edge', name: '边缘网关 · 北区', cat: '网关', icon: 'dots', tone: 2,
        status: '在线', online: true,
        desc: 'Modbus / MQTT 汇聚 · 42 台',
        meta: '已连接 42 台设备 · 延迟 8 ms',
        metric: '860 kb/s', metricLabel: '实时吞吐', badge: '+12%',
        bars: [38, 52, 46, 64, 58, 76, 68],
    },
    {
        id: 'hvac', name: '洁净室空调机组', cat: '控制器', icon: 'lines', tone: 3,
        status: '待机', online: false,
        desc: '六分区送风 · 压差自动调节',
        meta: '待机 18 分钟 · 6 个分区',
        metric: '23.4°C', metricLabel: '回风温度', badge: '节能',
        bars: [44, 40, 42, 34, 32, 38, 36],
    },
];

const FILTERS = [
    { key: 'all', label: '全部', tone: 4 },
    { key: '控制器', label: '控制器', tone: 0 },
    { key: '传感器', label: '传感器', tone: 1 },
    { key: '网关', label: '网关', tone: 2 },
];

const DAY_LABELS = ['一', '二', '三', '四', '五', '六', '日'];

// ── 柔和色板（亮色粉彩 / 暗色低饱和）──
const TONES_LIGHT = [
    { bg: '#F3D9D5', ring: '#D48B84', dot: '#C97770' },
    { bg: '#F6E7C7', ring: '#D6B26B', dot: '#C9A252' },
    { bg: '#E0E8D3', ring: '#9EB58A', dot: '#8BA476' },
    { bg: '#D8EAE4', ring: '#7FB7A9', dot: '#6CA697' },
    { bg: '#E9E2F2', ring: '#B39DCF', dot: '#A188C4' },
];
const TONES_DARK = [
    { bg: '#382B2A', ring: '#D99992', dot: '#D99992' },
    { bg: '#383125', ring: '#D3B77D', dot: '#D3B77D' },
    { bg: '#2D3628', ring: '#A9BE98', dot: '#A9BE98' },
    { bg: '#263733', ring: '#8FC0B4', dot: '#8FC0B4' },
    { bg: '#302B3D', ring: '#B7A6D6', dot: '#B7A6D6' },
];

const BARS_LIGHT = ['#E7B2AB', '#ECD6A9', '#C8D8B5', '#ACD8CD', '#E7B2AB', '#ECD6A9', '#C8D8B5'];
const BARS_DARK = ['#845B57', '#84704D', '#647658', '#517B72', '#845B57', '#84704D', '#647658'];

// 主题相关的面板/轨道底色（页面底与卡片走 @token，局部粉彩/淡紫用固定双套色）
const chrome = (dark) => dark ? {
    rail: '#1A1722', panel: '#1B1924', panelBorder: '#2A2735',
    chip: '#FFFFFF10', chipStrong: '#FFFFFF1A', tile: '#FFFFFF14',
    bars: BARS_DARK, tones: TONES_DARK, live: '#86D3A8',
} : {
    rail: '#F3EDF7', panel: '#EEE8F6', panelBorder: '#E4DBEE',
    chip: '#FFFFFFB8', chipStrong: '#FFFFFF', tile: '#FFFFFFC7',
    bars: BARS_LIGHT, tones: TONES_LIGHT, live: '#5FBF8B',
};

// ── 轻量几何图标：全部由小圆角 View 组合，避免依赖图标字体 ──
function iconGlyph(kind, color, size = 18) {
    const u = size / 18;
    const s = (v) => Math.round(v * u);
    if (kind === 'grid') {
        return Flex({ direction: 'row', flexWrap: 'wrap', width: size, height: size, gap: s(3) }, [
            View({ width: s(7), height: s(7), borderRadius: s(2), background: color }),
            View({ width: s(7), height: s(7), borderRadius: s(2), background: color }),
            View({ width: s(7), height: s(7), borderRadius: s(2), background: color }),
            View({ width: s(7), height: s(7), borderRadius: s(2), background: color }),
        ]);
    }
    if (kind === 'bars') {
        return Flex({ direction: 'row', alignItems: 'end', gap: s(3), height: size }, [
            View({ width: s(4), height: s(8), borderRadius: s(2), background: color }),
            View({ width: s(4), height: s(16), borderRadius: s(2), background: color }),
            View({ width: s(4), height: s(12), borderRadius: s(2), background: color }),
        ]);
    }
    if (kind === 'ring') {
        return Flex({ direction: 'row', alignItems: 'center', justifyContent: 'center',
                      width: size, height: size, borderRadius: s(9),
                      borderWidth: Math.max(1, s(2)), borderColor: color }, [
            View({ width: s(5), height: s(5), borderRadius: s(3), background: color }),
        ]);
    }
    if (kind === 'dots') {
        return Flex({ direction: 'row', alignItems: 'center', justifyContent: 'center',
                      gap: s(3), width: size, height: size }, [
            View({ width: s(4), height: s(4), borderRadius: s(2), background: color }),
            View({ width: s(4), height: s(4), borderRadius: s(2), background: color }),
            View({ width: s(4), height: s(4), borderRadius: s(2), background: color }),
        ]);
    }
    if (kind === 'lines') {
        return Flex({ direction: 'column', justifyContent: 'center', gap: s(3),
                      width: size, height: size }, [
            View({ width: size, height: s(2), borderRadius: s(1), background: color }),
            View({ width: s(11), height: s(2), borderRadius: s(1), background: color }),
            View({ width: size, height: s(2), borderRadius: s(1), background: color }),
        ]);
    }
    // moon：用两枚错位圆形组成月牙，用于侧栏主题切换
    return View({ width: size, height: size, borderRadius: s(9), background: color });
}

// 当前视图 + 分类筛选后的设备列表
const visibleDevices = () => DEVICES.filter((d) => {
    const tabOk = ui.tab === 0 || (ui.tab === 1 ? d.online : !d.online);
    const catOk = ui.filter === 'all' || d.cat === ui.filter;
    return tabOk && catOk;
});

const ensureSelection = () => {
    const list = visibleDevices();
    if (!list.some((d) => d.id === ui.selected) && list.length) ui.selected = list[0].id;
};

const setTab = (i) => { ui.tab = i; ensureSelection(); };
const setFilter = (key) => { ui.filter = key; ensureSelection(); };

const HERO_TITLES = [
    ['让设备运行，', '一目了然。'],
    ['运行中的设备，', '尽在掌握。'],
    ['待机设备，', '随时就绪。'],
];

// ── 左侧导航按钮 ──
function railButton(active, kind, onClick, ch) {
    const color = active ? '@onPrimary' : '@onSurfaceVariant';
    // 非激活项加轻量悬停底色（嵌套 hover 仅用字面色，避免 @token 解析边界）
    const p = {
        id: 'rail-' + kind,
        direction: 'row', alignItems: 'center', justifyContent: 'center',
        width: 42, height: 42, borderRadius: 21,
        background: active ? '@primary' : 'transparent',
        cursor: 'pointer',
        onClick,
    };
    if (!active) p.hover = { background: ch.chipStrong };
    return Flex(p, [iconGlyph(kind, color, 18)]);
}

// ── 顶部胶囊筛选 ──
function filterPill(f, active, dark, ch) {
    const tone = ch.tones[f.tone];
    return Flex({
        direction: 'row', alignItems: 'center', gap: 8,
        height: 40, padding: [0, 14, 0, 14], borderRadius: 20,
        background: active ? '@primary' : '@surface',
        borderWidth: 1,
        borderColor: active ? '@primary' : '@outline',
        cursor: 'pointer',
        onClick: () => setFilter(f.key),
    }, [
        Flex({ direction: 'row', alignItems: 'center', justifyContent: 'center',
               width: 20, height: 20, borderRadius: 7,
               background: active ? '@onPrimary' : tone.bg }, [
            View({ width: 6, height: 6, borderRadius: 3,
                   background: active ? '@primary' : tone.dot }),
        ]),
        Text({ text: f.label, fontSize: 13, fontWeight: 'medium',
               color: active ? '@onPrimary' : '@onSurface' }),
    ]);
}

// ── 设备卡片 ──
function deviceCard(d, selected, dark, ch) {
    const tone = ch.tones[d.tone];
    return Flex({
        direction: 'column', justifyContent: 'space-between', alignItems: 'stretch',
        width: 375, height: 210, padding: 20, borderRadius: 24,
        background: tone.bg,
        borderWidth: selected ? 2 : 0, borderColor: tone.ring,
        cursor: 'pointer',
        shadow: dark ? '0 2px 10px rgba(0,0,0,0.28)' : '0 2px 10px rgba(31,41,55,0.04)',
        onClick: () => { ui.selected = d.id; },
    }, [
        Flex({ direction: 'column', gap: 10, alignItems: 'stretch' }, [
            Flex({ direction: 'row', alignItems: 'center', justifyContent: 'space-between' }, [
                Flex({ direction: 'row', alignItems: 'center', gap: 10 }, [
                    Flex({ direction: 'row', alignItems: 'center', justifyContent: 'center',
                           width: 36, height: 36, borderRadius: 12, background: ch.tile }, [
                        iconGlyph(d.icon, '@onSurface', 17),
                    ]),
                    Text({ text: d.cat, fontSize: 13, fontWeight: 'medium', color: '@onSurface' }),
                ]),
                Flex({ direction: 'row', alignItems: 'center', gap: 6 }, [
                    View({ width: 6, height: 6, borderRadius: 3,
                           background: d.online ? ch.live : tone.dot }),
                    Text({ text: d.status, fontSize: 11.5, color: '@onSurfaceVariant' }),
                ]),
            ]),
            Text({ text: d.name, fontSize: 23, fontWeight: 'semibold',
                   color: '@onSurface', lineHeight: 30, maxLines: 2 }),
            Text({ text: d.desc, fontSize: 12.5, color: '@onSurfaceVariant' }),
        ]),
        Flex({ direction: 'row', alignItems: 'center', justifyContent: 'space-between' }, [
            Text({ text: d.meta, fontSize: 11.5, color: '@onSurfaceVariant' }),
            Text({ text: d.metric, fontSize: 12, fontWeight: 'semibold', color: '@onSurface' }),
        ]),
    ]);
}

// ── 右侧详情面板 ──
function detailPanel(d, dark, ch) {
    const tone = ch.tones[d.tone];
    return Flex({
        direction: 'column', width: 360, height: 768, padding: 20, gap: 10, alignItems: 'stretch',
        background: ch.panel, borderRadius: 24,
        borderWidth: 1, borderColor: ch.panelBorder,
    }, [
        // 顶部：实时状态 + 主题切换
        Flex({ direction: 'row', alignItems: 'center', justifyContent: 'space-between', height: 30 }, [
            Flex({ direction: 'row', alignItems: 'center', gap: 7,
                   height: 30, padding: [0, 11, 0, 10], borderRadius: 15,
                   background: '@surface', borderWidth: 1, borderColor: '@outline' }, [
                View({ width: 7, height: 7, borderRadius: 4, background: ch.live }),
                Text({ text: '实时同步', fontSize: 11.5, color: '@onSurfaceVariant' }),
            ]),
            Button({
                text: ui.dark ? '浅色模式' : '深色模式',
                height: 30, padding: [0, 11, 0, 11], borderRadius: 15, fontSize: 11.5,
                background: '@surface', color: '@onSurface',
                borderWidth: 1, borderColor: '@outline',
                hoverBackground: '@surfaceVariant',
                onClick: () => { ui.dark = !ui.dark; },
            }),
        ]),

        // 中央设备头像
        Flex({ direction: 'row', alignItems: 'center', justifyContent: 'center', height: 82 }, [
            Flex({ direction: 'row', alignItems: 'center', justifyContent: 'center',
                   width: 78, height: 78, borderRadius: 39, background: tone.bg,
                   borderWidth: 4, borderColor: ch.panel }, [
                iconGlyph(d.icon, '@onSurface', 28),
            ]),
        ]),
        Text({ text: d.name, fontSize: 25, fontWeight: 'bold', color: '@onSurface',
               textAlign: 'center', lineHeight: 32 }),
        Text({ text: d.cat + ' · ' + d.status, fontSize: 13, color: '@onSurfaceVariant',
               textAlign: 'center' }),

        // 设备接入信息胶囊
        Flex({ direction: 'row', alignItems: 'center', gap: 10, height: 44,
               padding: [0, 12, 0, 12], borderRadius: 14,
               background: '@surface', borderWidth: 1, borderColor: '@outline' }, [
            Flex({ direction: 'row', alignItems: 'center', justifyContent: 'center',
                   width: 24, height: 24, borderRadius: 8, background: tone.bg }, [
                View({ width: 7, height: 7, borderRadius: 4, background: tone.dot }),
            ]),
            Text({ text: d.meta, fontSize: 11.5, color: '@onSurfaceVariant' }),
        ]),

        // 活动卡片：大指标 + 7 日柱状趋势（自绘圆角柱）
        Flex({ direction: 'column', height: 360, padding: 16, borderRadius: 20,
               background: '@surface', borderWidth: 1, borderColor: '@outline',
               alignItems: 'stretch' }, [
            Flex({ direction: 'row', alignItems: 'center', justifyContent: 'space-between' }, [
                Text({ text: '本周活跃', fontSize: 13, color: '@onSurfaceVariant' }),
                Flex({ direction: 'row', alignItems: 'center', justifyContent: 'center',
                       height: 26, padding: [0, 10, 0, 10], borderRadius: 13,
                       background: tone.bg }, [
                    Text({ text: d.badge, fontSize: 11, fontWeight: 'medium', color: '@onSurface' }),
                ]),
            ]),
            Flex({ direction: 'row', alignItems: 'end', gap: 8, margin: [8, 0, 0, 0] }, [
                Text({ text: d.metric, fontSize: 33, fontWeight: 'bold',
                       color: '@onSurface', lineHeight: 40 }),
                Text({ text: d.metricLabel, fontSize: 11.5, color: '@onSurfaceVariant',
                       margin: [0, 0, 0, 6] }),
            ]),
            Flex({ direction: 'row', alignItems: 'end', justifyContent: 'space-between',
                   height: 158, margin: [16, 0, 0, 0] }, d.bars.map((v, i) =>
                Flex({ direction: 'column', alignItems: 'center', gap: 8, width: 28 }, [
                    View({ width: 20, height: Math.round(30 + v * 0.72), borderRadius: 10,
                           background: ch.bars[(i + d.tone) % ch.bars.length] }),
                    Text({ text: DAY_LABELS[i], fontSize: 10.5, color: '@onSurfaceVariant' }),
                ])
            )),
        ]),

        // 自动巡检 Switch（ref 双向绑定）
        Flex({ direction: 'row', alignItems: 'center', justifyContent: 'space-between',
               height: 46, padding: [0, 12, 0, 12], borderRadius: 14,
               background: '@surface', borderWidth: 1, borderColor: '@outline' }, [
            Flex({ direction: 'column', gap: 2 }, [
                Text({ text: '自动巡检', fontSize: 12.5, fontWeight: 'medium', color: '@onSurface' }),
                Text({ text: ui.autoScan ? '每 5 分钟自动同步' : '已暂停自动同步',
                       fontSize: 10.5, color: '@onSurfaceVariant' }),
            ]),
            Switch({ checked: ref(ui, 'autoScan'), thumbColor: '@onPrimary' }),
        ]),

        Text({ text: 'KwiK UI · Declarative × Vulkan × QuickJS', fontSize: 10.5,
               color: '@onSurfaceVariant', textAlign: 'center', margin: [4, 0, 0, 0] }),
    ]);
}

// ── 页面入口 ──
export default () => {
    const dark = ui.dark;
    const ch = chrome(dark);
    const list = visibleDevices();
    const selected = DEVICES.find((d) => d.id === ui.selected) || DEVICES[0];
    return Root(
        ThemeProvider({ theme: dark ? darkTheme : lightTheme },
            Flex({
                direction: 'row', width: 1280, height: 800, gap: 16, padding: 16,
                background: '@surfaceVariant',
            }, [
                // 左侧导航圆栏
                Flex({
                    direction: 'column', alignItems: 'center', justifyContent: 'space-between',
                    width: 72, height: 768, padding: [14, 10, 14, 10], borderRadius: 24,
                    background: ch.rail, borderWidth: 1, borderColor: ch.panelBorder,
                }, [
                    Flex({ direction: 'row', alignItems: 'center', justifyContent: 'center',
                           width: 42, height: 42, borderRadius: 14, background: '@primary' }, [
                        Text({ text: 'K', fontSize: 20, fontWeight: 'bold', color: '@onPrimary' }),
                    ]),
                    Flex({ direction: 'column', alignItems: 'center', gap: 12 }, [
                        railButton(ui.tab === 0, 'grid', () => setTab(0), ch),
                        railButton(ui.tab === 1, 'bars', () => setTab(1), ch),
                        railButton(ui.tab === 2, 'ring', () => setTab(2), ch),
                    ]),
                    // 底部主题切换圆钮（月牙图标：实心圆 + 偏移遮罩）
                    Flex({
                        direction: 'row', alignItems: 'center', justifyContent: 'center',
                        width: 42, height: 42, borderRadius: 21,
                        background: ch.chip, borderWidth: 1, borderColor: ch.panelBorder,
                        cursor: 'pointer',
                        hover: { background: ch.chipStrong },
                        onClick: () => { ui.dark = !ui.dark; },
                    }, [
                        Flex({ direction: 'row', alignItems: 'center', justifyContent: 'center',
                               width: 18, height: 18 }, [
                            View({ position: 'absolute', x: 1, y: 2, width: 13, height: 13,
                                   borderRadius: 7, background: '@onSurface' }),
                            View({ position: 'absolute', x: 8, y: 0, width: 12, height: 12,
                                   borderRadius: 6, background: ch.rail }),
                        ]),
                    ]),
                ]),

                // 主内容区：标题 + 胶囊筛选 + 设备卡片
                Flex({ direction: 'column', flexGrow: 1, height: 768, alignItems: 'stretch',
                       padding: [18, 10, 16, 10] }, [
                    Text({ text: 'KWIK UI  /  设备总览', fontSize: 11, fontWeight: 'medium',
                           color: '@onSurfaceVariant' }),
                    Flex({ direction: 'column', margin: [8, 0, 20, 0] }, HERO_TITLES[ui.tab].map((line) =>
                        Text({ text: line, fontSize: 46, fontWeight: 'bold',
                               color: '@onSurface', lineHeight: 52 }))),
                    Flex({ direction: 'row', alignItems: 'center', justifyContent: 'space-between',
                           margin: [0, 0, 20, 0] }, [
                        Flex({ direction: 'row', gap: 10 }, FILTERS.map((f) =>
                            filterPill(f, ui.filter === f.key, dark, ch))),
                        Text({ text: list.length + ' 台设备', fontSize: 12, color: '@onSurfaceVariant' }),
                    ]),
                    Flex({ direction: 'row', flexWrap: 'wrap', gap: 14, width: 764, alignItems: 'start' },
                         list.map((d) => deviceCard(d, d.id === selected.id, dark, ch))),
                    Text({ text: '点击卡片切换详情 · 左侧切换视图 · 右上切换主题',
                           fontSize: 11.5, color: '@onSurfaceVariant', margin: [16, 0, 0, 0] }),
                ]),

                // 右侧详情面板
                detailPanel(selected, dark, ch),
            ])
        )
    );
};
