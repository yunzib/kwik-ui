#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""kwik_sync17.py — packages_gen17 快照同步（一条命令）

cxx26 主线（packages/ 的 .cppm/.cpp）是唯一事实源；packages_gen17/ 是 cxx17
经典构建的提交快照（转译头/.gen.cpp + 代码生成表）。本脚本把两件事合成
一步，改完源码跑一次即可提交：

  1. kwik_transpile.py    — .cppm/.cpp 全量转译 → packages_gen17/kwik/
  2. kwik_props_codegen.py — 反射替代表（4 张）→ packages_gen17/kwik/

用法:
  python scripts/kwik_sync17.py            # 同步快照
  python scripts/kwik_sync17.py --check    # 只校验（漂移即非零退出，CI 用）
"""

import argparse
import subprocess
import sys
from pathlib import Path

# Windows 控制台默认 GBK：子进程输出 UTF-8 替换字符（\ufffd）时 print 会抛
# UnicodeEncodeError（同步已完成的文件不回滚，但调用方误判失败）——统一降级
for _s in (sys.stdout, sys.stderr):
    if hasattr(_s, "reconfigure"):
        _s.reconfigure(encoding="utf-8", errors="replace")


def run(cmd):
    # encoding 显式 utf-8：子进程输出中文（Windows 默认 GBK 解码会炸读线程）
    # Python 3.6 兼容：text/capture_output 是 3.7+ 参数，用 universal_newlines + PIPE
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True,
                       encoding="utf-8", errors="replace")
    if r.returncode != 0:
        sys.exit(f"kwik_sync17: {' '.join(cmd)} 失败 (rc={r.returncode})\n{r.stdout}{r.stderr}")
    return r.stdout.strip()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".", help="仓库根")
    ap.add_argument("--check", action="store_true", help="只校验快照新鲜度")
    args = ap.parse_args()
    root = Path(args.root).resolve()
    py = sys.executable
    scripts = root / "scripts"
    snap = root / "packages_gen17"
    if not snap.is_dir():
        if args.check:
            sys.exit("kwik_sync17: packages_gen17 快照不存在——先运行（不带 --check）本脚本")
        snap.mkdir(parents=True)

    if args.check:
        # 校验：重生成到临时目录，与快照逐字节比对
        import shutil
        import tempfile
        tmp = Path(tempfile.mkdtemp(prefix="gen17chk_"))
        try:
            run([py, str(scripts / "kwik_transpile.py"), "--root", str(root), "--out", str(tmp)])
            run([py, str(scripts / "kwik_props_codegen.py"), "--root", str(root), "--out", str(tmp)])
            r = subprocess.run(["git", "-C", str(root), "diff", "--no-index", "--quiet",
                                str(snap), str(tmp)])
            if r.returncode != 0:
                sys.exit("kwik_sync17: packages_gen17 快照与源漂移——运行 kwik_sync17.py 同步")
            print("kwik_sync17 --check OK: 快照与源一致")
        finally:
            shutil.rmtree(tmp, ignore_errors=True)
    else:
        # 镜像式同步：regen 到临时目录 → 与快照做文件集合对齐（源侧已删除
        # 的文件快照同样删除——孤儿 gen.cpp 残留会让 --check 与构建 glob
        # 捡到陈旧 TU）→ 全量覆盖拷贝
        import shutil
        import tempfile
        tmp = Path(tempfile.mkdtemp(prefix="gen17sync_"))
        out1 = run([py, str(scripts / "kwik_transpile.py"), "--root", str(root), "--out", str(tmp)])
        run([py, str(scripts / "kwik_props_codegen.py"), "--root", str(root), "--out", str(tmp)])
        gen_files = {p.relative_to(tmp).as_posix() for p in tmp.rglob("*") if p.is_file()}
        removed = 0
        for p in sorted(snap.rglob("*")):
            if p.is_file() and p.relative_to(snap).as_posix() not in gen_files:
                p.unlink()
                removed += 1
        for src in tmp.rglob("*"):
            if src.is_file():
                dst = snap / src.relative_to(tmp)
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(src, dst)
        shutil.rmtree(tmp, ignore_errors=True)
        print(f"{out1}")
        print(f"kwik_sync17: 镜像完成（孤儿清理 {removed} 个文件）")


if __name__ == "__main__":
    main()
