---
group: ext
status: 已完成
docsite: 无（待同步）
---
# CodeEditor — 代码编辑/查看（扩展）

`ext/codeeditor` 提供的代码编辑/查看组件（独立可选扩展，`KWIK_ENABLE_CODEEDITOR` 默认 `OFF`）。
组合 element 层 `TextEditSession`（纯文本内核/选区/撤销），代码专属能力留在扩展内：
行号 gutter、语法高亮 paint-only overlay、活动行、`DisplayMap` 折叠投影、只读共享源。
`readOnly: true` 时替代旧 `CodeView` 用法（选择/复制/导航）。

## 启用与示例

```bash
cmake -B build -DKWIK_ENABLE_CODEEDITOR=ON
cmake --build build --target example
./build/test/example.exe codeeditor
# 可选：冒烟验证（OFF 默认构建不生成该扩展目标）
cd build/test && python ../../test/tools/smoke.py codeeditor --offscreen
```

```js
import { CodeEditor } from 'kwikui';

CodeEditor({
    width: 560, height: 420, fontSize: 13,
    value: "int main() {\n    return 0;\n}",
    language: "cpp",
    readOnly: false,
    showLineNumbers: true,
    onChange: (value) => console.log(value),
});
```

## 专有属性

```json
{
    "value": "string",                  // 源文本（支持 ref 双向绑定；变更才回填文档）
    "language": "string",               // 高亮语言："cpp"/"c"/"js"/"ts"/"python"/"go"/"rust"...；空/plain=不高亮
    "placeholder": "string",            // 空文本占位符
    "fontSize": "number",               // 文本/行号字号 px（默认 14）
    "tabSize": "number",                // 制表宽度（1..8，默认 4）
    "readOnly": "boolean",              // 只读（CodeView 替代模式，默认 false）
    "showLineNumbers": "boolean",       // 行号 gutter（默认 true）

    // 颜色（透明哨兵 = 主题语义色回填；支持 "@token"）
    "textColor": "#rrggbb | @token",            // → onSurface
    "placeholderColor": "#rrggbb | @token",     // → onSurfaceVariant
    "lineNumberColor": "#rrggbb | @token",      // → onSurfaceVariant@170
    "activeLineColor": "#rrggbb | @token",      // → primary@24
    "cursorColor": "#rrggbb | @token",          // → primary
    "focusedBorderColor": "#rrggbb | @token",   // → primary
    "keywordColor": "#rrggbb | @token",         // → primary
    "stringColor": "#rrggbb | @token",          // → #2EA043
    "numberColor": "#rrggbb | @token",          // → #D1691E
    "commentColor": "#rrggbb | @token",         // → onSurfaceVariant@160
    "background": "#rrggbb | @token",           // ViewProps → surface
    "borderColor": "#rrggbb | @token",          // ViewProps → outline
    "borderRadius": "number",                   // 默认 4
    "borderWidth": "number"                     // 默认 1
}
```

## 交互

- 聚焦后支持输入、`Backspace`/`Delete`、方向键、`Home`/`End`、`Ctrl+A/C/X/V/Z/Y`；
  有选区时输入/删除/粘贴为替换语义（单撤销单元）
- `Tab` 插入空格到下一制表位（按 `tabSize` 与当前行字节列），选区/`Shift+Tab`
  按行缩进/反缩进（单撤销单元，不跳焦）；只读态 `Tab` 不消费，交宿主焦点遍历
- 拖选、双击选词、点击定位光标；`readOnly: true` 时禁止编辑，仅允许选择/复制/导航
- 内容滚动：滚轮/触控板纵向/横向滚动（`applyScroll`），内容溢出时绘制滚动条指示；
  光标移动/输入自动滚动到可见区（`scrollX()` / `scrollY()` 可观测）
- 系统 IME：实现 `publishedTraits()`（光标矩形/选区/多行/只读）与
  `applyImeText()`（最终文本替换 + 同步选区 + `onChange`）
- `onChange` 载荷为当前文本裸 string（扩展 `attachHandlers` 接线）

## C++ API / 行为

| 接口 | 说明 |
|---|---|
| `setSource(std::shared_ptr<const std::string>)` | 只读共享源（不拷贝）；后续编辑按写时复制脱离，`isSourceShared()` 可查 |
| `setFoldSpans(std::vector<DisplaySpan>)` / `clearFoldSpans()` | 折叠/隐藏区间（视图状态，不改源文本），经 `DisplayMap` 投影；`displayMap()` 可读 |
| `setHighlighterEnabled(bool)` / `overlay()` | 语法高亮开关与当前 paint-only `TextOverlay` 数据（不进模型/撤销/复制） |
| `setValue(const std::string&)` / `value()` | 外部权威写入/读取（清空撤销历史） |
| `applyScroll(dx, dy, mode)` / `scrollX()` / `scrollY()` | 滚轮滚动入口与当前偏移（像素/行/页单位归一） |
| `displayModelLine(int)` / `lineNumberText()` | 折叠后显示行对应的模型行号（1-based）/ gutter 文本（观测面） |
| `focus()` / `blur()` / `publishedTraits()` / `applyImeText()` | 焦点与 IME 会话 |

## 边界与预算

- 折叠是 `CodeEditor` 视图状态，源文档不变；行号按模型行号显示（折叠后跳号），
  gutter 宽度按模型总行数位数计算
- 高亮只按绘制输出前景色 span；扫描预算 256KB / 最多 20000 span（大文件增量高亮、
  虚拟化按需后续）
- 当前不软换行（长行由横向滚动查看）；布局快照/滚动锚点/行级虚拟化按需后续
- 核心/element 不 include 本扩展；关闭 `KWIK_ENABLE_CODEEDITOR` 时无相关符号
