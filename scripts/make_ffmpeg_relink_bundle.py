#!/usr/bin/env python3
"""生成 FFmpeg LGPL 静态链接合规 relink 材料包（对外分发时执行）。

用法（发布构建完成后）：
    python scripts/make_ffmpeg_relink_bundle.py --build-dir build-release
    python scripts/make_ffmpeg_relink_bundle.py --build-dir build-release --out release/ffmpeg-relink

产物目录包含：
  lib/libav*.a, libsw*.a     本次发布构建的 FFmpeg 静态库（可替换后重链接）
  COPYING.LGPLv2.1           FFmpeg LGPL 许可全文
  ffmpeg-version.txt         FFmpeg 版本/构建配置/对应源码快照说明
  ffmpeg-config.mak          实际 configure 的 config.mak（构建标志留痕）
  sdk-libs/                  build/install/lib 下的 kwik 静态库（若已安装 SDK）
  README.txt                 分发义务与重链接步骤说明
  manifest.json              文件清单与 SHA-256

脚本不修改构建产物；对外发布时随产物分发该目录并在发布说明指向它。
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

for _s in (sys.stdout, sys.stderr):
    if hasattr(_s, "reconfigure"):
        _s.reconfigure(encoding="utf-8", errors="replace")

ROOT = Path(__file__).resolve().parent.parent
FFMPEG_LIBS = [
    "libavformat/libavformat.a",
    "libavcodec/libavcodec.a",
    "libswscale/libswscale.a",
    "libswresample/libswresample.a",
    "libavutil/libavutil.a",
]


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def git_commit() -> str:
    try:
        r = subprocess.run(
            ["git", "-C", str(ROOT), "rev-parse", "--short", "HEAD"],
            capture_output=True,
            text=True,
            timeout=10,
        )
        if r.returncode == 0:
            return r.stdout.strip()
    except Exception:
        pass
    return "(unknown)"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--build-dir", default="build-release", help="发布构建目录（默认 build-release）")
    ap.add_argument("--out", help="输出目录（默认 <build-dir>/ffmpeg-relink）")
    ap.add_argument("--force", action="store_true", help="输出目录已存在时覆盖")
    args = ap.parse_args()

    build_dir = Path(args.build_dir)
    if not build_dir.is_absolute():
        build_dir = (ROOT / build_dir).resolve()
    if not build_dir.is_dir():
        print(f"构建目录不存在：{build_dir}", file=sys.stderr)
        return 2
    out_dir = Path(args.out) if args.out else build_dir / "ffmpeg-relink"
    if not out_dir.is_absolute():
        out_dir = (ROOT / out_dir).resolve()
    if out_dir.exists():
        if not args.force:
            print(f"输出目录已存在：{out_dir}（加 --force 覆盖）", file=sys.stderr)
            return 2
        shutil.rmtree(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    ffmpeg_build = build_dir / "ffmpeg-build"
    libs = []
    for rel in FFMPEG_LIBS:
        src = ffmpeg_build / rel
        if src.is_file():
            dst = out_dir / "lib" / Path(rel).name
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src, dst)
            libs.append(dst)
    if not libs:
        print(
            f"未找到 FFmpeg 静态库：{ffmpeg_build}/lib*/lib*.a\n"
            f"请先构建视频扩展（cmake --build {build_dir} --target ffmpeg_ext 或完整构建），"
            "并确认 KWIK_ENABLE_VIDEO=ON / KWIK_VIDEO_FFMPEG=ON。",
            file=sys.stderr,
        )
        return 1

    license_src = ROOT / "third_party" / "FFmpeg" / "COPYING.LGPLv2.1"
    if not license_src.is_file():
        print(f"缺少 FFmpeg 许可文件：{license_src}", file=sys.stderr)
        return 1
    shutil.copy2(license_src, out_dir / "COPYING.LGPLv2.1")

    version_info = []
    ffversion = ffmpeg_build / "libavutil" / "ffversion.h"
    if ffversion.is_file():
        version_info.append(ffversion.read_text(encoding="utf-8", errors="replace").strip())
    else:
        version_info.append("FFmpeg 版本文件未生成（运行 configure 后应有 libavutil/ffversion.h）")
    config_mak = ffmpeg_build / "ffbuild" / "config.mak"
    if config_mak.is_file():
        shutil.copy2(config_mak, out_dir / "ffmpeg-config.mak")
    commit = git_commit()
    version_info.extend(
        [
            "",
            "来源仓库快照：third_party/FFmpeg/（随主仓分发，完整源码见主仓对应版本）",
            f"主仓 commit：{commit}",
            "构建脚本：cmake/FFmpeg.cmake（Git bash configure + mingw32-make）",
            "许可：LGPL-2.1+（--disable-gpl --disable-network --enable-static --disable-shared）",
            "最少 LGPL 组件集：mov/matroska 解复用 + h264/hevc/vp8/vp9/mpeg4 解码（无 GPL / 无网络协议）",
        ]
    )
    (out_dir / "ffmpeg-version.txt").write_text("\n".join(version_info) + "\n", encoding="utf-8")

    # 可选：随包附带已安装的 SDK 静态库（便于替换 FFmpeg lib 后重链接）
    sdk_lib_dir = build_dir / "install" / "lib"
    sdk_copied = 0
    if sdk_lib_dir.is_dir():
        for a in sorted(sdk_lib_dir.glob("*.a")):
            dst = out_dir / "sdk-libs" / a.name
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(a, dst)
            sdk_copied += 1

    readme = f"""FFmpeg LGPL 静态链接 relink 材料包
=====================================

本目录用于对外分发包含 FFmpeg 的 KwiK UI 二进制/安装包时，满足
FFmpeg LGPL-2.1+ 的合规义务（本包不是法律意见，正式发布请由发布负责人确认）。

包含内容
--------
- lib/*.a            本次发布构建的 FFmpeg 静态库（{', '.join(p.name for p in libs)}）
- COPYING.LGPLv2.1   FFmpeg LGPL 许可全文
- ffmpeg-version.txt FFmpeg 版本、来源快照与构建说明
- ffmpeg-config.mak  configure 实际构建标志（若生成）
- sdk-libs/*.a       KwiK UI 已安装 SDK 静态库（若有，共 {sdk_copied} 个；供重链接应用侧使用）
- manifest.json      文件 SHA-256 清单

分发要求
--------
1. 随分发物提供本目录（至少 COPYING.LGPLv2.1、ffmpeg-version.txt、
   对应源码获取方式与 lib/*.a）；
2. 在发布说明中告知用户可获取对应版本的 FFmpeg 完整源码（主仓快照
   third_party/FFmpeg/ 或对应 tag/commit 源码包）；
3. 允许用户用修改后的 FFmpeg 重新链接应用：可将修改后的 FFmpeg 静态库
   放回构建树 ffmpeg-build/lib*/lib*.a 后重新执行 CMake 构建，或使用本包
   sdk-libs + lib 中静态库与自己的应用目标文件重链接；
4. 不要移除或替换本目录中的许可文本与版本/重链接说明。

重链接步骤（源码级，推荐）
--------------------------
1. 获取本发布版本对应的主仓源码与 FFmpeg 源码快照 third_party/FFmpeg/；
2. 修改 FFmpeg 后，将生成的 libav*.a / libsw*.a 放回
   <build>/ffmpeg-build/lib*/lib*.a（或按 cmake/FFmpeg.cmake 重新构建）；
3. 重新执行 cmake --build <build> --target <你的应用/example>，CMake 会按
   cmake/FFmpeg.cmake 的链接序重新链接修改后的 FFmpeg；
4. 将新的二进制与对应 FFmpeg 源码/许可材料一并分发。

详见主仓 third_party/README.md「FFmpeg 合规与重链接」与 docs/交付与发布.md。
"""
    (out_dir / "README.txt").write_text(readme, encoding="utf-8")

    manifest = {
        "generator": "scripts/make_ffmpeg_relink_bundle.py",
        "repo_commit": commit,
        "build_dir": str(build_dir),
        "files": [],
    }
    for p in sorted(out_dir.rglob("*")):
        if p.is_file() and p.name != "manifest.json":
            manifest["files"].append(
                {"path": p.relative_to(out_dir).as_posix(), "size": p.stat().st_size, "sha256": sha256(p)}
            )
    (out_dir / "manifest.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    print(f"FFmpeg relink 材料包已生成：{out_dir}")
    print(f"  FFmpeg 静态库：{len(libs)} 个，SDK 静态库：{sdk_copied} 个")
    print(f"  许可：{out_dir / 'COPYING.LGPLv2.1'}")
    print(f"  清单：{out_dir / 'manifest.json'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
