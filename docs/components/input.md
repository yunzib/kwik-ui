---
group: form
status: 已完成
docsite: input（五节：基础绑定 / 外观定制 / 输入约束 / onChange 实时回显 /
编程聚焦 focus·blur + Tab 遍历）
---
# Input — 单行文本输入

单行文本输入框。支持中文 IME 输入、密码遮罩模式 (●)、只读模式、
光标闪烁、键盘导航（Backspace / Delete / 方向键 / Home / End）、
聚焦边框反馈（主题 primary）。

## 专有属性

```json
{
    "value": "string",                 // 初始文本 (默认 "")
    "placeholder": "string",           // 占位符 (默认 "")
    "fontSize": "number",              // 字号 px (默认 16)
    "type": "\"text\" | \"password\" | \"number\"", // 输入类型 (默认 "text")
    "readOnly": "boolean",             // 只读模式 (默认 false)
    "maxLength": "number",             // 最大字符数 (0=不限)
    "textColor": "#rrggbb | @token",            // 文字颜色 (默认透明 → 主题 onSurface 回填)
    "placeholderColor": "#rrggbb | @token",     // 占位符颜色 (默认透明 → onSurfaceVariant 回填)
    "cursorColor": "#rrggbb | @token",          // 光标颜色 (默认透明 → primary 回填)
    "focusedBorderColor": "#rrggbb | @token",   // 聚焦边框色 (默认透明 → primary 回填)
    "onChange": "(value) => {}",       // 文本变更回调
    "onFocus": "(e) => {}",            // 获得焦点（载荷 e={mode: "text"|"number"}；点选/Tab/focus(id) 同源）
    "onBlur": "(e) => {}",             // 失去焦点（同上；Enter 提交的统一失焦同源触发）
    "onEnter": "(e) => {}"             // Enter 提交（e={value} 引擎处理后值；仅回车触发，次序 onChange→onEnter→onBlur）
}
```

> `maxLength` 按字符数（码点）计；粘贴超出剩余额度时按 UTF-8 边界截断，
> 额度已满不插入、不触发 `onChange`。粘贴同时校验字符：单行剔除换行与控制符，
> 数字模式仅保留数字/符号；显式宽高按 border-box 含 padding 测量，占位符/字号
> 参与自动宽高并在运行期修改时触发重排。

## 数字模式 (type:"number")

- 输入白名单：仅 `0-9`、`-`（仅首位）、`.`（至多一个），其余字符静默拦截
- `min` / `max` / `step`（number，可选）：提交时（回车或失焦）校验——
  越界 clamp 到 `[min,max]`，非连续时按 `step` 对齐（以 `min` 为基准）
- 空值/非法值提交 → 重置为 `"0"`
- 与 `type:"password"` 同时设置时 `password` 优先

```json
{
    "min": "number",    // 最小值 (提交时 clamp; 不设置则不限制)
    "max": "number",    // 最大值 (提交时 clamp; 不设置则不限制)
    "step": "number"    // 步进 (提交时对齐; 不设置则连续)
}
```

## 示例

```
Input({ type:"number", min:0, max:100, step:5,
        placeholder:"0~100, 步进5", width:220, height:36,
        value: ref(form, "level"), onChange: (v) => console.log(v) })
```

## 选区与鼠标交互

- **点击定位**：单击按字形边界放置光标
- **拖选**：按住左键拖动出选区高亮（主题 primary 30% 半透明），拖动被消费（祖先滚动容器不滚）；
  双向拖动均正确
- **双击选词**：连续两次点击（间隔 <400ms 且位移 <6px）选中一个词
- **Ctrl+A** 全选 / **Ctrl+X** 剪选区（无选区不操作；onChange 触发）
- **Ctrl+C**：有选区复制选区，无选区复制全值（旧语义兼容）
- 编辑/键盘导航（方向键、Home/End、输入、删除）即折叠选区
- 与 Text `selectable` / RichText / TextArea 共用全树唯一选区（他处开
  新选区时自动折叠）
- **密码模式（type:"password"）不参与选区**（拖选/双击/Ctrl+A/X/C 跳过，
  防掩码串复制歧义；Ctrl+C 不写入剪贴板）

## 焦点面（focus/blur + Tab 遍历）

- **通报**：`onFocus` / `onBlur` 载荷 `e={mode: "text"|"number"}`（输入模式，
  与会话快照同源；RichText 等无特征可聚焦件回退 `"text"`）——点选、Tab 键、
  程序化聚焦（命令面）、Enter 提交的统一失焦同源经 FocusManager 统一通路
  直派（组件内部聚焦布尔只是渲染反馈，不作为焦点事实源）
- **Enter 提交**（`onEnter`）：仅回车触发（隐式失焦永不触发），载荷
  `e={value}` 引擎处理后值——数字模式=校验后值、文本模式=当前文本；
  次序 `onChange → onEnter → onBlur`（数字模式回车即提交校验并失焦）。
  数字模式白名单对此放行：回车按"提交"消费，不入文本（此前被白名单
  静默吞掉失焦校内验的旧缺陷顺带清除）
- **命令面**（全局导出，作用任意 id 组件）：
  - `focus(id)`：聚焦指定组件（如同点选；光标随组件内聚逻辑落位）
  - `blur(id?)`：定点失焦（该 id 正持有焦点才收）；缺省失焦当前焦点
  - 聚焦边框/光标反馈由组件自身渲染（程序化聚焦不改组件内聚行为）
- **Tab 遍历**：Tab 键在 acceptsFocus 表单焦序（Input/TextArea/TextEditor/
  SpinBox 数字框）顺 W3C DOM 挂载序前移一步，Shift+Tab 后移；头尾环绕，
  无焦点或焦点在非表单节点时前移从首起/后移从末起
- **失活感知（窗口级）**：应用失焦（点其他应用/系统面板夺前台，win32
  WM_ACTIVATE WA_INACTIVE）时悬留弹层自动关闭——已注册 ESC 消费者的
  Dropdown 开合态/DateTimePicker 日历等随失活收起，复用 ESC 显式查询
  管线；窗口激活（恢复前台）无需动作

## 关联

- demo：`test/ui/input.js`（`example.exe input`）
- 通用属性与数据类型格式：[View 篇（通用属性完备实例）](view.md)
- 复用本组件数字模式的组合组件：[spinbox.md](spinbox.md)
- 多行文本输入：[textarea.md](textarea.md)
