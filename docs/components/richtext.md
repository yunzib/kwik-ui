---
group: adv
status: 已完成
docsite: 无（待同步）
---
# RichText — 只读富文本展示

基于 `TextRun[]` 的多 run 只读富文本组件（核心内置，无编辑栈/不依赖扩展）。
支持行内样式（加粗/斜体/下划线/删除线/颜色/字号）、多行软换行与 CJK 禁则、
混合字号共享基线、可选复制、行内链接与查找高亮。可编辑富文本请使用
`TextEditor` 扩展（`ext/texteditor`，`KWIK_ENABLE_TEXTEDITOR` 默认 OFF）。

## 专有属性

```json
{
    "content": "TextRun[]",                  // 初始文档 runs（只读展示）
    "selectable": "boolean",                 // 可选中（默认 false；拖选/双击选词/Ctrl+C/Ctrl+A）
    "lineHeight": "number",                  // 行高倍率 ×行内最大字号 (默认 1.0 = 自动 1.4 倍)
    "textAlign": "\"left\" | \"center\" | \"right\"",  // 段落对齐 (默认 "left")
    "selectionColor": "#rrggbb | @token",    // 选区高亮 (透明哨兵 = primary@120)
    "selectionPadY": "number",               // 选区高亮上下扩展像素（钳制行带内）
    "linkColor": "#rrggbb | @token",         // 链接文字色 (透明哨兵 = primary)
    "highlightColor": "#rrggbb | @token",    // 查找高亮色 (透明哨兵 = 琥珀 #FFC107/90)
    "onLinkClick": "(e) => {}",              // 链接点击回调 e = { url }
    "onFocus": "(e) => {}",                  // 聚焦事件（selectable 时）
    "onBlur": "(e) => {}"                    // 失焦事件
}
```

TextRun 格式：

```json
{
    "text": "string",                         // 文本段内容
    "fontSize": "number",                     // 字号 px (默认 16)
    "fontWeight": "\"thin\" … \"black\" | 100–900",  // 9 档真实字重
    "fontStyle": "\"normal\" | \"italic\" | \"oblique\"",
    "textColor": "#rrggbb | @token",          // 文字颜色 (透明 → 主题 onSurface)
    "underline": "boolean",
    "strikethrough": "boolean",
    "link": "string"                          // 行内链接 URL（强制链接色+下划线）
}
```

## 交互与能力

- **只读排版**：词回溯/字符级软换行、CJK 行首/行尾禁则、硬换行、混合字号共享基线、
  行高倍率、left/center/right 对齐；`content` 变更时未变 run 复用排版结果。
- **选区/复制**（`selectable: true`）：拖选、双击选词、`Ctrl+C` 复制、`Ctrl+A` 全选，
  拖到父 `ScrollView` 视口边缘自动滚动；选区经全树唯一选区服务（与 Text/Input/TextArea 互斥）。
- **查找高亮**：JS 全局 `findText/findPrev/highlightAll/setActiveMatch/clearHighlight/revealText`
  经能力接口适配（与 `TextEditor` 共用）；高亮 paint-only，不进文档。`textViewIds(rootId?)`
  保留兼容名，枚举子树内带 id 的可查找文本组件。
- **链接**：点击 link run 触发 `onLinkClick`（`e.url`）。
- **滚动**：组件自身不滚动，放在 `ScrollView` 中；按滚动容器视口做可见带剔除，
  自动滚底用 `setProp(scrollId, "scrollY", ...)`，`revealText` 经 `offsetRect` 定位。
- **主题**：`selectionColor/linkColor/highlightColor` 支持 `@token` 与透明哨兵回填。

## 与 TextEditor / Text 的分工

| 组件 | 定位 |
|---|---|
| `Text` | 单一样式轻量静态文本（最轻快路径） |
| `RichText` | 只读多 run 富文本展示（串口日志/聊天消息/文档阅读） |
| `TextEditor`（ext，默认 OFF） | 富文本编辑；`readOnly` 为编辑器只读字段态（保留焦点/光标/导航/选区/复制，禁输入/IME/撤销） |
| `CodeEditor`（ext，默认 OFF） | 代码/长纯文本查看（共享源、行号、语法高亮） |

## 边界

- 不做编辑/撤销/IME/光标闪烁/占位符/内部滚动条（归 `TextEditor` 或 `Input`/`TextArea`）。
- blocks/HTML/内嵌图片/Pill 暂未纳入；纯文本/代码大文档用 `CodeEditor`。
- 全局查找命令名称 `textViewIds` 为兼容旧调用保留，实现面向所有 `TextSearchTarget`。
