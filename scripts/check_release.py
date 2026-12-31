#!/usr/bin/env python3
"""发布一致性与仓库卫生检查（交付基座轻量门禁，零第三方依赖）。

用法：
    python scripts/check_release.py

检查项：
  1. 版本单一事实源：CMakeLists project(VERSION) == docs/CHANGELOG.md 顶部版本
     == README.md / README.en.md 的 release 徽章版本；README 含 C++26/C++17 双构建徽章。
  2. 双模式指南与实测统计一致：ctest 8/8、smoke 总数（test/tools/smoke.py DEMOS）
     与 cxx17 排除后的数量（scripts/kwik_gate17.py CXX17_SMOKE_DEFERRED）。
     2b. smoke 清单与 resolveDemo 收敛：DEMOS/EXT_DEMOS 均有映射且目标存在，
     test/ui 顶层示例 js 全部已映射。
  3. 交付必需文件存在：许可证、交付文档、CI 工作流、双模式指南、快照脚本。
  4. 主题字段覆盖：含 Color 成员的 *Props 结构体须已接入 resolveThemeDefaults
     并逐字段覆盖，或显式登记在存量待迁清单（scripts/check_theme_coverage.py）。
  5. 仓库卫生：git 跟踪文件中不得出现临时副本 / 日志 / 备份残留
     （如 `* copy.*`、`debug.log`、`*.bak`、`*.orig`、`*.rej`）。
"""
from __future__ import annotations

import importlib.util
import re
import subprocess
import sys
from pathlib import Path

for _s in (sys.stdout, sys.stderr):
    if hasattr(_s, "reconfigure"):
        _s.reconfigure(encoding="utf-8", errors="replace")

ROOT = Path(__file__).resolve().parent.parent
VERSION_RE = re.compile(r"(\d+\.\d+\.\d+)")


def fail(msg: str) -> None:
    print(f"[CHECK-FAIL] {msg}")
    sys.exit(1)


def ok(msg: str) -> None:
    print(f"[OK] {msg}")


def read(rel: str) -> str:
    p = ROOT / rel
    if not p.is_file():
        fail(f"缺少文件：{rel}")
    return p.read_text(encoding="utf-8")


def load_module(rel: str):
    path = ROOT / rel
    if not path.is_file():
        fail(f"缺少模块：{rel}")
    spec = importlib.util.spec_from_file_location(path.stem, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def check_versions() -> str:
    cm = VERSION_RE.search(
        re.search(r"project\s*\(\s*KwiKUI\s+VERSION\s+([0-9.]+)", read("CMakeLists.txt")).group(1)
    )
    if not cm:
        fail("CMakeLists.txt 无法解析 project(KwiKUI VERSION ...)")
    cm_ver = cm.group(1)

    m = re.search(r"^#\s+(\d+\.\d+\.\d+)\s*[—-]", read("docs/CHANGELOG.md"), re.M)
    if not m:
        fail("docs/CHANGELOG.md 顶部缺少 '# x.y.z — date' 版本标题")
    cl_ver = m.group(1)
    if cm_ver != cl_ver:
        fail(f"版本漂移：CMakeLists project VERSION={cm_ver}，CHANGELOG 顶部={cl_ver}")

    for readme in ("README.md", "README.en.md"):
        txt = read(readme)
        b = re.search(r"img\.shields\.io/badge/release-v?(\d+\.\d+\.\d+)-", txt)
        if not b:
            fail(f"{readme} 缺少 release 徽章（期望 release-v{cm_ver}）")
        if b.group(1) != cm_ver:
            fail(f"{readme} release 徽章={b.group(1)}，与版本 {cm_ver} 不一致")
        if "img.shields.io/badge/c%2B%2B-26%20%7C%2017-" not in txt:
            fail(f"{readme} 缺少 C++26 / C++17 双构建徽章")

    ok(f"版本一致：CMake / CHANGELOG / README 徽章 = {cm_ver}，双构建徽章就绪")
    return cm_ver


def check_docs_counts() -> None:
    smoke = load_module("test/tools/smoke.py")
    gate = load_module("scripts/kwik_gate17.py")
    total = len(smoke.DEMOS)
    cxx17 = total - len(gate.CXX17_SMOKE_DEFERRED)

    guide = read("docs/双模式构建与集成指南.md")
    checks = [
        (f"smoke（{total} demo", "双模式指南 smoke 总数与 smoke.py DEMOS 不一致"),
        (f"cxx26 侧 {total}/{total} 全量", "双模式指南缺少 cxx26 全量 smoke 口径"),
        (f"cxx17 侧 {cxx17}/{cxx17}", "双模式指南缺少 cxx17 排除 deferred ext 后的 smoke 口径"),
    ]
    for needle, msg in checks:
        if needle not in guide:
            fail(f"{msg}：期望包含 {needle!r}")
    if re.search(r"6/6（含 golden", guide):
        fail("双模式指南仍残留 ctest 6/6 旧口径（应为 8/8）")

    zh = read("README.md")
    en = read("README.en.md")
    if f"全部 {total} 示例" not in zh:
        fail(f"README.md 冒烟示例数与 smoke.py 不一致（应为 {total}）")
    if f"all {total} examples" not in en:
        fail(f"README.en.md smoke example count mismatch (expected {total})")

    ok(f"文档统计一致：smoke 总数 {total}（cxx26 {total}/{total}，cxx17 {cxx17}/{cxx17}）")


def check_smoke_inventory() -> None:
    """smoke 清单 ↔ resolveDemo ↔ test/ui 文件收敛检查。"""
    smoke = load_module("test/tools/smoke.py")
    block_src = read("test/example.cpp")
    try:
        block = block_src[block_src.index("static std::string resolveDemo"):
                          block_src.index("int main(")]
    except ValueError:
        fail("test/example.cpp 缺少 resolveDemo 定义")
    mapped: dict[str, str] = {}
    for line in block.splitlines():
        names = re.findall(r'arg == "([^"]+)"', line)
        m = re.search(r'return "([^"]+)"', line)
        if names and m:
            for name in names:
                mapped[name] = m.group(1)

    missing_names = [d for d in list(smoke.DEMOS) + list(smoke.EXT_DEMOS) if d not in mapped]
    if missing_names:
        fail("smoke 清单示例未在 resolveDemo 映射：" + "、".join(missing_names))

    mapped_paths = set()
    missing_files = []
    for name, rel in mapped.items():
        if not rel.startswith("../../test/"):
            continue
        target = ROOT / rel[len("../../"):]
        if not target.is_file():
            missing_files.append(f"{name} -> {rel}")
        else:
            mapped_paths.add(target.resolve())
    if missing_files:
        fail("resolveDemo 映射目标文件不存在：" + "、".join(missing_files))

    top_level = sorted((ROOT / "test/ui").glob("*.js"))
    unmapped = [p.name for p in top_level if p.resolve() not in mapped_paths]
    if unmapped:
        fail("test/ui 顶层示例未在 resolveDemo 映射：" + "、".join(unmapped))

    ok(f"smoke/resolveDemo 收敛：{len(smoke.DEMOS)} 默认 + {len(smoke.EXT_DEMOS)} 扩展，"
       f"test/ui 顶层 {len(top_level)} 示例全部映射")


def check_required_files() -> None:
    required = [
        "LICENSE",
        "docs/CHANGELOG.md",
        "docs/交付与发布.md",
        "docs/双模式构建与集成指南.md",
        "third_party/README.md",
        "third_party/FFmpeg/COPYING.LGPLv2.1",
        "scripts/kwik_sync17.py",
        "scripts/kwik_transpile_selftest.py",
        "scripts/kwik_gate17.py",
        "scripts/check_theme_coverage.py",
        ".gitcode/workflows/hygiene.yml",
    ]
    missing = [rel for rel in required if not (ROOT / rel).is_file()]
    if missing:
        fail("缺少交付必需文件：" + "、".join(missing))
    ok(f"交付必需文件齐全（{len(required)} 项）")


def check_theme_coverage() -> None:
    script = ROOT / "scripts/check_theme_coverage.py"
    if not script.is_file():
        fail("缺少主题字段覆盖门禁脚本：scripts/check_theme_coverage.py")
    p = subprocess.run(
        [sys.executable, "-I", str(script)],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    out = ((p.stdout or "") + (p.stderr or "")).strip()
    if p.returncode != 0:
        fail("主题字段覆盖检查失败\n" + out)
    last = out.splitlines()[-1] if out else "主题字段覆盖检查通过"
    ok(last.replace("[OK] ", ""))


def check_repo_hygiene() -> None:
    p = subprocess.run(["git", "-C", str(ROOT), "ls-files", "-z"], capture_output=True)
    if p.returncode != 0:
        fail("git ls-files 失败（是否在 git 仓库中？）")
    files = [f for f in p.stdout.decode("utf-8", "replace").split("\0") if f]
    # 工作区已删除、待提交的清理项不算残留（例如本地先删掉误入文件再提交）
    files = [f for f in files if (ROOT / f).is_file()]
    bad = []
    for f in files:
        name = f.rsplit("/", 1)[-1]
        if (
            re.search(r"\scopy\.[^.]+$", name, re.I)
            or name in ("debug.log", "Thumbs.db", ".DS_Store")
            or name.endswith((".bak", ".orig", ".rej"))
        ):
            bad.append(f)
    if bad:
        fail("发现被跟踪的临时/残留文件：\n  " + "\n  ".join(bad))
    ok(f"仓库卫生：{len(files)} 个跟踪文件中无临时副本/日志/备份残留")


def main() -> int:
    ver = check_versions()
    check_docs_counts()
    check_smoke_inventory()
    check_required_files()
    check_theme_coverage()
    check_repo_hygiene()
    print(f"===== release check OK (v{ver}) =====")
    return 0


if __name__ == "__main__":
    sys.exit(main())
