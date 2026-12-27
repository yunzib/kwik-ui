// TextEditor 富文本扩展示例（./example.exe texteditor；需 KWIK_ENABLE_RICHTEXT=ON）
// 左：可编辑富文本（content runs / Ctrl+B/I/U / 链接 Ctrl+点击 / 撤销）
// 右：readOnly 只读文档（替代 TextView 阅读态）+ 查找高亮由 C++/JS 命令驱动
import { Root, Flex, Text, TextEditor, State } from 'kwikui';

const state = new State({ count: 0 });

const doc = [
    { text: 'KwiK TextEditor ', fontSize: 18, fontWeight: 'bold', textColor: '#e6edf3' },
    { text: '富文本扩展', fontSize: 18, fontWeight: 'bold', textColor: '#58a6ff' },
    { text: '\n\n主编辑区由 ', fontSize: 14, textColor: '#c9d1d9' },
    { text: 'TextEditSession', fontSize: 14, fontWeight: 'medium', textColor: '#7ee787' },
    { text: ' + ', fontSize: 14, textColor: '#c9d1d9' },
    { text: 'RichSidecar', fontSize: 14, fontWeight: 'medium', textColor: '#d2a8ff' },
    { text: ' 驱动：文本缓冲/选区/撤销在核心，marks 与文本同一 UndoStep 原子同步。\n', fontSize: 14, textColor: '#c9d1d9' },
    { text: 'Ctrl+B', fontSize: 14, fontWeight: 'bold', textColor: '#ffa657' },
    { text: ' 加粗 · ', fontSize: 14, textColor: '#8b949e' },
    { text: 'Ctrl+I', fontSize: 14, fontStyle: 'italic', textColor: '#ffa657' },
    { text: ' 斜体 · ', fontSize: 14, textColor: '#8b949e' },
    { text: 'Ctrl+U', fontSize: 14, underline: true, textColor: '#ffa657' },
    { text: ' 下划线 · ', fontSize: 14, textColor: '#8b949e' },
    { text: 'strike', fontSize: 14, strikethrough: true, textColor: '#8b949e' },
    { text: ' 删除线\n', fontSize: 14, textColor: '#8b949e' },
    { text: '链接示例：', fontSize: 14, textColor: '#c9d1d9' },
    { text: 'KwiK UI 仓库', fontSize: 14, link: 'https://github.com/metarealm/kwik-ui' },
    { text: '（readOnly 或 Ctrl+点击触发 onLinkClick）\n', fontSize: 14, textColor: '#8b949e' },
    { text: '中文排版 / 软换行 / 空行 / 行高 / 对齐 与 TextView parity', fontSize: 14, textColor: '#c9d1d9' },
];

const panel = {
    width: 580,
    height: 620,
    background: '#161b22',
    borderWidth: 1,
    borderColor: '#30363d',
    borderRadius: 8,
    padding: 16,
    lineHeight: 1.25,
    selectionColor: [88, 166, 255, 90],
    cursorColor: '#58a6ff',
};

export default () => Root(Flex({
    direction: 'row',
    width: 1240,
    height: 760,
    background: '#0d1117',
    padding: 16,
    gap: 16,
}, [
    Flex({ direction: 'column', width: 580, gap: 8 }, [
        Text({ text: 'TextEditor · 可编辑富文本（content runs / 链接 / 撤销）', fontSize: 14, color: '#58a6ff' }),
        TextEditor({
            id: 'richEdit',
            ...panel,
            content: doc,
            placeholder: '请输入富文本…',
            onChange: (runs) => console.log('[richEdit] onChange runs=' + runs.length),
            onLinkClick: (e) => console.log('[richEdit] link=' + e.url),
        }),
    ]),
    Flex({ direction: 'column', width: 580, gap: 8 }, [
        Text({ text: 'TextEditor · readOnly（替代 TextView 只读阅读态）', fontSize: 14, color: '#58a6ff' }),
        TextEditor({
            id: 'richRead',
            ...panel,
            content: doc,
            readOnly: true,
            linkColor: '#58a6ff',
            highlightColor: [255, 193, 7, 90],
            onLinkClick: (e) => console.log('[richRead] link=' + e.url),
        }),
    ]),
]));
