#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""kwik_transpile_selftest.py — 转译规则样本集（规则表的守护网）

每个转译规则至少一个样本（含历史踩坑形态），改规则表后跑本脚本：
秒级全量回归，防止"补 A 规则牵连 B 规则"。期望输出为手写基线——
行为变化必须显式更新样本，杜绝"自动重生成基线掩盖错误"。

用法:
  python scripts/kwik_transpile_selftest.py          # 全样本回归（失败即非零退出）
"""

import difflib
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import kwik_transpile as kt    # noqa: E402

# ── 样本集：每例 = (名称, 源行, name_map, is_header, where, 期望行) ──
CASES = [
    (
        "① export module 删行 + 头守卫三件套",
        ["export module kwik.core.x;", "struct P { int a; };"],
        {}, True, "core/x.h",
        ["#ifndef KWIK_CORE_X_H", "#define KWIK_CORE_X_H",
         "struct P { int a; };", "#endif // KWIK_CORE_X_H"],
    ),
    (
        "③ GMF module; 删行 + 其后 include 原样保留",
        ["module;", "#include \"quickjs.h\"", "export module kwik.engine.q;",
         "void f();"],
        {}, True, "engine/q.h",
        ["#ifndef KWIK_ENGINE_Q_H", "#define KWIK_ENGINE_Q_H",
         "#include \"quickjs.h\"", "void f();", "#endif // KWIK_ENGINE_Q_H"],
    ),
    (
        "⑦ cxx26 边界守卫宏删行（intrin 系全表命中）",
        ["#define _X86INTRIN_H_INCLUDED", "#define _MM_MALLOC_H_INCLUDED 1",
         "#define _CPUID_H_INCLUDED", "int simd();"],
        {}, True, "utils/s.h",
        ["#ifndef KWIK_UTILS_S_H", "#define KWIK_UTILS_S_H",
         "int simd();", "#endif // KWIK_UTILS_S_H"],
    ),
    (
        "② impl 单元 → include 自身接口头",
        ["module kwik.core.log;", "void log_impl(int lvl) { (void)lvl; }"],
        {"kwik.core.log": "kwik/core/log.h"}, False, "core/src/log.gen.cpp",
        ["#include \"kwik/core/log.h\"",
         "void log_impl(int lvl) { (void)lvl; }"],
    ),
    (
        "④ import std → 伞头",
        ["export module kwik.core.t;", "import std;", "int f();"],
        {}, True, "core/t.h",
        ["#ifndef KWIK_CORE_T_H", "#define KWIK_CORE_T_H",
         "#include \"kwik/std_umbrella.h\"", "int f();",
         "#endif // KWIK_CORE_T_H"],
    ),
    (
        "⑤ import kwik.* 映射 + export import 同映射 + 表外原样保留",
        ["export module kwik.bridge.b;", "import kwik.core.types;",
         "export import kwik.element.view;", "import kwik.some.unknown;",
         "int g();"],
        {"kwik.core.types": "kwik/core/types.h",
         "kwik.element.view": "kwik/element/view.h"},
        True, "bridge/b.h",
        ["#ifndef KWIK_BRIDGE_B_H", "#define KWIK_BRIDGE_B_H",
         "#include \"kwik/core/types.h\"",
         "#include \"kwik/element/view.h\"",
         "import kwik.some.unknown;", "int g();",
         "#endif // KWIK_BRIDGE_B_H"],
    ),
    (
        "⑥ 行首 export 前缀剥离（using/class 函数声明）",
        ["export module kwik.core.p;", "export using V = int;",
         "export class C { void m(); };", "export int fn();"],
        {}, True, "core/p.h",
        ["#ifndef KWIK_CORE_P_H", "#define KWIK_CORE_P_H",
         "using V = int;", "class C { void m(); };", "int fn();",
         "#endif // KWIK_CORE_P_H"],
    ),
    (
        "⑧ export {} 块配对删行（普通声明/类体嵌套/尾注闭行）",
        ["export module kwik.core.d;", "export {",
         "  using A = int;",
         "  struct S { void m(); int v; };",
         "  int counter;",
         "}    // export",
         "int after;"],
        {}, True, "core/d.h",
        ["#ifndef KWIK_CORE_D_H", "#define KWIK_CORE_D_H",
         "  using A = int;",
         "  struct S { void m(); int v; };",
         "  int counter;",
         "int after;",
         "#endif // KWIK_CORE_D_H"],
    ),
    (
        "⑨ ODR 投影：export 定义→inline / 非 export→static",
        ["export module kwik.core.o;",
         "export const P& getPropMeta(unsigned id) {",
         "    return tbl[id];",
         "}",
         "PropId lookup(std::string_view name) {",
         "    return kInvalid;",
         "}"],
        {}, True, "core/o.h",
        ["#ifndef KWIK_CORE_O_H", "#define KWIK_CORE_O_H",
         "inline const P& getPropMeta(unsigned id) {",
         "    return tbl[id];",
         "}",
         "static PropId lookup(std::string_view name) {",
         "    return kInvalid;",
         "}",
         "#endif // KWIK_CORE_O_H"],
    ),
    (
        "⑨ ODR 跳过：template 分行签名 / KWIK_CONSTEVAL / 分号声明 / 类内缩进",
        ["export module kwik.core.o2;",
         "template <typename M>",
         "TypedProp member_to_typed(const M &v) {",
         "    return TypedProp{};",
         "}",
         "export KWIK_CONSTEVAL PropId propKeyOf(std::string_view name) {",
         "    throw \"x\";",
         "}",
         "export int declared_only();",
         "export class W {",
         "    void m() { v = 0; }",
         "    int v;",
         "};"],
        {}, True, "core/o2.h",
        ["#ifndef KWIK_CORE_O2_H", "#define KWIK_CORE_O2_H",
         "template <typename M>",
         "TypedProp member_to_typed(const M &v) {",
         "    return TypedProp{};",
         "}",
         "KWIK_CONSTEVAL PropId propKeyOf(std::string_view name) {",
         "    throw \"x\";",
         "}",
         "int declared_only();",
         "class W {",
         "    void m() { v = 0; }",
         "    int v;",
         "};",
         "#endif // KWIK_CORE_O2_H"],
    ),
    (
        "⑧ ⑨ 组合：export {} 块内贴左顶层定义同样 inline 投影"
        "（块内缩进定义不投影——本仓导出块均为声明组的已知边界）",
        ["export module kwik.core.c;",
         "export {",
         "const M& meta(unsigned id) {",
         "    return tbl[id];",
         "}",
         "}"],
        {}, True, "core/c.h",
        ["#ifndef KWIK_CORE_C_H", "#define KWIK_CORE_C_H",
         "inline const M& meta(unsigned id) {",
         "    return tbl[id];",
         "}",
         "#endif // KWIK_CORE_C_H"],
    ),
    (
        "综合：GMF + 模块声明 + import + 守卫宏 + export 定义（impl .cpp 面）",
        ["module;",
         "#include \"x.h\"",
         "#define _X86INTRIN_H_INCLUDED",
         "module kwik.core.mix;",
         "import std;",
         "import kwik.core.types;",
         "int impl_fn(int a) {",
         "    return a + 1;",
         "}"],
        {"kwik.core.mix": "kwik/core/mix.h",
         "kwik.core.types": "kwik/core/types.h"},
        False, "core/src/mix.gen.cpp",
        ["#include \"x.h\"",
         "#include \"kwik/core/mix.h\"",
         "#include \"kwik/std_umbrella.h\"",
         "#include \"kwik/core/types.h\"",
         "int impl_fn(int a) {",
         "    return a + 1;",
         "}"],
    ),
]


def main() -> None:
    failed = 0
    for name, src, name_map, is_header, where, expect in CASES:
        got = kt.transpile(list(src), dict(name_map), is_header, where)
        if got == expect:
            print(f"  PASS  {name}")
            continue
        failed += 1
        print(f"  FAIL  {name}")
        for line in difflib.unified_diff(expect, got, "expect", "got",
                                         lineterm=""):
            print("    " + line)
    total = len(CASES)
    print(f"\n===== transpile selftest: {total - failed}/{total} passed =====")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
