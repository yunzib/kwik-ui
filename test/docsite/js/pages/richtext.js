// ── RichText 文档页 ──
// 页契约同 view / propbus：meta + content。手稿 = docs/components/richtext.md。
// 单演示小节：TextRun[] 行内富文本（只读展示/可选/链接/查找）。
import { View, Flex, Text, RichText } from 'kwikui';
import { t } from '../lang.js';
import { pageTitle, pageDesc } from '../ui/page_parts.js';
import { propsTable } from '../ui/props_table.js';
import { section } from '../ui/page_kit.js';

export const meta = {
    id: 'richtext',
    group: 'adv',
    title: { zh: 'RichText 富文本', en: 'RichText' },
    desc: {
        zh: '基于 TextRun[] 的只读多 run 富文本展示组件：行内加粗、下划线、删除线、'
            + '独立字号与颜色、可选复制、链接与查找高亮；可编辑富文本请用 TextEditor 扩展。',
        en: 'Read-only multi-run rich text from TextRun[]: inline bold, underline, strikethrough, per-run size '
            + 'and color, selectable copy, links and find highlights; use the TextEditor extension for editing.',
    },
    props: [
        { title: { zh: '内容', en: 'Content' }, rows: [
            ['content', 'TextRun[]', '[]', { zh: '富文本 runs（只读展示）', en: 'Rich text runs' }],
            ['selectable', 'boolean', 'false', { zh: '可选中（拖选/双击选词/Ctrl+C/Ctrl+A）', en: 'Selectable (drag/double-click copy)' }],
            ['lineHeight', 'number', '1.0', { zh: '行高倍率（×行内最大字号）', en: 'Line height multiplier' }],
            ['textAlign', '"left" | "center" | "right"', 'left', { zh: '段落对齐', en: 'Paragraph alignment' }],
        ] },
        { title: { zh: 'TextRun', en: 'TextRun' }, rows: [
            ['text', 'string', "''", { zh: '文本段内容', en: 'Run text' }],
            ['fontSize / fontWeight / fontStyle', 'number / enum / enum', '16 / normal / normal', { zh: '字号 / 字重 / 斜体', en: 'Size / weight / style' }],
            ['textColor', '#rrggbb', '#000000', { zh: '文字颜色', en: 'Text color' }],
            ['underline / strikethrough', 'boolean', 'false', { zh: '下划线 / 删除线', en: 'Underline / strikethrough' }],
            ['link', 'string', "''", { zh: '行内链接 URL（强制链接色+下划线）', en: 'Inline link URL' }],
        ] },
        { title: { zh: '外观与事件', en: 'Style & Events' }, rows: [
            ['selectionColor / selectionPadY', '#rrggbb / number', 'primary@120 / 0', { zh: '选区背景色 / 上下扩展像素', en: 'Selection color / vertical pad' }],
            ['linkColor / highlightColor', '#rrggbb', 'primary / amber', { zh: '链接色 / 查找高亮色', en: 'Link / highlight color' }],
            ['onLinkClick', '(e) => {}', '-', { zh: '链接点击回调 e = { url }', en: 'Link click callback' }],
            ['onFocus / onBlur', '(e) => {}', '-', { zh: '焦点事件（selectable 时）', en: 'Focus events when selectable' }],
        ] },
        { title: { zh: '只读交互', en: 'Read-only interaction' }, rows: [
            ['指针', '拖选 / 双击选词 / 链接点击', '-', { zh: '选区经树级唯一选区服务；拖到视口边缘自动滚动', en: 'Selection via global service; edge auto-scroll' }],
            ['键盘', 'Ctrl+C / Ctrl+A', '-', { zh: '复制选区 / 全选（selectable + 聚焦）', en: 'Copy / select all when focused' }],
            ['查找', 'findText / findPrev / highlightAll / setActiveMatch / clearHighlight / revealText', '-', { zh: 'bridge 全局查找命令（paint-only 高亮）', en: 'Bridge find commands (paint-only)' }],
        ] },
    ],
};

const L = {
    s1: { zh: '行内富文本', en: 'Inline rich text' },
};

const RUNS = [
    { text: 'KwiK UI ', fontSize: 16, fontWeight: 'bold', textColor: '#0F172A' },
    { text: 'RichText ', fontSize: 16, fontWeight: 'bold', textColor: '#2563EB' },
    { text: '支持行内加粗、下划线、删除线与独立颜色；', fontSize: 14, textColor: '#475569' },
    { text: '这是下划线', fontSize: 14, textColor: '#16A34A', underline: true },
    { text: '，', fontSize: 14, textColor: '#475569' },
    { text: '这是删除线', fontSize: 14, textColor: '#E5484D', strikethrough: true },
    { text: '。', fontSize: 14, textColor: '#475569' },
];

const C1 = `RichText({
    selectable: true,
    content: [
        { text: 'KwiK UI ', fontSize: 16, fontWeight: 'bold', textColor: '#0F172A' },
        { text: 'RichText ', fontSize: 16, fontWeight: 'bold', textColor: '#2563EB' },
        { text: '下划线', fontSize: 14, underline: true },
        { text: '删除线', fontSize: 14, strikethrough: true },
    ],
});`;
const demo1 = () => [
    RichText({
        id: 'ds-richtext', content: RUNS, selectable: true,
        width: 420, height: 120, padding: 10,
        background: '#FFFFFF', borderWidth: 1, borderColor: '#E2E8F0', borderRadius: 8,
        selectionColor: '#BFDBFE',
    }),
    Text({ text: '可编辑富文本请使用 TextEditor 扩展；本演示为只读展示。', fontSize: 11, color: '#94A3B8', margin: [2, 0, 0, 0] }),
];

export const content = (innerW = 884) => [
    pageTitle(meta),
    pageDesc(meta),
    ...section(t(L.s1), demo1(), C1, innerW),
    propsTable(t, meta.props, innerW),
];
