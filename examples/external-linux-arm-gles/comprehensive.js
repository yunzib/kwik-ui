/**
 * KwiK UI · Linux ARM GLES 综合测试示例
 *
 * 从示例首页底部按钮跳转进入：组件覆盖、状态绑定、表单选择、数据可视化与
 * 渐变/圆角/阴影/进度环等视觉样例；返回按钮由 ui.js 通过 onBack 注入。
 * 适配 480×800 竖屏，内容超出时纵向滚动。
 */
import {
    Root, View, Flex, Text, Button, ScrollView, Stack,
    State, ref, getWindowSize,
    Input, Checkbox, Switch, Slider, ProgressBar, ProgressRing,
    Tabs, Dropdown, RadioGroup, RadioButton, TextArea, Spinner
} from 'kwikui';

const win = getWindowSize();
const W = win ? win.width : 480;
const H = win ? win.height : 800;

const BAR_W = 6;                 // 纵向滚动条占位（ScrollView 预留条带）
const PAGE_W = W - BAR_W;
const PAD = 18;
const CW = PAGE_W - PAD * 2;
const CARD_PAD = 16;
const ICW = CW - CARD_PAD * 2;

const ACCENTS = [
    { name: '星云紫', a: '#6366F1', b: '#22D3EE', soft: '#312E81' },
    { name: '翡翠绿', a: '#10B981', b: '#84CC16', soft: '#064E3B' },
    { name: '落日橙', a: '#F97316', b: '#F43F5E', soft: '#7C2D12' }
];

const demo = new State({
    tab: 0,
    name: 'KwiK 用户',
    volume: 68,
    notify: true,
    remember: true,
    plan: '标准版',
    theme: '星云紫',
    note: 'GLES 3.0 · ESSL 300',
    accent: 0,
    hits: 0
});

const WEEK = [
    { d: '一', v: 42 },
    { d: '二', v: 66 },
    { d: '三', v: 54 },
    { d: '四', v: 82 },
    { d: '五', v: 72 },
    { d: '六', v: 94 },
    { d: '日', v: 63 }
];

function pill(text, bg, color) {
    return Flex({
        direction: 'row', alignItems: 'center', justifyContent: 'center',
        height: 26, padding: [0, 10, 0, 10], borderRadius: 13, background: bg
    }, [Text({ text, fontSize: 11, fontWeight: 'medium', color })]);
}

function tag(text, color) {
    return Flex({
        direction: 'row', alignItems: 'center', gap: 6,
        height: 30, padding: [0, 11, 0, 11], borderRadius: 15,
        background: '#0F172A', borderWidth: 1, borderColor: '#243247'
    }, [
        View({ width: 6, height: 6, borderRadius: 3, background: color }),
        Text({ text, fontSize: 11.5, color: '#CBD5E1' })
    ]);
}

function card(title, subtitle, right, children) {
    const head = [
        Flex({ direction: 'column' }, [
            Text({ text: title, fontSize: 18, fontWeight: 'bold', color: '#F8FAFC' }),
            ...(subtitle ? [Text({ text: subtitle, fontSize: 11.5, color: '#7C8BA1', margin: [3, 0, 0, 0] })] : [])
        ])
    ];
    if (right) head.push(right);
    return View({
        width: CW, background: '#0E1525', borderRadius: 24,
        borderWidth: 1, borderColor: '#1E293B', padding: CARD_PAD,
        margin: [0, 0, 14, 0], shadow: '0 10 24 rgba(0,0,0,0.24)'
    }, [
        Flex({
            direction: 'row', width: ICW, alignItems: 'center',
            justifyContent: 'spaceBetween', margin: [0, 0, 12, 0]
        }, head),
        ...children
    ]);
}

function metricTile(label, value, sub, color) {
    const tw = Math.floor((CW - 20) / 3);
    return View({
        width: tw, height: 84, padding: 12, borderRadius: 18,
        background: '#0E1525', borderWidth: 1, borderColor: '#1E293B',
        shadow: '0 6 16 rgba(0,0,0,0.18)'
    }, [
        Text({ text: label, fontSize: 10.5, color: '#7C8BA1' }),
        Text({ text: value, fontSize: 23, fontWeight: 'bold', color: color, margin: [5, 0, 0, 0] }),
        Text({ text: sub, fontSize: 10, color: '#64748B', margin: [3, 0, 0, 0] })
    ]);
}

function sliderRow(label, value, color) {
    return Flex({ direction: 'column', width: ICW, margin: [0, 0, 10, 0] }, [
        Flex({ direction: 'row', width: ICW, justifyContent: 'spaceBetween', margin: [0, 0, 2, 0] }, [
            Text({ text: label, fontSize: 12, color: '#94A3B8' }),
            Text({ text: value + '%', fontSize: 12, fontWeight: 'medium', color })
        ])
    ]);
}

// ── 页头：渐变 Hero + 返回按钮 ──
function hero(onBack, accent) {
    const back = onBack || (() => {});
    return View({
        width: CW, height: 192, borderRadius: 28, overflow: 'hidden',
        gradient: `linear 135 ${accent.a} ${accent.b}`,
        margin: [0, 0, 14, 0], shadow: '0 14 32 rgba(14,165,233,0.22)'
    }, [
        View({ position: 'absolute', x: -48, y: -56, width: 184, height: 184, borderRadius: 92, background: '#FFFFFF14' }),
        View({ position: 'absolute', x: CW - 116, y: 84, width: 176, height: 176, borderRadius: 88, background: '#0EA5E92E' }),
        View({ position: 'absolute', x: CW - 72, y: -30, width: 108, height: 108, borderRadius: 54, background: '#FFFFFF1A' }),
        Flex({
            direction: 'column', width: CW, height: 192,
            padding: [14, 16, 16, 16], justifyContent: 'spaceBetween'
        }, [
            Flex({ direction: 'row', width: CW - 32, alignItems: 'center', justifyContent: 'spaceBetween' }, [
                Button({
                    text: '← 返回', width: 78, height: 34, borderRadius: 17,
                    fontSize: 13, background: '#FFFFFF26', color: '#FFFFFF',
                    borderWidth: 1, borderColor: '#FFFFFF40',
                    hoverBackground: '#FFFFFF33', pressedBackground: '#FFFFFF1A',
                    pressedScale: 0.96, onClick: back
                }),
                Flex({
                    direction: 'row', alignItems: 'center', gap: 7, height: 30,
                    padding: [0, 11, 0, 11], borderRadius: 15,
                    background: '#0B122066', borderWidth: 1, borderColor: '#FFFFFF2E'
                }, [
                    View({ width: 7, height: 7, borderRadius: 4, background: '#4ADE80' }),
                    Text({ text: '综合测试', fontSize: 11.5, color: '#E0F2FE' })
                ])
            ]),
            Flex({ direction: 'column' }, [
                Text({ text: '综合测试示例', fontSize: 31, fontWeight: 'bold', color: '#FFFFFF' }),
                Text({ text: '组件 · 布局 · 状态 · 视觉全链路演示', fontSize: 12.5, color: '#E0F2FE', margin: [5, 0, 0, 0] }),
                Flex({ direction: 'row', gap: 7, margin: [10, 0, 0, 0] }, [
                    Flex({ direction: 'row', alignItems: 'center', height: 24, padding: [0, 9, 0, 9], borderRadius: 12, background: '#FFFFFF1F' }, [
                        Text({ text: 'GLES 3.0', fontSize: 10.5, fontWeight: 'medium', color: '#FFFFFF' })
                    ]),
                    Flex({ direction: 'row', alignItems: 'center', height: 24, padding: [0, 9, 0, 9], borderRadius: 12, background: '#FFFFFF1F' }, [
                        Text({ text: '交互控件', fontSize: 10.5, fontWeight: 'medium', color: '#FFFFFF' })
                    ]),
                    Flex({ direction: 'row', alignItems: 'center', height: 24, padding: [0, 9, 0, 9], borderRadius: 12, background: '#FFFFFF1F' }, [
                        Text({ text: '数据可视化', fontSize: 10.5, fontWeight: 'medium', color: '#FFFFFF' })
                    ])
                ])
            ])
        ])
    ]);
}

// ── Tab 0：基础控件 ──
function controlsPanel(accent) {
    return [
        Flex({ direction: 'row', width: ICW, gap: 8, margin: [0, 0, 12, 0] }, [
            Button({
                text: '主按钮', flexGrow: 1, height: 42, borderRadius: 12,
                fontSize: 13, fontWeight: 'medium', background: accent.a, color: '#FFFFFF',
                hoverBackground: accent.b, pressedBackground: accent.soft,
                pressedScale: 0.96, onClick: () => { demo.hits = demo.hits + 1; }
            }),
            Button({
                text: '次按钮', flexGrow: 1, height: 42, borderRadius: 12,
                fontSize: 13, background: '#1E293B', color: '#E2E8F0',
                borderWidth: 1, borderColor: '#334155',
                hoverBackground: '#273449', pressedBackground: '#172033',
                pressedScale: 0.96, onClick: () => { demo.hits = demo.hits + 1; }
            }),
            Button({
                text: '幽灵', flexGrow: 1, height: 42, borderRadius: 12,
                fontSize: 13, background: '#0B1220', color: accent.b,
                borderWidth: 1, borderColor: accent.b,
                hoverBackground: '#22D3EE14', pressedBackground: '#22D3EE24',
                pressedScale: 0.96, onClick: () => { demo.hits = demo.hits + 1; }
            })
        ]),
        Input({
            value: ref(demo, 'name'), placeholder: '输入测试文本…',
            width: ICW, height: 44, fontSize: 13.5,
            background: '#0B1220', borderWidth: 1, borderColor: '#334155',
            borderRadius: 12, textColor: '#F8FAFC',
            placeholderColor: '#64748B', cursorColor: accent.b,
            focusedBorderColor: accent.a
        }),
        Flex({ direction: 'row', width: ICW, alignItems: 'center', justifyContent: 'spaceBetween', margin: [8, 0, 12, 0] }, [
            Text({ text: '你好，' + demo.name, fontSize: 12, color: '#94A3B8' }),
            Text({ text: '累计点击 ' + demo.hits + ' 次', fontSize: 12, color: accent.b })
        ]),
        Flex({ direction: 'row', width: ICW, alignItems: 'center', justifyContent: 'spaceBetween', margin: [0, 0, 12, 0] }, [
            Flex({ direction: 'row', alignItems: 'center', gap: 8 }, [
                Checkbox({
                    text: '记住配置', checked: ref(demo, 'remember'),
                    color: '#E2E8F0', fontSize: 13,
                    checkedColor: accent.a, checkedFillColor: accent.a,
                    checkMarkColor: '#FFFFFF'
                }),
                Switch({
                    checked: ref(demo, 'notify'), checkedColor: accent.a,
                    uncheckedColor: '#334155', thumbColor: '#FFFFFF',
                    trackHeight: 24, thumbSize: 20
                }),
                Text({ text: demo.notify ? '通知已开启' : '通知已关闭', fontSize: 11.5, color: '#94A3B8' })
            ]),
            Spinner({ color: accent.b, size: 22, strokeWidth: 3 })
        ]),
        Flex({ direction: 'row', width: ICW, justifyContent: 'spaceBetween', margin: [0, 0, 3, 0] }, [
            Text({ text: '音量 / 负载强度', fontSize: 12, color: '#94A3B8' }),
            Text({ text: demo.volume + '%', fontSize: 12, fontWeight: 'medium', color: accent.b })
        ]),
        Slider({
            value: ref(demo, 'volume'), min: 0, max: 100, step: 1,
            width: ICW, height: 30, color: accent.a, trackColor: '#1E293B',
            thumbColor: '#F8FAFC', thumbBorderColor: accent.b,
            thumbSize: 20, trackHeight: 6
        }),
        ProgressBar({
            value: demo.volume, width: ICW, color: accent.a,
            trackColor: '#1E293B', trackHeight: 8, borderRadius: 4,
            margin: [2, 0, 0, 0]
        })
    ];
}

// ── Tab 1：表单与选择 ──
function formPanel(accent) {
    return [
        Flex({ direction: 'column', width: ICW, margin: [0, 0, 12, 0] }, [
            Text({ text: '套餐选择 · Dropdown', fontSize: 12, color: '#94A3B8', margin: [0, 0, 6, 0] }),
            Dropdown({
                id: 'demoPlan', value: ref(demo, 'plan'),
                placeholder: '请选择套餐',
                items: ['轻享版', '标准版', '专业版', '旗舰版'],
                width: ICW, height: 42, fontSize: 13.5,
                background: '#F8FAFC', borderWidth: 1, borderColor: '#CBD5E1',
                borderRadius: 12, padding: [6, 10, 6, 10],
                textColor: '#0F172A', placeholderColor: '#64748B',
                arrowColor: '#64748B', menuBackground: '#F8FAFC',
                hoverBackground: '#E2E8F0', selectedBackground: '#DBEAFE',
                onChange: (e) => { demo.plan = e.value; }
            })
        ]),
        Flex({ direction: 'column', width: ICW, margin: [0, 0, 12, 0] }, [
            Text({ text: '主题风格 · RadioGroup', fontSize: 12, color: '#94A3B8', margin: [0, 0, 4, 0] }),
            RadioGroup({
                id: 'demoThemeGroup', name: 'demoTheme', selected: ref(demo, 'theme'),
                width: ICW, margin: [0, 0, 0, 0]
            }, [
                RadioButton({
                    value: '星云紫', text: '星云紫', group: 'demoTheme',
                    color: '#E2E8F0', fontSize: 12.5,
                    checkedColor: '#818CF8', dotColor: '#818CF8', uncheckedColor: '#475569'
                }),
                RadioButton({
                    value: '翡翠绿', text: '翡翠绿', group: 'demoTheme',
                    color: '#E2E8F0', fontSize: 12.5,
                    checkedColor: '#34D399', dotColor: '#34D399', uncheckedColor: '#475569'
                }),
                RadioButton({
                    value: '落日橙', text: '落日橙', group: 'demoTheme',
                    color: '#E2E8F0', fontSize: 12.5,
                    checkedColor: '#FB923C', dotColor: '#FB923C', uncheckedColor: '#475569'
                })
            ])
        ]),
        Flex({ direction: 'column', width: ICW, margin: [0, 0, 12, 0] }, [
            Text({ text: '多行文本 · TextArea', fontSize: 12, color: '#94A3B8', margin: [0, 0, 6, 0] }),
            TextArea({
                value: ref(demo, 'note'), placeholder: '输入备注…', rows: 2,
                width: ICW, fontSize: 13,
                background: '#0B1220', borderWidth: 1, borderColor: '#334155',
                borderRadius: 12, textColor: '#F8FAFC',
                placeholderColor: '#64748B', cursorColor: accent.b,
                focusedBorderColor: accent.a
            })
        ]),
        Flex({ direction: 'row', width: ICW, alignItems: 'center', justifyContent: 'spaceBetween' }, [
            tag('当前套餐 · ' + demo.plan, accent.a),
            Text({ text: '主题 · ' + demo.theme, fontSize: 11.5, color: '#94A3B8' })
        ])
    ];
}

// ── Tab 2：视觉样式 ──
function visualPanel(accent) {
    const tileW = Math.floor((ICW - 16) / 3);
    const tile = (title, sub, grad) => Flex({
        direction: 'column', width: tileW, height: 82, borderRadius: 18, padding: 12,
        gradient: grad, justifyContent: 'spaceBetween'
    }, [
        View({ width: 22, height: 22, borderRadius: 8, background: '#FFFFFF2E' }),
        Flex({ direction: 'column' }, [
            Text({ text: title, fontSize: 12.5, fontWeight: 'bold', color: '#FFFFFF' }),
            Text({ text: sub, fontSize: 10, color: '#FFFFFFCC', margin: [1, 0, 0, 0] })
        ])
    ]);
    return [
        Flex({ direction: 'row', width: ICW, gap: 8, margin: [0, 0, 12, 0] }, [
            tile('渐变卡片', 'linear 135', 'linear 135 #6366F1 #22D3EE'),
            tile('径向光晕', 'radial', 'radial #F97316 #F43F5E'),
            tile('翡翠流光', 'linear 45', 'linear 45 #10B981 #84CC16')
        ]),
        Flex({ direction: 'row', width: ICW, alignItems: 'center', gap: 8, margin: [0, 0, 12, 0] }, [
            pill('圆角 24', '#1E293B', '#CBD5E1'),
            pill('柔和阴影', accent.soft, '#E0E7FF'),
            pill('渐变填充', '#0F766E', '#CCFBF1'),
            pill('状态胶囊', '#7C2D12', '#FED7AA')
        ]),
        Flex({ direction: 'row', width: ICW, alignItems: 'center', justifyContent: 'spaceBetween', margin: [0, 0, 12, 0] }, [
            Flex({ direction: 'row', alignItems: 'center', gap: 8 }, [
                View({ width: 28, height: 28, borderRadius: 14, gradient: 'linear 135 #6366F1 #22D3EE' }),
                View({ width: 28, height: 28, borderRadius: 14, background: '#F472B6' }),
                View({ width: 28, height: 28, borderRadius: 14, background: '#FBBF24' }),
                View({ width: 28, height: 28, borderRadius: 14, background: '#34D399' }),
                View({ width: 28, height: 28, borderRadius: 14, background: '#60A5FA' })
            ]),
            Flex({ direction: 'row', alignItems: 'center', gap: 10 }, [
                Spinner({ color: accent.a, size: 20, strokeWidth: 3 }),
                Spinner({ color: accent.b, size: 20, strokeWidth: 3 }),
                Spinner({ color: '#F472B6', size: 20, strokeWidth: 3 })
            ])
        ]),
        View({
            width: ICW, height: 98, borderRadius: 18, padding: 14,
            gradient: `linear 135 ${accent.soft} #0F172A`,
            borderWidth: 1, borderColor: '#FFFFFF1A', overflow: 'hidden',
            shadow: '0 8 20 rgba(0,0,0,0.28)'
        }, [
            View({ position: 'absolute', x: ICW - 72, y: -32, width: 110, height: 110, borderRadius: 55, background: '#FFFFFF12' }),
            Text({ text: '样式组合', fontSize: 14, fontWeight: 'bold', color: '#FFFFFF' }),
            Text({ text: '渐变 + 描边 + 圆角 + 阴影 + 叠层装饰', fontSize: 11.5, color: '#CBD5E1', margin: [5, 0, 0, 0] }),
            Flex({ direction: 'row', gap: 6, margin: [10, 0, 0, 0] }, [
                View({ width: 46, height: 6, borderRadius: 3, background: accent.a }),
                View({ width: 24, height: 6, borderRadius: 3, background: accent.b }),
                View({ width: 12, height: 6, borderRadius: 3, background: '#FFFFFF4D' })
            ])
        ])
    ];
}

// ── 页面主体（根由 ui.js 统一提供 StackIndex 容器；直接入口时由下方 default 包装）──
export function comprehensiveView(onBack, visible = true) {
    const accent = ACCENTS[demo.accent % ACCENTS.length];
    const panel = demo.tab === 0 ? controlsPanel(accent)
        : demo.tab === 1 ? formPanel(accent)
        : visualPanel(accent);

    return ScrollView({
            id: 'compScroll', visible,
            direction: 'vertical', width: W, height: H,
            background: '#070B14', scrollbarThickness: BAR_W,
            scrollbarColor: '#6366F1CC', scrollbarTrackColor: '#0E1525'
        }, [
            View({ width: PAGE_W, padding: [18, PAD, 28, PAD] }, [
                hero(onBack, accent),

                // 三项指标
                Flex({ direction: 'row', width: CW, gap: 10, margin: [0, 0, 14, 0] }, [
                    metricTile('控件覆盖', '16+', '表单 / 选择 / 反馈', '#818CF8'),
                    metricTile('交互状态', String(demo.hits), 'State 实时刷新', '#22D3EE'),
                    metricTile('渲染后端', 'GLES 3.0', 'ESSL 300 · 零拷贝', '#4ADE80')
                ]),

                // 交互面板（Tabs 无子面板，仅作胶囊页签；面板内容随 State 切换）
                card('交互面板', '点击页签切换不同组件分组', pill('LIVE', '#0F766E', '#A7F3D0'), [
                    Tabs({
                        id: 'demoTabs', items: ['基础控件', '表单选择', '视觉样式'],
                        selectedIndex: demo.tab, width: ICW, height: 42,
                        fontSize: 12.5, indicatorHeight: 2,
                        tabColor: '#94A3B8', activeColor: '#F8FAFC',
                        tabBackground: '#0B1220', activeTabBackground: '#1E293B',
                        indicatorColor: accent.a, background: '#0B1220',
                        borderWidth: 1, borderColor: '#1E293B', borderRadius: 12,
                        margin: [0, 0, 14, 0],
                        onChange: (e) => { demo.tab = e.index; }
                    }),
                    ...panel
                ]),

                // 运行概览：进度环 + 三条进度条
                card('运行概览', '进度环 / 进度条随音量滑块联动', pill(demo.volume + '%', accent.soft, '#E0E7FF'), [
                    Flex({ direction: 'row', width: ICW, alignItems: 'center', gap: 16 }, [
                        ProgressRing({
                            id: 'demoRing', value: demo.volume, width: 128, height: 128,
                            startColor: accent.a, endColor: accent.b,
                            trackColor: '#1E293B', trackThickness: 16, thickness: 11
                        }, [
                            Text({
                                text: String(demo.volume), position: 'absolute',
                                top: 0, bottom: 0, left: 0, right: 0, textAlign: 'center',
                                fontSize: 31, fontWeight: 'bold', color: '#F8FAFC'
                            })
                        ]),
                        Flex({ direction: 'column', width: ICW - 144 }, [
                            Flex({ direction: 'column', margin: [0, 0, 10, 0] }, [
                                Flex({ direction: 'row', width: ICW - 144, justifyContent: 'spaceBetween', margin: [0, 0, 4, 0] }, [
                                    Text({ text: 'GPU 渲染', fontSize: 11.5, color: '#94A3B8' }),
                                    Text({ text: '86%', fontSize: 11.5, color: '#CBD5E1' })
                                ]),
                                ProgressBar({ value: 86, width: ICW - 144, color: '#22D3EE', trackColor: '#1E293B', trackHeight: 7, borderRadius: 4 })
                            ]),
                            Flex({ direction: 'column', margin: [0, 0, 10, 0] }, [
                                Flex({ direction: 'row', width: ICW - 144, justifyContent: 'spaceBetween', margin: [0, 0, 4, 0] }, [
                                    Text({ text: '内存占用', fontSize: 11.5, color: '#94A3B8' }),
                                    Text({ text: '42%', fontSize: 11.5, color: '#CBD5E1' })
                                ]),
                                ProgressBar({ value: 42, width: ICW - 144, color: '#4ADE80', trackColor: '#1E293B', trackHeight: 7, borderRadius: 4 })
                            ]),
                            Flex({ direction: 'column' }, [
                                Flex({ direction: 'row', width: ICW - 144, justifyContent: 'spaceBetween', margin: [0, 0, 4, 0] }, [
                                    Text({ text: '输入延迟', fontSize: 11.5, color: '#94A3B8' }),
                                    Text({ text: '12 ms', fontSize: 11.5, color: '#CBD5E1' })
                                ]),
                                ProgressBar({ value: 24, width: ICW - 144, color: '#FBBF24', trackColor: '#1E293B', trackHeight: 7, borderRadius: 4 })
                            ])
                        ])
                    ])
                ]),

                // 数据趋势：自绘圆角柱状图
                card('数据趋势', '本周活跃度 · 自绘渐变柱状图', pill('+18.6%', '#064E3B', '#A7F3D0'), [
                    Flex({ direction: 'row', width: ICW, alignItems: 'center', justifyContent: 'spaceBetween', margin: [0, 0, 12, 0] }, [
                        Flex({ direction: 'column' }, [
                            Text({ text: '94', fontSize: 30, fontWeight: 'bold', color: '#F8FAFC' }),
                            Text({ text: '峰值活跃度 · 周六', fontSize: 11, color: '#7C8BA1', margin: [1, 0, 0, 0] })
                        ]),
                        Flex({ direction: 'row', alignItems: 'center', gap: 10 }, [
                            Flex({ direction: 'row', alignItems: 'center', gap: 5 }, [
                                View({ width: 7, height: 7, borderRadius: 4, background: accent.a }),
                                Text({ text: '本周', fontSize: 11, color: '#94A3B8' })
                            ]),
                            Flex({ direction: 'row', alignItems: 'center', gap: 5 }, [
                                View({ width: 7, height: 7, borderRadius: 4, background: '#334155' }),
                                Text({ text: '基线', fontSize: 11, color: '#94A3B8' })
                            ])
                        ])
                    ]),
                    Flex({
                        direction: 'row', width: ICW, height: 132,
                        alignItems: 'end', justifyContent: 'spaceBetween',
                        padding: [0, 6, 0, 6]
                    }, WEEK.map((item) => Flex({
                        direction: 'column', width: 34, height: 132,
                        alignItems: 'center', justifyContent: 'end', gap: 7
                    }, [
                        View({
                            width: 22, height: Math.round(18 + item.v * 0.86), borderRadius: 11,
                            gradient: `linear 180 ${accent.b} ${accent.a}`,
                            shadow: '0 4 10 rgba(99,102,241,0.25)'
                        }),
                        Text({ text: item.d, fontSize: 10.5, color: '#7C8BA1' })
                    ])))
                ]),

                // 底部返回按钮
                Stack({
                    width: CW, height: 64, borderRadius: 20,
                    gradient: `linear 135 ${accent.a} ${accent.b}`,
                    shadow: '0 10 24 rgba(99,102,241,0.28)', cursor: 'pointer',
                    onClick: onBack || (() => {})
                }, [
                    View({ position: 'absolute', x: CW - 58, y: -26, width: 96, height: 96, borderRadius: 48, background: '#FFFFFF1F' }),
                    Flex({
                        direction: 'row', width: CW, height: 64,
                        alignItems: 'center', justifyContent: 'center', gap: 10
                    }, [
                        Text({ text: '返回示例首页', fontSize: 17, fontWeight: 'bold', color: '#FFFFFF' }),
                        Flex({
                            direction: 'row', alignItems: 'center', justifyContent: 'center',
                            width: 30, height: 30, borderRadius: 15, background: '#FFFFFF2E'
                        }, [Text({ text: '←', fontSize: 16, color: '#FFFFFF' })])
                    ])
                ]),
                Text({
                    text: 'KwiK UI · 综合测试示例 · 480×800 竖屏自适应',
                    fontSize: 11, color: '#475569', textAlign: 'center',
                    width: CW, margin: [14, 0, 0, 0]
                })
            ])
        ]);
}

export default function ComprehensivePage(onBack) {
    return Root(comprehensiveView(onBack));
}
