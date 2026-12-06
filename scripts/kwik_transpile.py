#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""kwik_transpile.py — .cppm/.cpp → C++17 经典头/TU 转译器

cxx26 模块源（.cppm/.cpp）是唯一事实源；本脚本在构建期把它们转译为
C++17 可编译的经典头/实现 TU。生成物一律禁手改。

用法:
  python scripts/kwik_transpile.py --root <仓库根> --out <生成根>
  （scripts/kwik_transpile.cmake 为薄封装，构建期统一走 CMake 入口）

规则（形态已审计完备，无模块分区/无私有片段）:
  ① export module kwik.x.y;        → 删行（.h 顶部统一生成 #ifndef 守卫）
  ② module kwik.x.y;（impl .cpp）  → #include "<自身接口>.h"
  ③ module;（GMF 起始）            → 删行（其后 #include 原样保留）
  ④ import std;                    → #include "kwik/std_umbrella.h"
  ⑤ import kwik.*; / export import kwik.*; → #include "<映射路径>.h"
     （表外模块名原样保留，交由编译器报错）
  ⑥ 行首 "export " 前缀删除（export using/class/inline/函数定义）
  ⑦ cxx26 模块边界守卫宏 → 删行（_GLIBCXX_INCLUDE_NEXT_C_HEADERS +
     intrin 系 included-guard）：它们专为 import std 与文本头的声明冲突
     而设；经典 TU 无 import std，保留反而饿死 __m128i 等 intrinsic
     声明（<random>→opt_random.h 直接编译失败）
  ⑧ export { ... } 导出块 → 成对删行（开/闭括号各删一行）：C++20 模块的
     分组语法，经典 TU 无意义；闭括号经花括号深度跟踪定位（朴素计数，
     块内不得含带花括号的字符串字面量——现仓导出块均为纯声明组）
  ⑨ 接口头的 ODR 投影（仅 .h 面，模块源不动）：顶层函数定义按语义分流——
     export 定义加 inline（公共唯一份语义）；非 export 定义加 static
     （模块私有 → 各 TU 内部链接）。constexpr/consteval/template 天然
     inline 不动；类内成员定义（缩进）不命中顶层锚。cxx26 模块面函数
     定义合法且唯一，无需此改写——区分正在投影时机

  路径映射: packages/<域>/<路径>.cppm → <OUT>/kwik/<域>/<路径>.h
          packages/<域>/src/x.cpp  → <OUT>/kwik/<域>/src/x.gen.cpp
          test/**/*.cpp（无 module 声明、含 kwik import 的消费源）
                                   → <OUT>/test/<相对路径>
import 按模块名映射（Pass1 扫全部 .cppm 建 名→路径 表，与源路径解耦——
kwik.animation.easing 的源在 element 包下也能正确寻址）。

转译自检（每次运行强制，不过即失败）:
  - 头守卫三件套（#ifndef/#define/#endif）齐全
  - 生成物行数 == 源行数 − 删行数 + 增行数（逐文件核对，杜绝丢行/串行）
  - 生成物零 "import " 残留、零 "export module" 残留
  - 进转译前剥 \\r（仓库混合行尾：CRLF/孤 CR 统一归 LF），生成物纯 LF
"""

import argparse
import re
import sys
from pathlib import Path

# ── 行形态正则（一律 ^ 行锚，不用 $ 尾锚——容忍尾注释/尾空白） ──
RE_EXPORT_MODULE = re.compile(r"^export\s+module\s+([A-Za-z_][A-Za-z0-9_.]*)\s*;")
RE_MODULE_GMF = re.compile(r"^module\s*;")
RE_MODULE_IMPL = re.compile(r"^module\s+([A-Za-z_][A-Za-z0-9_.]*)\s*;")
RE_IMPORT = re.compile(r"^(?:export\s+)?import\s+([A-Za-z_][A-Za-z0-9_.]*)\s*;")
RE_EXPORT_PREFIX = re.compile(r"^export\s")
# ⑨ ODR 投影：接口头顶层函数定义（带函数体，行首锚定 = 类内成员缩进定义
#    不命中）。constexpr/consteval/KWIK_CONSTEVAL/template 天然 inline 不
#    动；尾置返回（auto f() -> X {）不识别——本仓顶层定义面无此风格
RE_FN_DEF = re.compile(r"^[A-Za-z_][^;]*\([^;]*\)\s*(?:const\s*)?\{\s*$")
RE_ODR_SKIP = re.compile(
    r"\b(class|struct|enum|union|namespace|template|constexpr|consteval|"
    r"KWIK_CONSTEVAL|inline)\b|[=;]")


def odr_project(line: str, was_export: bool, prev_template: bool = False) -> str:
    """⑨ 头文件侧函数定义分流：export → inline（公共唯一份语义）；非
    export → static（模块私有 → 各 TU 内部链接）。模块面（cxx26）不做
    此改写——源保持模块原样。仅适配单行签名的定义首行。prev_template：
    前一行为 template 头（模板与签名分行书写），模板天然 ODR 安全跳过。"""
    if prev_template:
        return line
    code = line.split("//", 1)[0].rstrip()
    if not RE_FN_DEF.match(code) or RE_ODR_SKIP.search(code):
        return line
    if was_export:
        return "inline " + line
    return "static " + line


# ⑦ cxx26 模块边界守卫宏（GCC16 import std 与文本头的声明冲突 workaround）
RE_CXX26_GUARD = re.compile(
    r"^#define (_GLIBCXX_INCLUDE_NEXT_C_HEADERS|_MM_MALLOC_H_INCLUDED|"
    r"_X86INTRIN_H_INCLUDED|_IMMINTRIN_H_INCLUDED|_XMMINTRIN_H_INCLUDED|"
    r"_EMMINTRIN_H_INCLUDED|_MMINTRIN_H_INCLUDED|_PMMINTRIN_H_INCLUDED|"
    r"_CPUID_H_INCLUDED)(?: 1)? *$")

UMBRELLA = 'kwik/std_umbrella.h'


# ═══════════════════════════════════════════════════════════════════════
# 转译规则表（声明式）——补规则 = 此表加一项 + 样本集（kwik_transpile_
# selftest.py）加样本。规则间互不嵌套：命中即处置/改写，引擎按序串联。
#
# 规则函数签名 fn(ctx) -> 处置：
#   None                 不处理 → 引擎继续下一条规则
#   "drop"               整行删除（计入行数账）
#   ("replace", text)    以 text 产出并结束本行
#   ("mutate", text)     就地改写后继续后续规则（如 ⑥ 剥前缀后 ⑨ 接力）
#
# ctx 字段：line（当前行，可被 mutate 改写）/ raw / was_export /
#   is_header / where / name_map / exp_depth（⑧ 状态机，行末回写引擎）/
#   prev_template（⑨ 模板头行跟踪）
# ═══════════════════════════════════════════════════════════════════════

class Ctx:
    def __init__(self, line, raw, is_header, where, name_map,
                 exp_depth, prev_template):
        self.line = line
        self.raw = raw
        self.was_export = bool(RE_EXPORT_PREFIX.match(raw))
        self.is_header = is_header
        self.where = where
        self.name_map = name_map
        self.exp_depth = exp_depth
        self.prev_template = prev_template
        self.produced = False


def r_export_block(ctx):
    """⑧ export { ... } 导出块：开括号行删、独立闭行删、闭括号与内容共享
    行原样保留；块内行经 ⑨（视为导出）。深度=朴素花括号计数——块内不得
    含带花括号的字符串字面量（现仓导出块均为纯声明组）。"""
    if ctx.exp_depth == 0:
        if ctx.line.strip() == "export {":
            ctx.exp_depth = 1
            return "drop"
        return None
    code = ctx.line.split("//", 1)[0]
    ctx.exp_depth += code.count("{") - code.count("}")
    if ctx.exp_depth <= 0:
        ctx.exp_depth = 0
        if code.strip() in ("", "}", "};"):
            return "drop"                    # 独立闭括号行（含 `} // 注释`）
        return ("replace", ctx.line)         # 闭括号与内容共享行：原样保留
    return ("replace", odr_project(ctx.line, True, ctx.prev_template))


def r_export_module(ctx):
    """① export module 声明 → 删行（.h 顶部统一生成 #ifndef 守卫）。"""
    if RE_EXPORT_MODULE.match(ctx.line):
        return "drop"
    return None


def r_gmf(ctx):
    """③ module;（GMF 起始）→ 删行（其后 #include 原样保留）。"""
    if RE_MODULE_GMF.match(ctx.line):
        return "drop"
    return None


def r_cxx26_guard(ctx):
    """⑦ cxx26 模块边界守卫宏 → 删行：它们专为 import std 与文本头的声明
    冲突而设；经典 TU 无 import std，保留反而饿死 __m128i 等 intrinsic
    声明（<random>→opt_random.h 直接编译失败）。"""
    if RE_CXX26_GUARD.match(ctx.line):
        return "drop"
    return None


def r_impl_include(ctx):
    """② module kwik.x.y;（impl 单元）→ include 自身接口头（声明随之
    可见，impl 不得重复 include——接口单元的文本 include 会传播）。"""
    m = RE_MODULE_IMPL.match(ctx.line)
    if not m:
        return None
    mod = m.group(1)
    if mod not in ctx.name_map:
        sys.exit(f"kwik_transpile: 自身模块不在映射表: {mod} @ {ctx.where}")
    return ("replace", f'#include "{ctx.name_map[mod]}"')


def r_import(ctx):
    """④⑤ import std → 伞头；import kwik.* / export import kwik.* →
    映射 include（表外模块名原样保留，交由编译器报错）。"""
    m = RE_IMPORT.match(ctx.line)
    if not m or not ctx.line.startswith(("import", "export import")):
        return None
    mod = m.group(1)
    if mod == "std":
        return ("replace", f'#include "{UMBRELLA}"')
    if mod in ctx.name_map:
        return ("replace", f'#include "{ctx.name_map[mod]}"')
    return ("replace", ctx.line)


def r_export_prefix(ctx):
    """⑥ 行首 "export " 前缀剥离（export using/class/inline/函数定义）。"""
    if not ctx.was_export:
        return None
    return ("mutate", RE_EXPORT_PREFIX.sub("", ctx.line, count=1))


def r_odr(ctx):
    """⑨ 接口头的 ODR 投影（仅 .h 面，模块源不动）——顶层函数定义按语义
    分流，见 odr_project。非头文件面（impl TU/测试消费源）不处理。"""
    if not ctx.is_header:
        return None
    out = odr_project(ctx.line, ctx.was_export, ctx.prev_template)
    if out != ctx.line:
        return ("mutate", out)
    return None


class Rule:
    def __init__(self, rid: str, desc: str, fn):
        self.id, self.desc, self.fn = rid, desc, fn


RULES: list[Rule] = [
    Rule("⑧", "export {} 导出块 → 配对删行（状态机）", r_export_block),
    Rule("①", "export module 声明 → 删行", r_export_module),
    Rule("③", "GMF module; → 删行", r_gmf),
    Rule("⑦", "cxx26 模块边界守卫宏 → 删行", r_cxx26_guard),
    Rule("②", "impl 单元 → include 自身接口头", r_impl_include),
    Rule("④⑤", "import std/kwik.* → include 映射", r_import),
    Rule("⑥", "行首 export 前缀剥离", r_export_prefix),
    Rule("⑨", "接口头 ODR 投影（inline/static 分流）", r_odr),
]


def transpile(lines: list[str], name_map: dict[str, str], is_header: bool,
              where: str) -> list[str]:
    out: list[str] = []
    dropped = 0            # 删行数（规则 "drop" 处置）
    exp_depth = 0          # ⑧ 导出块花括号深度（引擎级状态，行末回写）
    prev_is_template = False  # ⑨ 模板头行跟踪：模板与签名分两行书写时，签名行跳过分流
    if is_header:
        guard = guard_of(where)
        out += [f"#ifndef {guard}", f"#define {guard}"]
    else:
        guard = ""
    for raw in lines:
        ctx = Ctx(line=raw, raw=raw, is_header=is_header, where=where,
                  name_map=name_map, exp_depth=exp_depth,
                  prev_template=prev_is_template)
        for rule in RULES:
            act = rule.fn(ctx)
            if act is None:
                continue                     # 本规则不处理 → 下一条
            if act == "drop":
                dropped += 1
                ctx.produced = True
                break
            kind, text = act
            if kind == "replace":
                out.append(text)
                ctx.produced = True
                break
            ctx.line = text                  # mutate：改写后继续后续规则
        exp_depth = ctx.exp_depth            # 块状态机回写
        prev_is_template = raw.strip().startswith("template")
        if not ctx.produced:
            out.append(ctx.line)
    if guard:
        out.append(f"#endif // {guard}")
    # ── 行数账：生成行数 == 源行数 − 删行数 + 守卫增行（头 3：ifndef/define/endif） ──
    expect = len(lines) - dropped + (3 if is_header else 0)
    if len(out) != expect:
        sys.exit(f"kwik_transpile: 行数账不符 @ {where}: 生成 {len(out)} != 期望 {expect}")
    # ── 残留检查：生成物不得再有模块语法（表外 import 是有意保留交编译器
    #    报错，放行；映射表内的 import 残留 = 规则漏执行，报错） ──
    for line in out:
        m = RE_IMPORT.match(line)
        if m and line.startswith(("import", "export import")) and m.group(1) in name_map:
            sys.exit(f"kwik_transpile: import 残留 @ {where}: {line[:80]}")
        if RE_EXPORT_MODULE.match(line):
            sys.exit(f"kwik_transpile: export module 残留 @ {where}: {line[:80]}")
    return out


def normalize(text: str) -> str:
    """CRLF/孤 CR 统一归 LF（仓库存在混合行尾，含老 Mac 的 CR-only 区段）。"""
    return text.replace("\r\n", "\n").replace("\r", "\n")


def read_lines(path: Path) -> list[str]:
    text = normalize(path.read_bytes().decode("utf-8-sig"))
    lines = text.split("\n")
    while lines and lines[-1] == "":
        lines.pop()          # 尾部空行不计入行数账（写出时统一补一个收尾 \n）
    return lines


def guard_of(relh: str) -> str:
    """kwik/element/selection.h → KWIK_ELEMENT_SELECTION_H（路径派生，禁 #pragma once）。"""
    return "KWIK_" + re.sub(r"[^A-Za-z0-9]", "_", relh.upper())


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True, help="仓库根（含 packages/）")
    ap.add_argument("--out", required=True, help="生成根（kwik/ 树的输出目录）")
    args = ap.parse_args()
    pkgs = (Path(args.root) / "packages").resolve()
    out_root = Path(args.out).resolve()
    if not pkgs.is_dir():
        sys.exit(f"kwik_transpile: packages 不存在: {pkgs}")

    # ── Pass 1: 模块名 → 生成路径表 ──
    name_map: dict[str, str] = {}
    for f in sorted(pkgs.rglob("*.cppm")):
        m = None
        for line in read_lines(f):
            m = RE_EXPORT_MODULE.match(line)
            if m:
                break
        if not m:
            sys.exit(f"kwik_transpile: .cppm 无 export module 声明: {f}")
        relh = f.relative_to(pkgs).as_posix()[: -len(".cppm")] + ".h"
        name_map[m.group(1)] = "kwik/" + relh

    # ── Pass 2: 转译 ──
    n_h = n_cpp = 0
    for f in sorted(pkgs.rglob("*.cppm")):
        relh = f.relative_to(pkgs).as_posix()[: -len(".cppm")] + ".h"
        dst = out_root / "kwik" / relh
        dst.parent.mkdir(parents=True, exist_ok=True)
        out = transpile(read_lines(f), name_map, True, relh)
        dst.write_bytes(("\n".join(out) + "\n").encode("utf-8"))
        n_h += 1

    for f in sorted(pkgs.rglob("*.cpp")):
        head = normalize(f.read_bytes()[:2048].decode("utf-8-sig", errors="replace"))
        if not re.search(r"(?m)^module\s+[A-Za-z_]", head):
            continue                    # 非模块实现单元（普通 TU）不动
        relg = f.relative_to(pkgs).as_posix().replace(".cpp", ".gen.cpp")
        dst = out_root / "kwik" / relg
        dst.parent.mkdir(parents=True, exist_ok=True)
        out = transpile(read_lines(f), name_map, False, relg)
        dst.write_bytes(("\n".join(out) + "\n").encode("utf-8"))
        n_cpp += 1

    # ── Pass 3: test 消费源（无 module 声明、含 kwik import）→ 快照 test/ 镜像 ──
    # 例程/单测在 cxx26 是模块消费者（import kwik.*）；经典构建经同一规则
    # 映射为 include，产出到 <OUT>/test/<相对路径> 供镜像 target 直接编译。
    n_test = 0
    tests = (Path(args.root) / "test").resolve()
    for f in sorted(tests.rglob("*.cpp")):
        lines = read_lines(f)
        if not any(RE_IMPORT.match(l) for l in lines):
            continue                    # 纯经典源（无模块消费）原样不动
        rel = f.relative_to(tests).as_posix()
        dst = out_root / "test" / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        out = transpile(lines, name_map, False, "test/" + rel)
        dst.write_bytes(("\n".join(out) + "\n").encode("utf-8"))
        n_test += 1

    print(f"kwik_transpile: {n_h} 接口头 + {n_cpp} 实现 TU + {n_test} test 消费源 → {out_root}")


if __name__ == "__main__":
    main()
