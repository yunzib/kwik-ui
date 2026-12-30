---
group: form
status: 已完成
docsite: switch（四节：开关列表联动 / 外观定制 / 主题 token / 命令式读写）
---
# Switch — 切换开关

胶囊形轨道 + 圆形滑块（自带投影），点击切换 checked 状态。
无文字标签（由外部 Flex 组合 Text 实现）。`ref()` 双向绑定点击即写回
State；轨道/滑块配色支持 `@token` 主题引用。

## 专有属性

```json
{
    "checked": "boolean | ref(state, key)",       // 选中状态 / 双向绑定 (点击即写回)
    "checkedColor": "#rrggbb | @token",           // 选中轨道色 (默认透明 → primary 回填)
    "uncheckedColor": "#rrggbb | @token",         // 未选中轨道色 (默认透明 → outline 回填)
    "thumbColor": "#rrggbb | @token",             // 滑块颜色 (默认透明 → 选中 onPrimary / 未选亮色 surface·暗色 onSurface 回填)
    "trackHeight": "number",                      // 轨道高度 px (默认 24, 自然宽 48)
    "thumbSize": "number",                        // 滑块直径 px (默认 20)
    "onChange": "(e) => {}"                       // 状态变更回调 e={checked: bool}
}
```

## 无内置标签

Switch 自身不渲染文字标签：需要标签文字时，由外部
[Flex](flex.md) 组合 [Text](text.md) 实现（标签 + 开关 + 状态文字一行）。

## 状态管理与回调

- 点击切换 checked；Tap 被消费不冒泡；不响应拖拽；Tab 聚焦后 Enter/Space 也可翻转
  （键盘聚焦显示胶囊焦点环，鼠标点击不显示焦点框）
- **ref 双向绑定**：`checked: ref(state, key)`——点击即时写回 State（增量更新）
- 悬停/按下默认使轨道色阶轻微压暗（统一交互态契约见 [view.md](view.md#hover--pressed-交互态)）
- 状态变更回调 `onChange`，事件形状 `e={checked: bool}`（与绑定可单独/并用）
- **命令式读写**：`getProp(id, 'checked')` → 原生布尔 `true/false`（bool
  属性类型化返回，勿与 `"true"` 字符串比较——恒不等）；`setProp(id,
  'checked', v)`（接受 `true/false/"1"/"0"`）
- **主题 token**：`checkedColor` / `uncheckedColor` / `thumbColor` 可用
  `@primary` / `@outline` / `@onSurface` 引用（需 ThemeProvider 祖先，
  见 [主题系统](../6.%20主题系统.md)）

## 关联

- demo：`test/ui/switch.js`（`example.exe switch`）
- 通用属性与数据类型格式：[View 篇（通用属性完备实例）](view.md)
