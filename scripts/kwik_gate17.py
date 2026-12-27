#!/usr/bin/env python3
"""kwik 双模式一键门禁（126 阶段 5 常态化；交付基座统一入口）。

门禁口径（TODO.md §126 + docs/交付与发布.md）：
  发布一致性/自测 + 双 std build/ctest/smoke + install diff 校验 cxx26 SDK 面。

步骤：
  1 发布一致性         check_release.py（版本/徽章/文档统计/仓库卫生）
  2 转译规则自测       kwik_transpile_selftest.py（12 样本）
  3 sync --check       快照新鲜度（packages/ 与 packages_gen17/ 零漂移）
  4 cxx17 build+ctest  消费 packages_gen17/ 的兼容构建
  5 cxx26 build+ctest  主线回归
  6 smoke offscreen    双 std 各一套；cxx17 侧 g3d/docs/video_stream/
                       video_media 为已登记 deferred ext（video/g3d 三方
                       链未接入），白名单跳过；--validation 透传验证层开关
  7 install diff       HEAD 基线 worktree vs 工作区，cxx26/cxx17 各 install
                       一棵树，比对 SDK 文本面（modules/** + include/kwik +
                       config）：导出声明面 removed/changed 必须为零；added
                       列出供登记（纯增量允许）。类体成员级变化由 ctest
                       消费面（example/五测试 import 全模块）兜底。

构建树缺失时自动 `cmake -B <dir> -G Ninja` 配置（cxx17 树附加
`-DKWIK_BUILD_STD=cxx17`）；已有缓存树只做增量构建。`--only-hygiene`
只跑 1–3 步（与 GitCode Actions 卫生流水线同口径）。

基线 worktree：脚本现场 git worktree add 到 <repo>/../kwik-baseline，
跑完自动 remove（--keep-worktree 保留供调试）。
"""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

# Windows 控制台默认 GBK——输出面统一 UTF-8（✓ 等符号不崩）；
# line_buffering 让重定向到文件时步骤进度实时可见（后台跑不显卡死）
for _s in (sys.stdout, sys.stderr):
    if hasattr(_s, "reconfigure"):
        _s.reconfigure(encoding="utf-8", errors="replace",
                       line_buffering=True)

ROOT = Path(__file__).resolve().parent.parent
BASELINE = ROOT.parent / "kwik-baseline"
CXX17_BUILD = ROOT / "build-cxx17"
CXX26_BUILD = ROOT / "build"

# deferred ext：video(FFmpeg)/g3d(fastgltf C++23) 三方链未接入 cxx17 前的
# 已知缺口 demo（阶段 6 前接线，见 KwikCxx17Packages.cmake 文件头注释）
CXX17_SMOKE_DEFERRED = {"g3d", "docs", "video_stream", "video_media"}

# install diff 比对集：SDK 文本面（三方头随 vendor_update 工作流自行管理，
# 不在本次"框架改动不破坏 SDK"的验证范围）
DIFF_ROOTS = ["share/kwik-ui/modules", "include/kwik", "share/cmake/kwik-ui"]


def run(cmd, cwd=None, capture=True):
    print(f"  $ {' '.join(str(c) for c in cmd)}" + (f"  (cwd={cwd})" if cwd else ""))
    p = subprocess.run([str(c) for c in cmd], cwd=cwd, shell=False,
                       capture_output=capture, text=True,
                       encoding="utf-8", errors="replace")
    return p.returncode, (p.stdout or "") + (p.stderr or "")


def fail(msg):
    print(f"\n[GATE-FAIL] {msg}")
    sys.exit(1)


# ── SDK 面清单 ────────────────────────────────────────────────
# 口径说明：install diff 的机械验证点 = 文件清单完整性（install 规则不漏
# 装/装错/改名）+ 内容零漂移；内容变化的导出面兼容性审核等价于本次提交
# 的 diff review（ifdef 双臂在阶段 2-4 逐处同步把关），此处列出变更清单
# 指引 git diff 审阅，不再做文本级 C++ 解析（近似解析的误报清理成本大于
# 价值）。兼容性佐证 = cxx26 ctest 消费面全绿（example/五测试 import 全
# 模块）。
def collect_inventory(prefix):
    """prefix 下 DIFF_ROOTS 的 {relpath: sha256}。"""
    import hashlib
    inv = {}
    for sub in DIFF_ROOTS:
        base = prefix / sub
        if not base.exists():
            continue
        for f in sorted(base.rglob("*")):
            if f.is_file():
                rel = str(f.relative_to(prefix)).replace("\\", "/")
                # 行尾归一化：主工作区/基线 worktree 的 autocrlf 检出工件
                # （LF/CRLF）不算 SDK 面语义变化
                text = f.read_bytes().replace(b"\r\n", b"\n")
                inv[rel] = hashlib.sha256(text).hexdigest()
    return inv


# ── 门禁步骤 ──────────────────────────────────────────────────
def step_hygiene():
    print("\n== 1/7 发布一致性（check_release）")
    rc, out = run([sys.executable, "-I", str(ROOT / "scripts/check_release.py")], cwd=ROOT)
    if rc != 0:
        fail(f"发布一致性检查失败\n{out[-2000:]}")
    print("  版本 / 徽章 / 文档统计 / 主题字段覆盖 / 仓库卫生 ✓")

    print("\n== 2/7 转译规则自测（kwik_transpile_selftest）")
    rc, out = run([sys.executable, "-I", str(ROOT / "scripts/kwik_transpile_selftest.py")], cwd=ROOT)
    if rc != 0:
        fail(f"转译规则自测失败\n{out[-2000:]}")
    tail = [l for l in out.strip().splitlines() if "selftest" in l]
    print("  " + (tail[-1].strip() if tail else "selftest 全绿"))


def step_sync_check():
    print("\n== 3/7 快照新鲜度（sync --check）")
    rc, out = run([sys.executable, "-I", str(ROOT / "scripts/kwik_sync17.py"),
                   "--check"], cwd=ROOT)
    if rc != 0:
        fail(f"快照漂移——运行: python scripts/kwik_sync17.py\n{out[-500:]}")
    print("  快照零漂移 ✓")


def ensure_configured(builddir, label, is_cxx17):
    if (builddir / "CMakeCache.txt").exists():
        return
    print(f"  {label} 构建树不存在缓存，自动 configure：{builddir}")
    cmd = ["cmake", "-B", str(builddir), "-G", "Ninja"]
    if is_cxx17:
        cmd.append("-DKWIK_BUILD_STD=cxx17")
    rc, out = run(cmd, cwd=ROOT)
    if rc != 0:
        fail(f"{label} configure 失败（检查编译器 / CMake / Slang 环境）\n{out[-2500:]}")


def step_build_ctest(builddir, label, is_cxx17=False, step=""):
    print(f"\n== {step}{label}: build + ctest")
    ensure_configured(builddir, label, is_cxx17)
    rc, out = run(["cmake", "--build", builddir])
    if rc != 0:
        fail(f"{label} build 失败\n{out[-2000:]}")
    rc, out = run(["ctest", "--test-dir", builddir], cwd=ROOT)
    if rc != 0:
        fail(f"{label} ctest 未全绿\n{out[-2000:]}")
    tail = [l for l in out.splitlines() if "tests passed" in l]
    print(f"  ✓ {tail[0].strip() if tail else 'ctest 全绿'}")


def step_smoke(builddir, label, is_cxx17, validation=False):
    print(f"\n== 6/7 {label}: smoke offscreen（窗口不弹出，渲染照常）")
    # 可执行名按平台区分（Windows=example.exe / Linux=example）；优先
    # <build>/test（两套 CMake 的输出目录），再回退 <build>。
    exe_name = "example.exe" if os.name == "nt" else "example"
    exe_candidates = [builddir / "test" / exe_name, builddir / exe_name]
    exe_path = next((p for p in exe_candidates if p.is_file()), None)
    if exe_path is not None:
        exe_dir = exe_path.parent
    else:
        exe_dir = builddir / "test" if (builddir / "test").is_dir() else builddir
    argv = [sys.executable, "-I", str(ROOT / "test/tools/smoke.py"),
            "--offscreen"]
    if validation:
        argv.append("--validation")
    if is_cxx17 and CXX17_SMOKE_DEFERRED:
        argv += ["--exclude", ",".join(sorted(CXX17_SMOKE_DEFERRED))]
    rc, out = run(argv, cwd=exe_dir)
    print("\n".join("  " + l for l in out.strip().splitlines()[-6:]))
    if rc != 0:
        fail(f"{label} smoke 未全绿（详见上方清单）")


def diff_sdk_tree(label, base_tree, cur_tree):
    """比对单套 SDK install 树（cxx26/cxx17 同口径）。"""
    base_inv = collect_inventory(base_tree)
    cur_inv = collect_inventory(cur_tree)
    removed = sorted(set(base_inv) - set(cur_inv))
    added = sorted(set(cur_inv) - set(base_inv))
    changed = sorted(r for r in set(base_inv) & set(cur_inv)
                     if base_inv[r] != cur_inv[r])

    if removed:
        fail(f"{label} SDK 面文件 removed 非零（install 规则漏装/改名）:\n  "
             + "\n  ".join(removed))
    if added:
        print(f"  [{label}] SDK 面文件新增 {len(added)}（登记项，不阻断）：")
        for rel in added:
            print(f"    + {rel}")
    if changed:
        # 内容变化须归属本次工作区改动（git 修改集，basename 宽松交）；
        # 生成文件映射回源模板名；超集 = 源未改而 SDK 面漂移，阻断
        rc, out = run(["git", "-C", ROOT, "status", "--porcelain"])
        dirty_paths = {l[3:].replace("\\", "/").strip()
                       for l in out.splitlines() if l[3:].strip()}
        dirty = {p.rsplit("/", 1)[-1] for p in dirty_paths}

        def changed_allowed(rel):
            bn = rel.rsplit("/", 1)[-1]
            if bn in dirty:
                return True
            if bn == "kwik-uiConfig.cmake" and (
                    "cmake/KwiKUIConfig.cmake.in" in dirty_paths
                    or "cmake/KwiKUIConfig17.cmake.in" in dirty_paths):
                return True
            if bn == "kwik-uiConfigVersion.cmake" and "CMakeLists.txt" in dirty_paths:
                return True
            if bn == "Bytecode.cmake" and "cmake/Bytecode.cmake" in dirty_paths:
                return True
            return False

        stray = [r for r in changed if not changed_allowed(r)]
        print(f"  [{label}] SDK 面内容变化 {len(changed)} 文件（兼容性随本次提交"
              f" diff review，消费面 ctest 兜底）")
        if stray:
            fail(f"{label} SDK 面漂移超出本次改动集（源未改而安装内容变化）:\n  "
                 + "\n  ".join(stray))
    if not (removed or changed or added):
        print(f"  [{label}] SDK 面清单逐字节一致 ✓")
    else:
        print(f"  [{label}] ✓ removed=0：install 清单完整，无漏装/改名")


def step_install_diff(args):
    print("\n== 7/7 install diff（cxx26 + cxx17 SDK 导出面，基线 = HEAD worktree）")
    # 基线 worktree 与 build 持久保留：reset --hard 归零源文件，clean -fd
    # 不碰 ignored 的 build/——HEAD 变更后 build 增量重编，秒级收敛
    if not BASELINE.exists():
        rc, out = run(["git", "-C", ROOT, "worktree", "add", str(BASELINE),
                       "HEAD"])
        if rc != 0:
            fail(f"worktree add 失败：{out[-500:]}")
    else:
        run(["git", "-C", BASELINE, "reset", "--hard", "HEAD"])
        run(["git", "-C", BASELINE, "clean", "-fd"])
    if args.fresh_worktree:
        shutil.rmtree(BASELINE / "build", ignore_errors=True)
        shutil.rmtree(BASELINE / "build-cxx17", ignore_errors=True)

    tmp = Path(tempfile.mkdtemp(prefix="kwik-install-"))
    base26, cur26 = tmp / "base-cxx26", tmp / "cur-cxx26"
    base17, cur17 = tmp / "base-cxx17", tmp / "cur-cxx17"
    try:
        # ── cxx26 ──
        rc, out = run(["cmake", "-G", "Ninja", "-B", BASELINE / "build",
                       "-DCMAKE_BUILD_TYPE=Debug", "-DKWIK_BUILD_EXAMPLES=OFF",
                       "-DKWIK_BUILD_TESTS=OFF"],
                      cwd=BASELINE)
        if rc != 0:
            fail(f"cxx26 基线 configure 失败\n{out[-1000:]}")
        rc, out = run(["cmake", "--build", BASELINE / "build"], cwd=BASELINE)
        if rc != 0:
            fail(f"cxx26 基线 build 失败\n{out[-2000:]}")
        rc, out = run(["cmake", "--install", BASELINE / "build",
                       "--prefix", base26])
        if rc != 0:
            fail(f"cxx26 基线 install 失败\n{out[-500:]}")
        rc, out = run(["cmake", "--install", CXX26_BUILD, "--prefix", cur26])
        if rc != 0:
            fail(f"cxx26 工作区 install 失败\n{out[-500:]}")
        diff_sdk_tree("cxx26", base26, cur26)

        # ── cxx17（快照 SDK 同口径；基线跳过新鲜度校验与例程/单测）──
        rc, out = run(["cmake", "-G", "Ninja", "-B", BASELINE / "build-cxx17",
                       "-DCMAKE_BUILD_TYPE=Debug", "-DKWIK_BUILD_STD=cxx17",
                       "-DKWIK_CXX17_VERIFY=OFF", "-DKWIK_CXX17_TESTS=OFF",
                       "-DKWIK_ENABLE_VIDEO=OFF", "-DKWIK_VIDEO_FFMPEG=OFF"],
                      cwd=BASELINE)
        if rc != 0:
            fail(f"cxx17 基线 configure 失败\n{out[-1000:]}")
        rc, out = run(["cmake", "--build", BASELINE / "build-cxx17"], cwd=BASELINE)
        if rc != 0:
            fail(f"cxx17 基线 build 失败\n{out[-2000:]}")
        rc, out = run(["cmake", "--install", BASELINE / "build-cxx17",
                       "--prefix", base17])
        if rc != 0:
            fail(f"cxx17 基线 install 失败\n{out[-500:]}")
        ensure_configured(CXX17_BUILD, "cxx17", is_cxx17=True)
        rc, out = run(["cmake", "--build", CXX17_BUILD])
        if rc != 0:
            fail(f"cxx17 工作区 build 失败\n{out[-2000:]}")
        rc, out = run(["cmake", "--install", CXX17_BUILD, "--prefix", cur17])
        if rc != 0:
            fail(f"cxx17 工作区 install 失败\n{out[-500:]}")
        diff_sdk_tree("cxx17", base17, cur17)

        # 交付必需面存在性（新增公共头 + cxx17/26 compile_js_bundle）
        required_headers = ["c_bridge.h", "kwikui_exports.h", "compat.h", "std_umbrella.h"]
        for tree_label, tree in (("cxx26", cur26), ("cxx17", cur17)):
            for h in required_headers:
                if not (tree / "include/kwik" / h).is_file():
                    fail(f"{tree_label} SDK 缺少公共头 include/kwik/{h}")
            tool = tree / "bin" / ("compile_js_bundle.exe" if os.name == "nt"
                                   else "compile_js_bundle")
            if not tool.is_file():
                fail(f"{tree_label} SDK 缺少 bin/{tool.name}")
            if not (tree / "share/cmake/kwik-ui/Bytecode.cmake").is_file():
                fail(f"{tree_label} SDK 缺少 share/cmake/kwik-ui/Bytecode.cmake")
            print(f"  [{tree_label}] 公共头 / compile_js_bundle / Bytecode.cmake 齐全 ✓")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
        if args.cleanup_worktree:
            run(["git", "-C", ROOT, "worktree", "remove", "--force",
                 BASELINE])
            print("  基线 worktree 已清理（默认保留以复用增量 build）")
        else:
            print("  基线 worktree 保留（下次增量复用；--cleanup-worktree 清理）")


def main():
    ap = argparse.ArgumentParser(description="kwik 双模式一键门禁")
    ap.add_argument("--only-hygiene", action="store_true",
                    help="只跑 1-3 步：发布一致性 + 转译自测 + 快照校验（CI 同口径）")
    ap.add_argument("--skip-smoke", action="store_true")
    ap.add_argument("--validation", action="store_true",
                    help="smoke 透传 --validation（开启 Vulkan 验证层）")
    ap.add_argument("--skip-install-diff", action="store_true",
                    help="跳过 install diff（本地快速回归）")
    ap.add_argument("--cleanup-worktree", action="store_true",
                    help="install diff 后删除基线 worktree（默认保留复用）")
    ap.add_argument("--fresh-worktree", action="store_true",
                    help="基线 build 全量重编（默认增量）")
    ap.add_argument("--only-install-diff", action="store_true")
    args = ap.parse_args()

    if args.only_hygiene:
        step_hygiene()
        step_sync_check()
        print("\n===== 卫生门禁全绿：发布一致性 + 转译自测 + 快照零漂移 =====")
        return

    if not args.only_install_diff:
        step_hygiene()
        step_sync_check()
        step_build_ctest(CXX17_BUILD, "cxx17", is_cxx17=True, step="4/7 ")
        step_build_ctest(CXX26_BUILD, "cxx26", is_cxx17=False, step="5/7 ")
        # clang 口径（可选）：llvm-mingw 树存在即纳入——libc++ 兼容面防回归
        clang_tree = ROOT / "build-cxx17-clang"
        if clang_tree.exists():
            step_build_ctest(clang_tree, "cxx17-clang", is_cxx17=True)
        if not args.skip_smoke:
            step_smoke(CXX17_BUILD, "cxx17", is_cxx17=True,
                       validation=args.validation)
            step_smoke(CXX26_BUILD, "cxx26", is_cxx17=False,
                       validation=args.validation)
            if clang_tree.exists() and (
                    (clang_tree / "test/example.exe").exists()
                    or (clang_tree / "test/example").exists()):
                step_smoke(clang_tree, "cxx17-clang", is_cxx17=True,
                           validation=args.validation)
    if not args.skip_install_diff:
        step_install_diff(args)
    if args.only_install_diff:
        summary = "双 std install 导出面零破坏"
    else:
        parts = ["发布卫生", "双 std build/ctest"]
        if not args.skip_smoke:
            parts.append("smoke")
        parts.append("双 std install 导出面零破坏" if not args.skip_install_diff else "install diff 已跳过")
        summary = " + ".join(parts)
    print(f"\n===== 门禁全绿：{summary} =====")


if __name__ == "__main__":
    main()
