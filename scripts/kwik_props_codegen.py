#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""kwik_props_codegen.py — 反射缝隙的 cxx17 代码生成（表落 packages_gen17）

cxx26 主线用 P2996 静态反射（4 文件缝隙）；cxx17 经典构建无反射——本脚本
从同一事实源（.cppm）提取成员知识，生成表落 packages_gen17/（与转译树同
根，生成物禁手改，漂移用 --check 门禁拦截）：

  1. kwik/core/props_tables.gen.h
     ViewProps 生成行 reader/writer（行序 = kPropKeys 行序；手写行
     nullptr）——prop_meta.cppm 的 cxx17 分支消费
  2. kwik/core/props_members.gen.h / kwik/core/props_members_ext.gen.h
     PropsMembers<P> 特化（each = 解析用 名字+成员引用；each2 = 比较用
     平行双对象）——props_reflect / props_compare 的 cxx17 分支消费；
     ext 头由比较/解析 ext Props 的实现单元显式 include
  3. kwik/element/src/element_names.gen.h
     ElementType 枚举名表（顺序 = 枚举值）——element_type.cpp 的
     cxx17 分支消费

漂移拦截（对应 cxx26 的 consteval 编译错）：
  - 生成行名字未命中 ViewProps 成员 → 生成失败（等价 key_member throw）
  - 生成行成员类型不可表达为 TypedProp → 生成失败（等价 static_assert）
  - 表与源漂移 → --check 退出码 1（CI 新鲜度门禁）
  - 未登记结构体走 PropsMembers<P> → cxx17 编译错（主模板无 each，
    fail-loud；新结构体保持 *Props 命名即可自动入表）

用法:
  python scripts/kwik_props_codegen.py               # 表落 <root>/packages_gen17
  python scripts/kwik_props_codegen.py --out <目录>   # 落其他目录（新鲜度校验用）
  python scripts/kwik_props_codegen.py --check       # 只校验，漂移即非零退出
"""

import argparse
import re
import sys
from pathlib import Path

# *Props 命名模式之外、但被 structPropsEqual/PropsMembers 消费的结构体
# （手工增补清单——structPropsEqual<ThemeData> 等路由制造的需求）
EXTRA_STRUCTS = {"TextContent", "ColorScheme", "TextStyleToken", "TextTheme",
                 "ShapeTheme", "ThemeData"}

# ViewProps 生成行允许的成员类型 → rw 代码（对齐 prop_meta 的
# member_to_typed / typed_to_member 语义；类型串经空白归一后精确匹配）
RW_PATTERNS = {
    "float": (
        "[](const ViewProps &p) -> TypedProp { return TypedProp{static_cast<double>(p.%s)}; }",
        "[](ViewProps &p, const TypedProp &v) { p.%s = static_cast<float>(std::get<double>(v)); }",
    ),
    "bool": (
        "[](const ViewProps &p) -> TypedProp { return TypedProp{p.%s}; }",
        "[](ViewProps &p, const TypedProp &v) { p.%s = std::get<bool>(v); }",
    ),
    "Color": (
        "[](const ViewProps &p) -> TypedProp { return TypedProp{p.%s}; }",
        "[](ViewProps &p, const TypedProp &v) { p.%s = std::get<Color>(v); }",
    ),
    "EdgeInsets": (
        "[](const ViewProps &p) -> TypedProp { return TypedProp{p.%s}; }",
        "[](ViewProps &p, const TypedProp &v) { p.%s = std::get<EdgeInsets>(v); }",
    ),
    "std::optional<Transform>": (
        "[](const ViewProps &p) -> TypedProp { return TypedProp{p.%s.value_or(Transform{})}; }",
        "[](ViewProps &p, const TypedProp &v) { p.%s = std::get<Transform>(v); }",
    ),
}

HEADER_NOTE = """// ============================================================================
// {path} — 代码生成（scripts/kwik_props_codegen.py），禁手改
//
// cxx17 经典构建的反射替代表；cxx26 主线经 P2996 反射直接装配，不消费本头。
// 漂移门禁: python scripts/kwik_props_codegen.py --check
// 事实源: {src}
// ============================================================================
"""


def fail(msg):
    sys.exit(f"kwik_props_codegen: {msg}")


# ── 文本预处理 ──────────────────────────────────────────────

def strip_comments(text):
    """删 // 与 /* */ 注释；字符串字面量内不剥（默认值含 "//" 场景）。"""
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


_OPEN = {"{": 1, "(": 1, "[": 1, "<": 1}
_PAIR = {"}": "{", ")": "(", "]": "[", ">": "<"}


def top_level_split(body, sep):
    """按顶层分隔符切分（跳过字符串字面量与 {} () [] <> 嵌套）。

    `->` 先中和成占位符：lambda 体/成员访问的 `>` 会被 <> 深度配对误扣
    （本解析域内 `<`/`>` 只出现在模板实参表，`->` 是唯一裸 `>` 来源）。
    """
    body = body.replace("->", "\x01")
    parts, buf, depth = [], [], 0
    i, n = 0, len(body)
    while i < n:
        c = body[i]
        if c in "\"'":
            q = c
            buf.append(c)
            i += 1
            while i < n:
                buf.append(body[i])
                if body[i] == "\\" and i + 1 < n:
                    buf.append(body[i + 1])
                    i += 2
                    continue
                if body[i] == q:
                    i += 1
                    break
                i += 1
            continue
        hit = (c == sep and depth == 0)    # 分隔判断须先于深度更新——sep 本身可能是深度字符（如 '{'）
        if hit and sep == "=":
            # 初始化 '=' 才切分：operator== / != / <= / >= 的组成 '=' 不切
            prev = buf[-1].strip() if buf else ""
            nxt = body[i + 1] if i + 1 < n else ""
            if prev == "=" or (prev and prev in "!<>=") or nxt == "=":
                hit = False
        if c in _OPEN:
            depth += 1
        elif c in _PAIR and depth:
            depth -= 1
        if hit:
            parts.append("".join(buf))
            buf = []
        else:
            buf.append(c)
        i += 1
    if "".join(buf).strip():
        parts.append("".join(buf))
    return parts


def _match_braces(text, start):
    """text[start-1] == '{'：返回与该花括号配对的闭括号下标。"""
    depth, j = 1, start
    while depth:
        if text[j] == "{":
            depth += 1
        elif text[j] == "}":
            depth -= 1
        j += 1
    return j - 1


# ── 结构体 / 成员提取 ────────────────────────────────────────

def extract_structs(pkgs):
    """全仓 .cppm 的结构体清单：name -> {header, members:[(name, type)]}。

    收录范围：*Props 命名 + EXTRA_STRUCTS（通用解析/比较的消费面）。
    """
    re_struct = re.compile(r"\bstruct\s+(\w+)\s*(?::\s*[^{]+)?\{")
    re_directive = re.compile(r"(?m)^[ \t]*#.*$\n?")
    out = {}
    for f in sorted(pkgs.rglob("*.cppm")):
        rel = f.relative_to(pkgs).as_posix()
        header = "kwik/" + rel[: -len(".cppm")] + ".h"
        text = strip_comments(f.read_bytes().decode("utf-8-sig"))
        for m in re_struct.finditer(text):
            name = m.group(1)
            if not (name.endswith("Props") or name in EXTRA_STRUCTS):
                continue
            # 预处理指令行（#if/#else/#endif 等）无 ';' 边界，会把前后声明
            # 黏成孤儿片段——成员解析前整行剥除（#if 双臂的 == 均为函数形态，
            # 本就被跳过，双臂并见无害）
            body = re_directive.sub("", text[m.end():_match_braces(text, m.end())])
            out[name] = {"header": header, "members": parse_members(name, body, f)}
    return out


def parse_members(struct, body, f):
    """成员声明 → [(name, 归一类型)]；函数/静态/嵌套结构体一律报错（loud）。"""
    members = []
    for decl in top_level_split(body, ";"):
        if not decl.strip():
            continue
        base_type = None
        pieces = top_level_split(decl, ",")
        for piece in pieces:
            piece = piece.strip()
            if not piece:
                fail(f"{f}: {struct} 存在空声明片段")
            # 初始化（= 或 {）左侧才是 类型+名字
            left = top_level_split(piece, "=")[0]
            left = top_level_split(left, "{")[0].strip()
            if left.startswith("struct"):
                fail(f"{f}: {struct} 不支持嵌套结构体成员: {piece[:60]}")
            if "(" in left:
                if base_type is None:
                    break            # 整条声明是成员函数（含体内逗号已受嵌套保护）
                fail(f"{f}: {struct} 成员声明含函数形态: {piece[:60]}")
            left = re.sub(r"\bstatic\b", "", left).strip()
            if left.startswith("static"):
                fail(f"{f}: {struct} 不支持静态数据成员: {piece[:60]}")
            m = re.match(r"^(.+?[\s*&])(\w+)$", left, re.S)
            if m:
                type_s = re.sub(r"\s+", " ", m.group(1)).strip()
                name = m.group(2)
                if base_type is None:
                    base_type = type_s    # 多声明符（T a, b）由首片段定型
                members.append((name, type_s if base_type is type_s else base_type))
            elif base_type is not None:
                members.append((left, base_type))    # 多声明符后续片段：裸名字
            else:
                fail(f"{f}: {struct} 成员声明无法解析: {piece[:60]}")
    if not members:
        fail(f"{f}: {struct} 未解析出任何成员")
    return members


# ── kPropKeys / 枚举提取 ─────────────────────────────────────

def extract_prop_keys(pkgs):
    """prop_meta.cppm 的 kPropKeys 行序：[(name, is_handwritten)]。"""
    f = pkgs / "core" / "prop_meta.cppm"
    text = strip_comments(f.read_bytes().decode("utf-8-sig"))
    m = re.search(r"inline constexpr KeyMeta kPropKeys\[\]\s*=\s*\{", text)
    if not m:
        fail(f"{f}: 找不到 kPropKeys 表")
    end = _match_braces(text, m.end())
    rows = []
    for piece in top_level_split(text[m.end():end], ","):
        piece = piece.strip()
        if not piece:
            continue
        if not piece.startswith("{"):
            fail(f"{f}: kPropKeys 出现非行片段: {piece[:60]}")
        nm = re.search(r'"([^"]+)"', piece)
        if not nm:
            fail(f"{f}: kPropKeys 行缺名字: {piece[:60]}")
        rows.append((nm.group(1), "[](" in piece))
    if not rows:
        fail(f"{f}: kPropKeys 解析为空")
    return rows


def extract_enum_names(pkgs):
    """element_type.cppm 的 ElementType 枚举成员名（顺序 = 枚举值）。"""
    f = pkgs / "element" / "element_type.cppm"
    text = strip_comments(f.read_bytes().decode("utf-8-sig"))
    m = re.search(r"enum class ElementType\s*:\s*std::uint32_t\s*\{", text)
    if not m:
        fail(f"{f}: 找不到 ElementType 枚举")
    end = _match_braces(text, m.end())
    names = []
    for piece in top_level_split(text[m.end():end], ","):
        piece = piece.strip()
        if not piece:
            continue
        nm = re.match(r"^\w+", piece)
        if not nm:
            fail(f"{f}: 枚举成员无法解析: {piece[:60]}")
        names.append(nm.group(0))
    if not names:
        fail(f"{f}: 枚举解析为空")
    return names


# ── 三张表生成 ───────────────────────────────────────────────

def gen_props_tables(rows, view):
    """表 1：ViewProps 生成行 rw（行序 = kPropKeys；手写行 nullptr）。"""
    members = dict(view["members"])          # 名字 → 类型
    readers, writers = [], []
    for i, (name, hand) in enumerate(rows):
        if hand:
            r, w = "nullptr", "nullptr"
        else:
            if name not in members:
                fail(f"kPropKeys 生成行名字未命中 ViewProps 成员（side-table 漂移）: {name}")
            pat = RW_PATTERNS.get(members[name])
            if pat is None:
                fail(f"生成行成员类型不可表达为 TypedProp——请转手写行: {name}: {members[name]}")
            r, w = pat[0] % name, pat[1] % name
        tag = f"  /* {i:2d} {name}" + ("（手写行） */" if hand else " */")
        readers.append(f"    {r},{tag}")
        writers.append(f"    {w},")
    body = HEADER_NOTE.format(
        path="kwik/core/props_tables.gen.h",
        src="packages/core/prop_meta.cppm（kPropKeys 行序）+ packages/core/props.cppm（ViewProps 成员）")
    body += (
        "#ifndef KWIK_CORE_PROPS_TABLES_GEN_H\n"
        "#define KWIK_CORE_PROPS_TABLES_GEN_H\n\n"
        '#include "kwik/core/types.h"\n'
        '#include "kwik/core/props.h"\n\n'
        "using KW17Reader = TypedProp (*)(const ViewProps &);\n"
        "using KW17Writer = void (*)(ViewProps &, const TypedProp &);\n\n"
        "// 行序 = kPropKeys 行序（prop_meta.cppm）；手写行为 nullptr（make_meta 取\n"
        "// 语义行函数指针，不经本表）。生成行语义与 cxx26 member_to_typed /\n"
        "// typed_to_member 逐行等价。\n"
        "inline constexpr KW17Reader kW17GenReaders[] = {\n"
        + "\n".join(readers)
        + "\n};\n\n"
        "inline constexpr KW17Writer kW17GenWriters[] = {\n"
        + "\n".join(writers)
        + "\n};\n\n"
        "#endif // KWIK_CORE_PROPS_TABLES_GEN_H\n")
    return body


def gen_props_members(structs, ext=False):
    """表 2（拆两半）：PropsMembers<P> 特化（each 解析 / each2 比较）。

    core 头（props_members.gen.h）只收 packages/core 的结构体且仅 include
    props.h——props.h 是叶子（types/color_parser 链），保证 props_compare.h
    cxx17 臂经它取特化时无回环（expansion.h→flex_layout.h→props_compare.h
    的模块 DAG 在 include 世界会成环，core 叶子切开它）。
    ext 头（props_members_ext.gen.h）收 element/ext 结构体并 include 各自
    接口头，由比较/解析这些 Props 的实现单元显式 include（结构体完整 + 全
    依赖就位后再挂特化）。
    """
    if ext:
        members = {n: s for n, s in structs.items() if not s["header"].startswith("kwik/core/")}
        path = "kwik/core/props_members_ext.gen.h"
        guard = "KWIK_CORE_PROPS_MEMBERS_EXT_GEN_H"
        src = "packages/element + packages/ext 的 *Props 结构体"
    else:
        members = {n: s for n, s in structs.items() if s["header"].startswith("kwik/core/")}
        path = "kwik/core/props_members.gen.h"
        guard = "KWIK_CORE_PROPS_MEMBERS_GEN_H"
        src = "packages/core/*.cppm 的 *Props + TextContent 结构体"
    includes = sorted({"#include \"%s\"" % s["header"] for s in members.values()})
    if ext:
        includes = includes or ["#include <cstddef>"]
    lines = []
    for name in sorted(members):
        mem = members[name]["members"]
        each = ", ".join('f("%s", p.%s)' % (n, n) for n, _ in mem)
        each2 = ", ".join('f("%s", a.%s, b.%s)' % (n, n, n) for n, _ in mem)
        lines.append(
            "template <> struct PropsMembers<%s> {\n"
            "    static constexpr std::size_t count = %d;\n"
            "    template <typename F> static void each(F &&f, %s &p) {\n"
            "        %s;\n"
            "    }\n"
            "    template <typename F> static void each2(F &&f, const %s &a, const %s &b) {\n"
            "        %s;\n"
            "    }\n"
            "};" % (name, len(mem), name, each, name, name, each2))
    body = HEADER_NOTE.format(path=path, src=src)
    body += (
        "#ifndef %s\n"
        "#define %s\n\n"
        "#include <cstddef>\n\n"
        "// 结构体定义随各包接口头；本头只挂特化。未登记结构体走主模板\n"
        "// （无 each）= cxx17 编译错（fail-loud）。\n"
        % (guard, guard)
        + "\n".join(includes)
        + "\n\ntemplate <typename P> struct PropsMembers;\n\n"
        + "\n\n".join(lines)
        + "\n\n#endif // %s\n" % guard)
    return body


def gen_element_names(names):
    """表 3：ElementType 枚举名表（顺序 = 枚举值）。"""
    items = ",\n".join('    "%s"' % n for n in names)
    body = HEADER_NOTE.format(
        path="kwik/element/src/element_names.gen.h",
        src="packages/element/element_type.cppm（ElementType 枚举）")
    body += (
        "#ifndef KWIK_ELEMENT_SRC_ELEMENT_NAMES_GEN_H\n"
        "#define KWIK_ELEMENT_SRC_ELEMENT_NAMES_GEN_H\n\n"
        "#include <array>\n"
        "#include <string_view>\n\n"
        "// 枚举成员序 = 枚举值 = 表下标（与 cxx26 builtin_names() 同构）\n"
        "inline constexpr std::array<std::string_view, %d> kBuiltinNames = {\n"
        "%s,\n"
        "};\n\n"
        "#endif // KWIK_ELEMENT_SRC_ELEMENT_NAMES_GEN_H\n" % (len(names), items))
    return body


# ── 主流程 ──────────────────────────────────────────────────

def build(root):
    pkgs = root / "packages"
    structs = extract_structs(pkgs)
    if "ViewProps" not in structs:
        fail("未找到 ViewProps 结构体")
    return {
        "structs": structs,
        "view": structs["ViewProps"],
        "rows": extract_prop_keys(pkgs),
        "enum": extract_enum_names(pkgs),
    }


TARGETS = [
    ("kwik/core/props_tables.gen.h",
     lambda c: gen_props_tables(c["rows"], c["view"])),
    ("kwik/core/props_members.gen.h",
     lambda c: gen_props_members(c["structs"], ext=False)),
    ("kwik/core/props_members_ext.gen.h",
     lambda c: gen_props_members(c["structs"], ext=True)),
    ("kwik/element/src/element_names.gen.h",
     lambda c: gen_element_names(c["enum"])),
]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".", help="仓库根")
    ap.add_argument("--out", default="packages_gen17", help="表落目录（默认仓库根下 packages_gen17）")
    ap.add_argument("--check", action="store_true", help="只校验不入仓，漂移即退出 1")
    args = ap.parse_args()
    root = Path(args.root).resolve()
    out = (root / args.out).resolve()
    ctx = build(root)
    drift = []
    for rel, gen in TARGETS:
        text = gen(ctx)
        dst = out / rel
        if args.check:
            if not dst.exists() or dst.read_bytes().decode("utf-8") != text:
                drift.append(rel)
        else:
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.write_bytes(text.encode("utf-8"))
    if args.check:
        if drift:
            fail("--check 漂移: " + ", ".join(drift) + "（重跑 kwik_sync17.py 同步）")
        print("kwik_props_codegen --check OK: %d 结构体 / %d 属性行 / %d 枚举成员"
              % (len(ctx["structs"]), len(ctx["rows"]), len(ctx["enum"])))
    else:
        print("kwik_props_codegen: %d 结构体 / %d 属性行 / %d 枚举成员 → %s"
              % (len(ctx["structs"]), len(ctx["rows"]), len(ctx["enum"]), out))


if __name__ == "__main__":
    main()
