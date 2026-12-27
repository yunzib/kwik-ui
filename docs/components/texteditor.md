---
group: ext
status: 已完成
docsite: 无（待同步）
---
# TextEditor — 富文本/文档编辑（扩展）

`ext/richtext` 提供的富文本编辑组件（独立可选扩展，`KWIK_ENABLE_RICHTEXT` 默认 `OFF`），
用于替代 `TextView` 的富文本编辑/只读阅读场景；`TextView` 保留为旧路径兼容实现。

## 架构

- 文本缓冲/选区/光标/撤销由 element 层 `TextEditSession` 承担
- `RichSidecar` 实现 `EditSidecar`：持有 `TextRun` marks（字号/字重/斜体/颜色/
  下划线/删除线/链接），由会话在每次文本变更后同步；文本变更与 sidecar 变更进入
  同一 `UndoStep` 原子撤销/重做（局部 `RunUndo` token，非全量快照）
- `Ctrl+B/I/U` 等仅修改 marks 的操作为 sidecar-only 撤销步骤
- 多 run 排版（逐 run 塑形 + 共享基线拼行、CJK 禁则）留在扩展内部，核心不识别
  富文本语义

## 启用与示例

```bash
cmake -B build -DKWIK_ENABLE_RICHTEXT=ON
cmake --build build --target example
./build/test/example.exe texteditor
# 可选：冒烟验证（OFF 默认构建不生成该扩展目标）
cd build/test && python ../../test/tools/smoke.py texteditor --offscreen
```

```js
import { TextEditor } from 'kwikui';

TextEditor({
    width: 560, height: 420, padding: 16, lineHeight: 1.25,
    content: [
        { text: "KwiK ", fontSize: 18, fontWeight: "bold" },
        { text: "TextEditor", fontSize: 18, fontWeight: "bold", textColor: "#58a6ff" },
        { text: "\n普通文本 / ", fontSize: 14 },
        { text: "链接", fontSize: 14, link: "https://github.com/metarealm/kwik-ui" },
    ],
    placeholder: "请输入…",
    onChange: (runs) => console.log(runs),
    onLinkClick: (e) => console.log(e.url),
});
```

## 专有属性

与 `TextView` 对齐（复用 `TextViewProps`，JS 字段一致）：

```json
{
    "value": "string | ref(state, key)",     // 纯文本（非空时构造期忽略 content）
    "content": "TextRun[]",                  // 富文本 runs（text/fontSize/fontWeight/fontStyle/textColor/underline/strikethrough/link）
    "placeholder": "string",
    "placeholderColor": "#rrggbb | @token",
    "placeholderFontSize": "number",
    "readOnly": "boolean",                   // 只读（阅读态替代 TextView）
    "maxLength": "number",                   // 最大码点数（0=不限）
    "lineHeight": "number",                  // 行高倍率（默认 1.0 = 自动 1.4 倍）
    "textAlign": "\"left\" | \"center\" | \"right\"",
    "cursorColor": "#rrggbb | @token",
    "selectionColor": "#rrggbb | @token",
    "selectionPadY": "number",
    "focusedBorderColor": "#rrggbb | @token",
    "linkColor": "#rrggbb | @token",
    "highlightColor": "#rrggbb | @token",
    "onChange": "(runs) => {}",              // 富文本 runs 数组（与 TextView 同形）
    "onLinkClick": "(e) => {}"               // 链接点击 e = { url }（readOnly 或 Ctrl+点击）
}
```

## 交互与能力

- 多 run 排版/绘制：真实字重/斜体选面、下划线/删除线、链接色+下划线、
  软换行/硬换行、CJK 行首/行尾禁则、段落对齐、行高、混合字号共享基线
- 光标/选区/鼠标拖选/双击选词/`Home`/`End`/方向键（按视觉行与 x 坐标）
- 编辑：输入/删除（选区替换为单撤销单元）、`Ctrl+A/C/X/V/Z/Y`、多格式 runs
  剪贴板（`ClipboardService::getRuns/setRuns` 优先，回落纯文本粘贴）
- `Tab`：编辑态插入 4 空格（单撤销单元，不跳焦）；`Shift+Tab` / 只读态交宿主焦序遍历
- 样式：`Ctrl+B/I/U`（`UndoStep` 原子撤销）；插入继承当前 run 样式，不继承链接
- 查找高亮（paint-only）：`find` / `findPrev` / `highlightAll` /
  `setActiveMatch` / `clearHighlight` / `highlights()` / `offsetRect()`
- 内容滚动：滚轮纵向滚动（`applyScroll`），内容溢出时绘制滚动条指示；光标移动/
  输入自动滚动到可见区（`scrollY()` 可观测）
- IME：`publishedTraits()` + `applyImeText()`（最终文本替换、选区同步、`onChange`）
- 只读模式：`readOnly: true` 仅允许选择/复制/导航与链接点击
- 扩展类型显式实现 `acceptsFocus()`，点击/Tab 焦序可达（编辑与只读均可用）

## 当前边界

- blocks/HTML 导入导出、Pill/InlineBox 暂未纳入本版（v1 不做 Pill）
- 查找接口目前为 C++ API；JS 全局 `findText/textViewIds/revealText` 仍走旧
  `TextView` 兼容路径
- 与 `TextView` 的 `content` 样式/链接/查找/只读/撤销能力保持 parity；后续按
  TODO 167 阶段④第二步迁移 blocks/HTML 并收敛移除 `TextView` 公共名
- 关闭 `KWIK_ENABLE_RICHTEXT` 时不链接本扩展，核心无 marks/blocks 语义依赖
