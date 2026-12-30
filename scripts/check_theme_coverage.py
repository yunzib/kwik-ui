#!/usr/bin/env python3
"""主题字段覆盖门禁（对齐 D02 / U17：组件主题解析不再靠人工记忆补字段）。

检查 `packages/core/props.cppm` 中所有含 `Color` 成员的 `*Props` 结构体：

  1. 已接入主题的组件（THEME_COVERED）必须：
     - 对应实现文件存在 `::resolveThemeDefaults()` 定义；
     - 函数体内出现该结构体每个 Color 字段名的字符串字面量（token 解析键 /
       哨兵回填键至少命中一次，漏接字段会被静态抓出）；
     - 函数体使用 theme token 解析（resolveToken）与透明哨兵兜底
       （isTransparent），防止只做 token 不做默认回填的半套实现。
  2. 未接入主题的存量组件登记在 PENDING_THEME；新增含 Color 字段的
     *Props 必须二选一：接入主题并列入 THEME_COVERED，或显式登记为待办，
     不得静默漏接。

用法: python scripts/check_theme_coverage.py
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

for _s in (sys.stdout, sys.stderr):
    if hasattr(_s, "reconfigure"):
        _s.reconfigure(encoding="utf-8", errors="replace")

ROOT = Path(__file__).resolve().parent.parent

# 结构体 → 组件实现文件（相对仓根）
STRUCT_IMPL = {
    "ViewProps": "packages/bridge/src/element_parser.cpp",
    "ButtonStateProps": "packages/element/src/button.cpp",
    "ContainerProps": "packages/element/src/layout/list_layout.cpp",
    "InputProps": "packages/element/src/input.cpp",
    "RadioButtonProps": "packages/element/src/radiobutton.cpp",
    "CheckboxProps": "packages/element/src/checkbox.cpp",
    "TextAreaProps": "packages/element/src/textarea.cpp",
    "DropdownProps": "packages/element/src/dropdown.cpp",
    "SliderProps": "packages/element/src/slider.cpp",
    "ProgressBarProps": "packages/element/src/progressbar.cpp",
    "SwitchProps": "packages/element/src/switch.cpp",
    "LineProps": "packages/element/src/line.cpp",
    "SpinnerProps": "packages/element/src/spinner.cpp",
    "TableProps": "packages/element/src/table.cpp",
    "RichTextProps": "packages/element/src/richtext.cpp",
    "TextEditorProps": "packages/ext/texteditor/impl/texteditor.cpp",
    "TabsProps": "packages/element/src/tabs.cpp",
    "LayerProps": "packages/element/src/layer_view.cpp",
    "ScrollViewProps": "packages/element/src/scroll_view.cpp",
    "TreeMenuProps": "packages/element/src/tree_menu.cpp",
    "LazyListProps": "packages/element/src/lazy_list.cpp",
    "KeyboardProps": "packages/element/src/keyboard.cpp",
    "DateTimePickerProps": "packages/element/src/datepicker.cpp",
    "ProgressRingProps": "packages/element/src/progressring.cpp",
    "SpinBoxProps": "packages/element/src/spinbox.cpp",
}

# 已完整接入主题的组件：其全部 Color 字段均须在 resolveThemeDefaults 覆盖
THEME_COVERED = {
    "ViewProps",
    "ButtonStateProps",
    "ContainerProps",
    "InputProps",
    "RadioButtonProps",
    "CheckboxProps",
    "TextAreaProps",
    "DropdownProps",
    "SliderProps",
    "ProgressBarProps",
    "SwitchProps",
    "LineProps",
    "SpinnerProps",
    "TableProps",
    "RichTextProps",
    "TextEditorProps",
    "TabsProps",
    "LayerProps",
    "ScrollViewProps",
    "TreeMenuProps",
    "LazyListProps",
    "KeyboardProps",
    "DateTimePickerProps",
    "ProgressRingProps",
    "SpinBoxProps",
}

# 通用 ViewProps 的 background/borderColor 由 bridge 的 resolveViewPropTokens 统一解析
STRUCT_RESOLVER_FN = {
    "ViewProps": "resolveViewPropTokens",
}

# 存量组件尚未逐字段接主题（147 已完成全部迁入；新组件不得加入本表逃避门禁）
PENDING_THEME = set()


def fail(msg: str) -> None:
    print(f"[THEME-FAIL] {msg}")
    sys.exit(1)


def strip_comments(text: str) -> str:
    """删 // 与 /* */ 注释，保留字符串字面量（字段名匹配依赖字符串）。"""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c in "\"'":
            q = c
            out.append(c)
            i += 1
            while i < n:
                out.append(text[i])
                if text[i] == "\\" and i + 1 < n:
                    out.append(text[i + 1])
                    i += 2
                    continue
                if text[i] == q:
                    i += 1
                    break
                i += 1
            continue
        if c == "/" and i + 1 < n and text[i + 1] == "/":
            while i < n and text[i] != "\n":
                i += 1
            continue
        if c == "/" and i + 1 < n and text[i + 1] == "*":
            i += 2
            while i + 1 < n and not (text[i] == "*" and text[i + 1] == "/"):
                i += 1
            i += 2
            continue
        out.append(c)
        i += 1
    return "".join(out)


def parse_color_structs() -> dict[str, list[str]]:
    """解析 props.cppm 中所有含 Color 成员的 *Props 结构体及字段名（声明序）。"""
    text = strip_comments((ROOT / "packages/core/props.cppm").read_text(encoding="utf-8"))
    result: dict[str, list[str]] = {}
    for m in re.finditer(r"\bstruct\s+(\w+)\s*\{", text):
        name = m.group(1)
        if not name.endswith("Props"):
            continue
        i = m.end()
        depth = 1
        while i < len(text) and depth:
            if text[i] == "{":
                depth += 1
            elif text[i] == "}":
                depth -= 1
            i += 1
        body = text[m.end() : i - 1]
        fields = re.findall(r"\bColor\s+(\w+)\s*(?:=|;|\{)", body)
        if fields:
            result[name] = fields
    return result


def resolve_body(rel_path: str, fn_name: str = "resolveThemeDefaults") -> str | None:
    """取实现文件中解析入口函数体（去注释）。"""
    path = ROOT / rel_path
    if not path.is_file():
        return None
    text = strip_comments(path.read_text(encoding="utf-8"))
    m = re.search(re.escape(fn_name) + r"\s*\([^)]*\)\s*\{", text)
    if not m:
        return None
    i = m.end()
    depth = 1
    while i < len(text) and depth:
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
        i += 1
    return text[m.end() : i - 1]


def main() -> int:
    structs = parse_color_structs()
    if not structs:
        fail("未从 packages/core/props.cppm 解析到任何含 Color 的 *Props 结构体")

    errors: list[str] = []
    covered_checked = 0
    covered_fields = 0

    for name, fields in structs.items():
        if name in THEME_COVERED:
            rel = STRUCT_IMPL.get(name)
            if not rel:
                errors.append(f"{name}: 未在 STRUCT_IMPL 登记组件实现文件")
                continue
            body = resolve_body(rel, STRUCT_RESOLVER_FN.get(name, "resolveThemeDefaults"))
            if body is None:
                errors.append(f"{name}: {rel} 缺少 resolveThemeDefaults() 实现")
                continue
            missing = [f for f in fields if f'"{f}"' not in body]
            if missing:
                errors.append(f"{name}: resolveThemeDefaults 未覆盖颜色字段 {', '.join(missing)}")
            if "resolveToken" not in body:
                errors.append(f"{name}: resolveThemeDefaults 未解析 @token（缺少 resolveToken）")
            if name != "ViewProps" and "isTransparent" not in body:
                errors.append(f"{name}: resolveThemeDefaults 缺少透明哨兵默认回填（缺少 isTransparent）")
            covered_checked += 1
            covered_fields += len(fields)
        elif name not in PENDING_THEME:
            errors.append(
                f"{name}: 新增含 Color 字段的 *Props 未登记——请接入主题并列入 "
                "THEME_COVERED，或显式加入 PENDING_THEME"
            )

    if errors:
        fail("主题字段覆盖检查失败：\n  " + "\n  ".join(errors))

    pending = sum(len(structs[n]) for n in PENDING_THEME if n in structs)
    print(
        f"[OK] 主题字段覆盖：{covered_checked} 个已接入组件 / {covered_fields} 个 Color 字段全覆盖；"
        f"存量待迁 {len([n for n in PENDING_THEME if n in structs])} 组件 / {pending} 字段"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
