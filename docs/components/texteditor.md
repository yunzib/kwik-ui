---
group: ext
status: 已完成
docsite: 无（待同步）
---
# TextEditor — 富文本/文档编辑（扩展）

`ext/texteditor` 提供的富文本编辑扩展（独立可选扩展，`KWIK_ENABLE_TEXTEDITOR` 默认 `OFF`）。
定位：可编辑富文本 + 编辑器只读字段态；只读富文本**展示**使用核心 `RichText`。

## 架构

- 排版/绘制/命中/选区/查找高亮由 element 层共享内核 `kwik.element.text_rich`
  承担（与核心 `RichText` 共用同一实现）；本扩展不持有自己的多 run 排版循环。
- 文本缓冲/选区/光标/撤销由 element 层 `TextEditSession` 承担；`RichSidecar`
  实现 `EditSidecar`：持有 `TextRun` marks（字号/字重/斜体/颜色/下划线/删除线/链接），
  随核心文本变更由会话同步，并与文本变更进入同一 `UndoStep` 原子撤销/重做。
- `readOnly` 为编辑器只读态：保留焦点、光标、导航、选区、Copy、链接点击；
  拒绝输入、Cut、Paste、Undo/Redo、IME、拼写修改；不启光标闪烁定时器，不画光标。
- 查找命令经通用文本查找能力接口适配（与 `RichText` 共用 JS 全局命令）。

## 启用与示例

```bash
cmake -B build -DKWIK_ENABLE_TEXTEDITOR=ON
cmake --build build --target example
./build/test/example.exe texteditor
# 可选：冒烟验证（OFF 默认构建不生成该扩展目标）
cd build/test && python ../../tools/smoke.py texteditor --offscreen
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

```json
{
    "value": "string | ref(state, key)",     // 纯文本（非空时构造期忽略 content）
    "content": "TextRun[]",                  // 富文本 runs（text/fontSize/fontWeight/fontStyle/textColor/underline/strikethrough/link）
    "placeholder": "string",
    "placeholderColor": "#rrggbb | @token",
    "placeholderFontSize": "number",
    "readOnly": "boolean",                   // 只读字段态（保留选区/复制/导航，禁编辑/IME/撤销）
    "maxLength": "number",                   // 最大码点数（0=不限）
    "lineHeight": "number",                  // 行高倍率（默认 1.0 = 自动 1.4 倍）
    "textAlign": "\"left\" | \"center\" | \"right\"",
    "cursorColor": "#rrggbb | @token",
    "selectionColor": "#rrggbb | @token",
    "selectionPadY": "number",
    "focusedBorderColor": "#rrggbb | @token",
    "linkColor": "#rrggbb | @token",
    "highlightColor": "#rrggbb | @token",
    "onChange": "(runs) => {}",              // 富文本 runs 数组
    "onLinkClick": "(e) => {}"               // 链接点击 e = { url }（readOnly 或 Ctrl+点击）
}
```

## 交互与能力

- 多 run 排版/绘制（与 RichText 共用内核）：真实字重/斜体选面、下划线/删除线、
  链接色+下划线、软换行/硬换行、CJK 禁则、段落对齐、行高、混合字号共享基线。
- 光标/选区/鼠标拖选/双击选词/`Home`/`End`/方向键；编辑、删除、`Ctrl+A/C/X/V/Z/Y`、
  多格式 runs 剪贴板（`ClipboardService::getRuns/setRuns` 优先，回落纯文本粘贴）。
- 样式：`Ctrl+B/I/U`（`UndoStep` 原子撤销）；插入继承当前 run 样式，不继承链接。
- 查找高亮（paint-only）：`find/findPrev/highlightAll/setActiveMatch/clearHighlight/highlights/offsetRect`；
  `readOnly` 态保留焦点/光标/选区/复制/导航，禁输入/Cut/Paste/Undo/IME/拼写修改；
  只读不启光标闪烁定时器、不画光标（对齐 Rune `.read_only` 语义）。
- 内部纵向滚动（`applyScroll`，光标自动跟随，滚动条指示）；`revealText` 支持自身滚动定位。
- `Tab`：编辑态插入 4 空格（不跳焦）；`Shift+Tab`/只读态交焦序。

## 当前边界

- blocks/HTML 导入导出、Pill/InlineBox 暂未纳入本版。
- 只读富文本展示（日志/文档/聊天消息）优先用核心 `RichText`，不要为纯展示启用本扩展。
- 关闭 `KWIK_ENABLE_TEXTEDITOR` 时不链接本扩展，核心无 marks/编辑语义依赖。
