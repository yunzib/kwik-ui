#!/usr/bin/env python3
"""GCC 工具链升级复测：PE 模块 inline 多定义 + GNU Release IPO/LTO 兼容性。

用法（升级 GCC / binutils 后运行）：
    python scripts/toolchain_retest.py
    python scripts/toolchain_retest.py --cxx <path-to-g++> --cc <path-to-gcc>

探针 1（PE 模块 inline 多定义）：
  构造 C++26 模块（接口内 inline 函数 + shared_ptr 局部静态），由两个导入 TU
  引用；不带 --allow-multiple-definition 链接。GCC16.2/MinGW 当前仍会报
  `multiple definition of ... __tag` / 局部静态；CMake 中的
  `-Wl,--allow-multiple-definition` 是临时放行。若升级后探针链接通过，说明
  该 workaround 可以移除。

探针 2（GNU IPO + harfbuzz -Wa,-mbig-obj）：
  复现 Release IPO 已知失败：一个 TU 用 `-flto -Wa,-mbig-obj` 编译，另一个
  用 `-flto` 编译，链接报 `lto1: error: ... COFF object format mismatch`。
  当前 CMake 因此默认关闭 GNU Release IPO（可用 -DKWIK_ENABLE_GNU_IPO=ON
  手动复测）。若升级后探针通过，可评估恢复 IPO。

脚本只做报告，不修改仓库文件；探针均在系统临时目录执行。
"""
from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

for _s in (sys.stdout, sys.stderr):
    if hasattr(_s, "reconfigure"):
        _s.reconfigure(encoding="utf-8", errors="replace")

ROOT = Path(__file__).resolve().parent.parent
CMAKE_EXPERIMENTAL_IMPORT_STD = "451f2fe2-a8a2-47c3-bc32-94786d8fc91b"


def run(cmd: list[str], cwd: Path | None = None, timeout: int = 180) -> subprocess.CompletedProcess:
    return subprocess.run(
        cmd,
        cwd=str(cwd) if cwd else None,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=timeout,
    )


def find_tool(explicit: str | None, env_name: str, fallback: str) -> str:
    if explicit:
        return explicit
    env_val = os.environ.get(env_name)
    if env_val:
        return env_val
    found = shutil.which(fallback)
    if found:
        return found
    raise SystemExit(f"toolchain_retest: 找不到 {fallback}（传 --cxx/--cc 或设置 {env_name}）")


def probe_pe_inline(cxx: str, work: Path) -> tuple[str, str]:
    """返回 (状态, 说明)。状态：present / fixed / error / skipped。"""
    proj = work / "pe_inline"
    proj.mkdir(parents=True, exist_ok=True)
    (proj / "CMakeLists.txt").write_text(
        f"""cmake_minimum_required(VERSION 4.3.2)
set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_MODULE_STD ON)
set(CMAKE_CXX_SCAN_FOR_MODULES ON)
set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "{CMAKE_EXPERIMENTAL_IMPORT_STD}")
project(toolchain_pe_probe CXX)
add_library(modlib)
target_sources(modlib PUBLIC FILE_SET cxx_modules TYPE CXX_MODULES BASE_DIRS . FILES m.cppm)
add_executable(probe a.cpp b.cpp)
target_link_libraries(probe PRIVATE modlib)
""",
        encoding="utf-8",
    )
    (proj / "m.cppm").write_text(
        """module;
#include <memory>
export module probe.mod;
export inline int probe_tag() {
    static std::shared_ptr<int> p = std::make_shared<int>(1);
    return *p;
}
""",
        encoding="utf-8",
    )
    (proj / "a.cpp").write_text("import probe.mod;\nint a() { return probe_tag(); }\n", encoding="utf-8")
    (proj / "b.cpp").write_text(
        "import probe.mod;\nint a();\nint main() { return a() + probe_tag() - 2; }\n", encoding="utf-8"
    )
    cfg = run(
        [
            "cmake",
            "-S",
            str(proj),
            "-B",
            str(proj / "build"),
            "-G",
            "Ninja",
            "-DCMAKE_BUILD_TYPE=Release",
            f"-DCMAKE_CXX_COMPILER={cxx}",
        ]
    )
    if cfg.returncode != 0:
        return "error", "cmake configure 失败:\n" + cfg.stdout[-1200:]
    build = run(["cmake", "--build", str(proj / "build"), "--target", "probe"], timeout=180)
    out = build.stdout
    if build.returncode == 0:
        return "fixed", "模块 inline 局部静态链接通过（--allow-multiple-definition workaround 可评估移除）"
    if "multiple definition" in out:
        # 验证加回放行选项可链接（确认它是唯一阻塞项）
        workaround = run(
            [
                "cmake",
                "-S",
                str(proj),
                "-B",
                str(proj / "build_relaxed"),
                "-G",
                "Ninja",
                "-DCMAKE_BUILD_TYPE=Release",
                f"-DCMAKE_CXX_COMPILER={cxx}",
                "-DCMAKE_EXE_LINKER_FLAGS=-Wl,--allow-multiple-definition",
            ]
        )
        if workaround.returncode == 0:
            wb = run(["cmake", "--build", str(proj / "build_relaxed"), "--target", "probe"], timeout=180)
            if wb.returncode == 0:
                return "present", "链接仍报 multiple definition；-Wl,--allow-multiple-definition 仍可放行"
        return "present", "链接仍报 multiple definition（workaround 验证未通过，见输出）"
    return "error", "构建失败但非 multiple definition:\n" + out[-1200:]


def probe_gcc_ipo(cxx: str, work: Path) -> tuple[str, str]:
    """返回 (状态, 说明)。状态：present / fixed / error / skipped。"""
    if os.name != "nt":
        return "skipped", "非 Windows/MinGW，-Wa,-mbig-obj 探针不适用"
    proj = work / "ipo_mbigobj"
    proj.mkdir(parents=True, exist_ok=True)
    (proj / "lib.cc").write_text("int hb_val() { return 2; }\n", encoding="utf-8")
    (proj / "main.cc").write_text("extern int hb_val();\nint main() { return hb_val() - 2; }\n", encoding="utf-8")
    # 复现 harfbuzz 的编译方式：-flto + -Wa,-mbig-obj
    c1 = run([cxx, "-O2", "-flto", "-Wa,-mbig-obj", "-c", "lib.cc", "-o", "lib.o"], cwd=proj)
    if c1.returncode != 0:
        return "skipped", "编译器不接受 -Wa,-mbig-obj:\n" + c1.stdout[-800:]
    c2 = run([cxx, "-O2", "-flto", "-c", "main.cc", "-o", "main.o"], cwd=proj)
    if c2.returncode != 0:
        return "error", "main.cpp 编译失败:\n" + c2.stdout[-800:]
    link = run([cxx, "-O2", "-flto", "-static", "main.o", "lib.o", "-o", "probe.exe"], cwd=proj)
    if link.returncode == 0:
        return "fixed", "IPO 混合链接通过（GNU Release 可评估恢复 IPO，可用 -DKWIK_ENABLE_GNU_IPO=ON 全量复测）"
    if "COFF object format mismatch" in link.stdout:
        return "present", "复现 lto1 COFF object format mismatch；GNU Release IPO 仍需默认关闭"
    return "error", "链接失败但非已知 COFF 错配:\n" + link.stdout[-1200:]


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", help="g++ 路径（默认 $CXX 或 PATH 中 g++）")
    ap.add_argument("--cc", help="gcc 路径（保留参数，兼容调用方）")
    args = ap.parse_args()
    cxx = find_tool(args.cxx, "CXX", "g++")
    ver = run([cxx, "--version"])
    version_line = ver.stdout.splitlines()[0] if ver.stdout else "(unknown)"
    print(f"compiler: {cxx}")
    print(f"version : {version_line}")

    with tempfile.TemporaryDirectory(prefix="kwik_toolchain_retest_") as tmp:
        work = Path(tmp)
        pe_state, pe_msg = probe_pe_inline(cxx, work)
        print(f"[PE_MODULE_INLINE] {pe_state}: {pe_msg}")
        ipo_state, ipo_msg = probe_gcc_ipo(cxx, work)
        print(f"[GCC_IPO_MBIGOBJ]  {ipo_state}: {ipo_msg}")

    print(
        "\n说明：present = 已知问题仍存在（保持现有 CMake 放行/关闭配置）；"
        "fixed = 升级后已修复（可评估移除 workaround / 开启 -DKWIK_ENABLE_GNU_IPO=ON）。"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
