// ── Grid 文档页 ──
// 页契约同 view / propbus：meta + content。手稿 = docs/components/grid.md。
// 六个示例小节：基础与间距 / 自动排布 / 定位与留空 / 跨行跨列 / 格内对齐 / 组合实例。
// 示例代码与演示同构：C1–C6 逐行镜像 demo1–demo6 的构造——改演示必须
// 同步改代码，反之亦然（同 flex 页纪律）。
import { View, Flex, Text, Grid } from 'kwikui';
import { t } from '../lang.js';
import { pageTitle, pageDesc } from '../ui/page_parts.js';
import { propsTable } from '../ui/props_table.js';
import { section, label } from '../ui/page_kit.js';

export const meta = {
    id: 'grid',
    group: 'layout',
    title: { zh: 'Grid 网格', en: 'Grid' },
    desc: {
        zh: '二维网格布局：columns × rows 定义显式轨道，columnGap / rowGap 控制间距；'
            + '子项可显式写 gridRow / gridColumn 定位，也可省略坐标按 gridAutoFlow 自动排布'
            + '（row / column / dense）；gridRowSpan / gridColumnSpan 跨行跨列（占位含 gap），'
            + 'justifyItems / alignItems 控制格内对齐（默认 stretch 填满格子）；'
            + '支持轨道列表 fixed/fr/auto/%/minmax 与子项 justifySelf/alignSelf 覆盖；'
            + '不写 height 且父无界时按各行内容高自动测高。',
        en: 'Two-dimensional grid: columns × rows define explicit tracks with columnGap / '
            + 'rowGap between them; children can address cells by zero-based gridRow / gridColumn '
            + 'or omit coordinates for gridAutoFlow auto-placement (row / column / dense); '
            + 'gridRowSpan / gridColumnSpan merge cells across gaps; justifyItems / alignItems '
            + 'align items inside cells (default stretch fills the cell); without an explicit '
            + 'height and under an unbounded parent the grid sizes each auto row to its content; '
            + 'explicit tracks accept fixed / fr / auto / % / minmax and children may override alignment via justifySelf / alignSelf.',
    },
    props: [
        { title: { zh: '容器属性', en: 'Container' }, rows: [
            ['columns / rows', 'number | string | array', '1', { zh: '显式轨道：数字 = 等分 fr；或 "100px 1fr auto minmax(80px,2fr) 50%" / 数组', en: 'Explicit tracks: number = equal fr; or track string/array (100px / 1fr / auto / % / minmax)' }],
            ['columnGap', 'number', '0', { zh: '列间距 px', en: 'Column gap' }],
            ['rowGap', 'number', '0', { zh: '行间距 px', en: 'Row gap' }],
            ['gridAutoFlow', 'string', 'row', { zh: '自动排布：row / column / row dense / column dense', en: 'Auto flow: row / column / row dense / column dense' }],
            ['justifyItems', 'string', 'stretch', { zh: '格内水平对齐：start / center / end / stretch', en: 'Horizontal alignment inside a cell' }],
            ['alignItems', 'string', 'stretch', { zh: '格内垂直对齐：start / center / end / stretch（Flex 同名属性为交叉轴对齐，默认 start）', en: 'Vertical alignment inside a cell (Flex uses the same name for cross-axis alignment, default start)' }],
            ['width / height（通用）', 'number | 百分比', '-', { zh: '显式尺寸；不写 height 且父无界时按各行内容高包络测高（自动行高）', en: 'Explicit size; height falls back to per-row content when unset and the parent is unbounded' }],
        ] },
        { title: { zh: '子项属性', en: 'Child' }, rows: [
            ['gridRow / gridColumn', 'number', 'auto', { zh: '从 0 起的显式行 / 列坐标；省略或负数 = 自动排布', en: 'Zero-based explicit row / column; omitted or negative = auto placement' }],
            ['gridRowSpan / gridColumnSpan', 'number', '1', { zh: '跨行 / 跨列数（占位含中间 gap，越界夹紧到剩余轨道）', en: 'Row / column span (gaps included, clamped to remaining tracks)' }],
            ['justifySelf / alignSelf', '"auto" | "start" | "center" | "end" | "stretch"', '"auto"', { zh: '覆盖容器 justifyItems / alignItems（auto 继承）', en: 'Override container justifyItems / alignItems (auto inherits)' }],
            ['margin（子项）', 'number | [四向] | 百分比', '0', { zh: '在格内内缩；百分比基准 = 父内容宽', en: 'Inset within the cell; percentages use parent content width' }],
        ] },
    ],
};

const L = {
    s1: { zh: '基础网格与间距', en: 'Basics & gaps' },
    s2: { zh: '自动排布 gridAutoFlow', en: 'Auto-flow placement' },
    s3: { zh: '定位与留空', en: 'Positioning & holes' },
    s4: { zh: '跨行 / 跨列', en: 'Row / column spans' },
    s5: { zh: '格内对齐 justifyItems / alignItems', en: 'Item alignment inside cells' },
    s6: { zh: '组合实例', en: 'Composition' },
    hint1: { zh: '上：columns × rows 把内容区均分为等宽等高格子，子项只写坐标、不写尺寸——'
            + '自动填满所在格；columnGap / rowGap 分别控制列间与行间距。'
            + '下：不写 height 且父无界时容器高 = 各行最高子项 + 行距 + padding'
            + '（rows 1 + 子项高 44 → 总高 60，自适应条常用）',
             en: 'Top: columns × rows split the content area into equal cells; children carry '
             + 'coordinates only and always fill their cell; columnGap / rowGap separate columns '
             + 'and rows. Bottom: without height under an unbounded parent the grid sizes to the '
             + 'tallest child per row plus gaps and padding (one row of 44-high cells → 60 total)' },
    hint2: { zh: '左：默认 gridAutoFlow: "row"——未写坐标的子项从左到右填满 columns 后换行。'
            + '右：gridAutoFlow: "column"——从上到下填满 rows 后换列。'
            + 'dense 变体在每项放置时从 (0,0) 回填前面留下的空洞',
             en: 'Left: default gridAutoFlow "row" fills columns left-to-right then wraps. '
             + 'Right: gridAutoFlow "column" fills rows top-to-bottom then moves to the next column. '
             + 'Dense variants backfill earlier holes from (0,0) for every auto item' },
    hint3: { zh: 'gridRow / gridColumn 从 0 起显式定位：全部子项都写坐标时，'
            + '未放置的格子留空（本例 3×3 只放 5 格）；省略坐标的项会按 gridAutoFlow 自动填入空位',
             en: 'gridRow / gridColumn address cells from 0: when every child has explicit '
             + 'coordinates, unaddressed cells stay empty (5 of 9 filled here); children without '
             + 'coordinates are auto-placed by gridAutoFlow' },
    hint4: { zh: '跨行 / 跨列项的占位 = 格子尺寸 × span + 中间的 gap，按完整矩形占用；'
            + '自动排布会跳过被跨格覆盖的格子。本例 3×2：蓝块左侧跨两行，黄块右下跨两列',
             en: 'A span\'s footprint = cell size × span + the gaps in between and reserves the '
             + 'whole rectangle; auto placement skips cells covered by a span. Here in a 3×2 '
             + 'grid the blue block spans two rows on the left and the amber one spans two '
             + 'columns bottom-right' },
    hint5: { zh: 'justifyItems 控制格内水平对齐，alignItems 控制格内垂直对齐：start / center / '
            + 'end 按子项自身测量尺寸摆放；默认 stretch 占满格子（本例两项均设为 center，'
            + '子项写了不同宽高以便观察）',
             en: 'justifyItems aligns horizontally inside each cell and alignItems vertically: '
             + 'start / center / end place the child at its measured size; the default stretch '
             + 'fills the cell (both are center here with differently sized children)' },
    hint6: { zh: '常见骨架：顶栏跨全部 4 列、侧栏跨 2 行、主区跨 3 列、底部三格统计——'
            + '坐标与 span 自由组合',
             en: 'A typical skeleton: a full-width top bar, a two-row sidebar, a three-column '
             + 'main area and three bottom stats — coordinates and spans compose freely' },
    top: { zh: '顶栏 · span 4 cols', en: 'Top · span 4 cols' },
    side: { zh: '侧栏 · span 2 rows', en: 'Side · span 2 rows' },
    main: { zh: '主区 · span 3 cols', en: 'Main · span 3 cols' },
};

const C1 = `import { View, Text, Grid } from 'kwikui';

// 格内小标签（深字）
const label = (txt) => Text({ text: txt, fontSize: 11.5, color: '#334155', padding: [4, 0, 0, 8] });

// 3×2 均分：子项只写坐标、不写尺寸 → 自动填满所在格
Grid({ columns: 3, rows: 2, columnGap: 10, rowGap: 10,
       width: 420, height: 200, background: '#F8FAFC', padding: 8, borderRadius: 8 }, [
    View({ gridRow: 0, gridColumn: 0, background: '#BFDBFE', borderRadius: 6 }, [label('r0 c0')]),
    View({ gridRow: 0, gridColumn: 1, background: '#BBF7D0', borderRadius: 6 }, [label('r0 c1')]),
    View({ gridRow: 0, gridColumn: 2, background: '#FDE68A', borderRadius: 6 }, [label('r0 c2')]),
    View({ gridRow: 1, gridColumn: 0, background: '#FECACA', borderRadius: 6 }, [label('r1 c0')]),
    View({ gridRow: 1, gridColumn: 1, background: '#E9D5FF', borderRadius: 6 }, [label('r1 c1')]),
    View({ gridRow: 1, gridColumn: 2, background: '#BAE6FD', borderRadius: 6 }, [label('r1 c2')]),
]);

// 无显式 height：容器高 = 各行最高子项 + 行距 + padding（44 + 16 = 60）
Grid({ columns: 3, rows: 1, columnGap: 10, width: 420,
       background: '#F8FAFC', padding: 8, borderRadius: 8, margin: [12, 0, 0, 0] }, [
    View({ gridRow: 0, gridColumn: 0, height: 44, background: '#BFDBFE', borderRadius: 6 }, [label('auto h')]),
    View({ gridRow: 0, gridColumn: 1, height: 44, background: '#BBF7D0', borderRadius: 6 }, [label('auto h')]),
    View({ gridRow: 0, gridColumn: 2, height: 44, background: '#FDE68A', borderRadius: 6 }, [label('auto h')]),
]);`;

const demo1 = () => [
    Grid({ columns: 3, rows: 2, columnGap: 10, rowGap: 10, width: 420, height: 200,
           background: '#F8FAFC', padding: 8, borderRadius: 8 }, [
        View({ gridRow: 0, gridColumn: 0, background: '#BFDBFE', borderRadius: 6 }, [label('r0 c0', true)]),
        View({ gridRow: 0, gridColumn: 1, background: '#BBF7D0', borderRadius: 6 }, [label('r0 c1', true)]),
        View({ gridRow: 0, gridColumn: 2, background: '#FDE68A', borderRadius: 6 }, [label('r0 c2', true)]),
        View({ gridRow: 1, gridColumn: 0, background: '#FECACA', borderRadius: 6 }, [label('r1 c0', true)]),
        View({ gridRow: 1, gridColumn: 1, background: '#E9D5FF', borderRadius: 6 }, [label('r1 c1', true)]),
        View({ gridRow: 1, gridColumn: 2, background: '#BAE6FD', borderRadius: 6 }, [label('r1 c2', true)]),
    ]),
    Grid({ columns: 3, rows: 1, columnGap: 10, width: 420,
           background: '#F8FAFC', padding: 8, borderRadius: 8, margin: [12, 0, 0, 0] }, [
        View({ gridRow: 0, gridColumn: 0, height: 44, background: '#BFDBFE', borderRadius: 6 }, [label('auto h', true)]),
        View({ gridRow: 0, gridColumn: 1, height: 44, background: '#BBF7D0', borderRadius: 6 }, [label('auto h', true)]),
        View({ gridRow: 0, gridColumn: 2, height: 44, background: '#FDE68A', borderRadius: 6 }, [label('auto h', true)]),
    ]),
    Text({ text: t(L.hint1), fontSize: 11, color: '#94A3B8', width: 440, wordWrap: true, margin: [10, 0, 0, 0] }),
];

const C2 = `import { View, Text, Grid } from 'kwikui';

// label 定义见「基础网格与间距」一节
// 自动排布：省略 gridRow / gridColumn，按 gridAutoFlow（默认 row）依次放置
Grid({ columns: 3, rows: 2, columnGap: 6, rowGap: 6,
       width: 200, height: 120, background: '#F8FAFC', padding: 6, borderRadius: 8 }, [
    View({ background: '#BFDBFE', borderRadius: 6 }, [label('1')]),
    View({ background: '#BBF7D0', borderRadius: 6 }, [label('2')]),
    View({ background: '#FDE68A', borderRadius: 6 }, [label('3')]),
    View({ background: '#FECACA', borderRadius: 6 }, [label('4')]),
    View({ background: '#E9D5FF', borderRadius: 6 }, [label('5')]),
    View({ background: '#BAE6FD', borderRadius: 6 }, [label('6')]),
]);

// gridAutoFlow: 'column' 先纵向填满 rows 再换下一列
Grid({ columns: 3, rows: 2, columnGap: 6, rowGap: 6, gridAutoFlow: 'column',
       width: 200, height: 120, background: '#F8FAFC', padding: 6, borderRadius: 8 }, [
    View({ background: '#BFDBFE', borderRadius: 6 }, [label('1')]),
    View({ background: '#BBF7D0', borderRadius: 6 }, [label('2')]),
    View({ background: '#FDE68A', borderRadius: 6 }, [label('3')]),
    View({ background: '#FECACA', borderRadius: 6 }, [label('4')]),
    View({ background: '#E9D5FF', borderRadius: 6 }, [label('5')]),
    View({ background: '#BAE6FD', borderRadius: 6 }, [label('6')]),
]);`;

const demo2 = () => [
    Flex({ direction: 'row', gap: 12 }, [
        Grid({ columns: 3, rows: 2, columnGap: 6, rowGap: 6, width: 200, height: 120,
               background: '#F8FAFC', padding: 6, borderRadius: 8 }, [
            View({ background: '#BFDBFE', borderRadius: 6 }, [label('1', true)]),
            View({ background: '#BBF7D0', borderRadius: 6 }, [label('2', true)]),
            View({ background: '#FDE68A', borderRadius: 6 }, [label('3', true)]),
            View({ background: '#FECACA', borderRadius: 6 }, [label('4', true)]),
            View({ background: '#E9D5FF', borderRadius: 6 }, [label('5', true)]),
            View({ background: '#BAE6FD', borderRadius: 6 }, [label('6', true)]),
        ]),
        Grid({ columns: 3, rows: 2, columnGap: 6, rowGap: 6, gridAutoFlow: 'column',
               width: 200, height: 120, background: '#F8FAFC', padding: 6, borderRadius: 8 }, [
            View({ background: '#BFDBFE', borderRadius: 6 }, [label('1', true)]),
            View({ background: '#BBF7D0', borderRadius: 6 }, [label('2', true)]),
            View({ background: '#FDE68A', borderRadius: 6 }, [label('3', true)]),
            View({ background: '#FECACA', borderRadius: 6 }, [label('4', true)]),
            View({ background: '#E9D5FF', borderRadius: 6 }, [label('5', true)]),
            View({ background: '#BAE6FD', borderRadius: 6 }, [label('6', true)]),
        ]),
    ]),
    Text({ text: t(L.hint2), fontSize: 11, color: '#94A3B8', width: 440, wordWrap: true, margin: [10, 0, 0, 0] }),
];

const C3 = `import { View, Text, Grid } from 'kwikui';

// label 定义见「基础网格与间距」一节
// 定位与留空：坐标从 0 起，全部显式坐标——未放置的格子留空（3×3 只放 5 格）
Grid({ columns: 3, rows: 3, columnGap: 10, rowGap: 10,
       width: 420, height: 240, background: '#F8FAFC', padding: 8, borderRadius: 8 }, [
    View({ gridRow: 0, gridColumn: 0, background: '#BFDBFE', borderRadius: 6 }, [label('r0 c0')]),
    View({ gridRow: 0, gridColumn: 2, background: '#BBF7D0', borderRadius: 6 }, [label('r0 c2')]),
    View({ gridRow: 1, gridColumn: 1, background: '#FDE68A', borderRadius: 6 }, [label('r1 c1')]),
    View({ gridRow: 2, gridColumn: 0, background: '#FECACA', borderRadius: 6 }, [label('r2 c0')]),
    View({ gridRow: 2, gridColumn: 2, background: '#E9D5FF', borderRadius: 6 }, [label('r2 c2')]),
]);`;

const demo3 = () => [
    Grid({ columns: 3, rows: 3, columnGap: 10, rowGap: 10, width: 420, height: 240,
           background: '#F8FAFC', padding: 8, borderRadius: 8 }, [
        View({ gridRow: 0, gridColumn: 0, background: '#BFDBFE', borderRadius: 6 }, [label('r0 c0', true)]),
        View({ gridRow: 0, gridColumn: 2, background: '#BBF7D0', borderRadius: 6 }, [label('r0 c2', true)]),
        View({ gridRow: 1, gridColumn: 1, background: '#FDE68A', borderRadius: 6 }, [label('r1 c1', true)]),
        View({ gridRow: 2, gridColumn: 0, background: '#FECACA', borderRadius: 6 }, [label('r2 c0', true)]),
        View({ gridRow: 2, gridColumn: 2, background: '#E9D5FF', borderRadius: 6 }, [label('r2 c2', true)]),
    ]),
    Text({ text: t(L.hint3), fontSize: 11, color: '#94A3B8', width: 440, wordWrap: true, margin: [10, 0, 0, 0] }),
];

const C4 = `import { View, Text, Grid } from 'kwikui';

// label 定义见「基础网格与间距」一节
// 跨行 / 跨列：占位 = 格子尺寸 × span + 中间的 gap
Grid({ columns: 3, rows: 2, columnGap: 8, rowGap: 8,
       width: 420, height: 180, background: '#F8FAFC', padding: 8, borderRadius: 8 }, [
    View({ gridRow: 0, gridColumn: 0, gridRowSpan: 2, background: '#BFDBFE', borderRadius: 6 },
         [label('span 2 rows')]),
    View({ gridRow: 0, gridColumn: 1, background: '#BBF7D0', borderRadius: 6 }),
    View({ gridRow: 0, gridColumn: 2, background: '#FECACA', borderRadius: 6 }),
    View({ gridRow: 1, gridColumn: 1, gridColumnSpan: 2, background: '#FDE68A', borderRadius: 6 },
         [label('span 2 cols')]),
]);`;

const demo4 = () => [
    Grid({ columns: 3, rows: 2, columnGap: 8, rowGap: 8, width: 420, height: 180,
           background: '#F8FAFC', padding: 8, borderRadius: 8 }, [
        View({ gridRow: 0, gridColumn: 0, gridRowSpan: 2, background: '#BFDBFE', borderRadius: 6 },
             [label('span 2 rows', true)]),
        View({ gridRow: 0, gridColumn: 1, background: '#BBF7D0', borderRadius: 6 }),
        View({ gridRow: 0, gridColumn: 2, background: '#FECACA', borderRadius: 6 }),
        View({ gridRow: 1, gridColumn: 1, gridColumnSpan: 2, background: '#FDE68A', borderRadius: 6 },
             [label('span 2 cols', true)]),
    ]),
    Text({ text: t(L.hint4), fontSize: 11, color: '#94A3B8', width: 440, wordWrap: true, margin: [10, 0, 0, 0] }),
];

const C5 = `import { View, Text, Grid } from 'kwikui';

// label 定义见「基础网格与间距」一节
// 格内对齐：justifyItems 水平 / alignItems 垂直；默认 stretch 填满格子
Grid({ columns: 3, rows: 1, columnGap: 10, width: 420, height: 110,
       background: '#F8FAFC', padding: 8, borderRadius: 8,
       justifyItems: 'center', alignItems: 'center' }, [
    View({ width: 54, height: 34, background: '#BFDBFE', borderRadius: 6 }, [label('c')]),
    View({ width: 72, height: 48, background: '#BBF7D0', borderRadius: 6 }, [label('center')]),
    View({ width: 40, height: 24, background: '#FDE68A', borderRadius: 6 }, [label('s')]),
]);`;

const demo5 = () => [
    Grid({ columns: 3, rows: 1, columnGap: 10, width: 420, height: 110,
           background: '#F8FAFC', padding: 8, borderRadius: 8,
           justifyItems: 'center', alignItems: 'center' }, [
        View({ width: 54, height: 34, background: '#BFDBFE', borderRadius: 6 }, [label('c', true)]),
        View({ width: 72, height: 48, background: '#BBF7D0', borderRadius: 6 }, [label('center', true)]),
        View({ width: 40, height: 24, background: '#FDE68A', borderRadius: 6 }, [label('s', true)]),
    ]),
    Text({ text: t(L.hint5), fontSize: 11, color: '#94A3B8', width: 440, wordWrap: true, margin: [10, 0, 0, 0] }),
];

const C6 = `import { View, Text, Grid } from 'kwikui';

// label 定义见「基础网格与间距」一节
// 常见骨架：顶栏跨全部 4 列 + 侧栏跨 2 行 + 主区跨 3 列 + 底部三格统计
Grid({ columns: 4, rows: 3, columnGap: 10, rowGap: 10,
       width: 440, height: 250, background: '#F8FAFC', padding: 10, borderRadius: 8 }, [
    View({ gridRow: 0, gridColumn: 0, gridColumnSpan: 4, background: '#BFDBFE', borderRadius: 6 },
         [label('顶栏 · span 4 cols')]),
    View({ gridRow: 1, gridColumn: 0, gridRowSpan: 2, background: '#BBF7D0', borderRadius: 6 },
         [label('侧栏 · span 2 rows')]),
    View({ gridRow: 1, gridColumn: 1, gridColumnSpan: 3, background: '#FDE68A', borderRadius: 6 },
         [label('主区 · span 3 cols')]),
    View({ gridRow: 2, gridColumn: 1, background: '#FECACA', borderRadius: 6 }, [label('stat 1')]),
    View({ gridRow: 2, gridColumn: 2, background: '#E9D5FF', borderRadius: 6 }, [label('stat 2')]),
    View({ gridRow: 2, gridColumn: 3, background: '#BAE6FD', borderRadius: 6 }, [label('stat 3')]),
]);`;

const demo6 = () => [
    Grid({ columns: 4, rows: 3, columnGap: 10, rowGap: 10, width: 440, height: 250,
           background: '#F8FAFC', padding: 10, borderRadius: 8 }, [
        View({ gridRow: 0, gridColumn: 0, gridColumnSpan: 4, background: '#BFDBFE', borderRadius: 6 },
             [label(t(L.top), true)]),
        View({ gridRow: 1, gridColumn: 0, gridRowSpan: 2, background: '#BBF7D0', borderRadius: 6 },
             [label(t(L.side), true)]),
        View({ gridRow: 1, gridColumn: 1, gridColumnSpan: 3, background: '#FDE68A', borderRadius: 6 },
             [label(t(L.main), true)]),
        View({ gridRow: 2, gridColumn: 1, background: '#FECACA', borderRadius: 6 }, [label('stat 1', true)]),
        View({ gridRow: 2, gridColumn: 2, background: '#E9D5FF', borderRadius: 6 }, [label('stat 2', true)]),
        View({ gridRow: 2, gridColumn: 3, background: '#BAE6FD', borderRadius: 6 }, [label('stat 3', true)]),
    ]),
    Text({ text: t(L.hint6), fontSize: 11, color: '#94A3B8', width: 440, wordWrap: true, margin: [10, 0, 0, 0] }),
];

export const content = (innerW = 884) => [
    pageTitle(meta),
    pageDesc(meta),
    ...section(t(L.s1), demo1(), C1, innerW),
    ...section(t(L.s2), demo2(), C2, innerW),
    ...section(t(L.s3), demo3(), C3, innerW),
    ...section(t(L.s4), demo4(), C4, innerW),
    ...section(t(L.s5), demo5(), C5, innerW),
    ...section(t(L.s6), demo6(), C6, innerW),
    propsTable(t, meta.props, innerW),
];
