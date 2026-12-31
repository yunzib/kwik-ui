#!/usr/bin/env python3
"""golden image 回归：example 离屏跑指定 demo → 回读 swapchain → 与基线比像素

用法（通常在 build/test 目录，与 smoke.py 同口径；也可 --exe 指定）:
  python ../../test/tools/golden.py                 # 跑默认场景并对比 test/golden/*.png
  python ../../test/tools/golden.py --update        # 用当前输出重生成基线
  python ../../test/tools/golden.py view text       # 只跑指定场景
  python ../../test/tools/golden.py --max-diff 3 --max-ratio 0.002

机制: example 以 KWIK_SMOKE_FRAMES=N + KWIK_SMOKE_OFFSCREEN=1 跑到 N 帧退出；
VulkanContext 在 KWIK_CAPTURE=<ppm> 下把每个实际渲染帧回读覆盖写 PPM（最后一帧
= 最终画面）。本工具把 PPM 转成 RGB PNG 作基线，对比按“通道差 > max-diff 的
像素占比”判定；KWIK_FORCE_SCALE=1 固定渲染比例，保证不同显示器/CI 工作区下
输出尺寸一致。

依赖: Python 3 标准库（zlib/struct）——PNG 由本工具自编码（filter 0），不用
Pillow/ffmpeg，CI 零额外依赖。
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

# 默认场景（薄版 5–8 个代表面：矩形/渐变/字形/图片/控件/布局/毛玻璃）。
# 只收首屏静态场景——动画类（spinner/animation/timer）相位随帧变化，不进基线。
DEFAULT_SCENES = ["view", "gradient", "text", "image", "button", "flex", "glass"]

ERROR_PAT = re.compile(r"\[Error\]|failed: -4|Assertion|DEVICE_LOST")
ANSI_PAT = re.compile(r"\x1b\[[0-9;]*m")
PNG_SIG = b"\x89PNG\r\n\x1a\n"


# ── PPM（P6）读写 ─────────────────────────────────────────────────────────
def read_ppm(path: Path):
    data = path.read_bytes()
    if data[:2] != b"P6":
        raise ValueError(f"{path}: 不是 P6 PPM")
    pos, fields = 2, []
    while len(fields) < 3:
        while pos < len(data) and data[pos : pos + 1].isspace():
            pos += 1
        if data[pos : pos + 1] == b"#":
            while pos < len(data) and data[pos : pos + 1] not in (b"\n", b"\r"):
                pos += 1
            continue
        start = pos
        while pos < len(data) and not data[pos : pos + 1].isspace():
            pos += 1
        fields.append(int(data[start:pos]))
    pos += 1    # 跳过 maxval 后的单个空白
    w, h, maxval = fields
    if maxval != 255:
        raise ValueError(f"{path}: 仅支持 8bit PPM（maxval={maxval}）")
    pixels = data[pos : pos + w * h * 3]
    if len(pixels) != w * h * 3:
        raise ValueError(f"{path}: 像素数据不足（{len(pixels)} != {w * h * 3}）")
    return w, h, pixels


def write_png(path: Path, w: int, h: int, rgb: bytes):
    """RGB8 PNG，全部行走 filter 0（本工具自解码同口径，无外部依赖）。"""
    raw = bytearray()
    stride = w * 3
    for y in range(h):
        raw.append(0)
        raw += rgb[y * stride : (y + 1) * stride]

    def chunk(tag: bytes, payload: bytes) -> bytes:
        return (struct.pack(">I", len(payload)) + tag + payload
                + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF))

    png = PNG_SIG
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))    # RGB8
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png)


def read_png(path: Path):
    """解码 8bit RGB/RGBA PNG（含 0–4 全部 filter），返回 (w, h, rgb)。"""
    data = path.read_bytes()
    if data[:8] != PNG_SIG:
        raise ValueError(f"{path}: 不是 PNG")
    pos, idat = 8, b""
    w = h = depth = color = 0
    while pos < len(data):
        ln = struct.unpack(">I", data[pos : pos + 4])[0]
        tag = data[pos + 4 : pos + 8]
        payload = data[pos + 8 : pos + 8 + ln]
        pos += 12 + ln
        if tag == b"IHDR":
            w, h, depth, color = struct.unpack(">IIBB", payload[:10])
            if payload[12] != 0:
                raise ValueError(f"{path}: 不支持隔行 PNG")
        elif tag == b"IDAT":
            idat += payload
        elif tag == b"IEND":
            break
    if depth != 8 or color not in (2, 6):
        raise ValueError(f"{path}: 仅支持 8bit RGB/RGBA（depth={depth}, color={color}）")
    channels = 3 if color == 2 else 4
    raw = zlib.decompress(idat)
    stride = w * channels
    out = bytearray(stride * h)
    prev = bytearray(stride)
    p = 0
    for y in range(h):
        f = raw[p]
        p += 1
        line = bytearray(raw[p : p + stride])
        p += stride
        if f == 1:    # Sub
            for i in range(channels, stride):
                line[i] = (line[i] + line[i - channels]) & 0xFF
        elif f == 2:    # Up
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif f == 3:    # Average
            for i in range(stride):
                a = line[i - channels] if i >= channels else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif f == 4:    # Paeth
            for i in range(stride):
                a = line[i - channels] if i >= channels else 0
                b = prev[i]
                c = prev[i - channels] if i >= channels else 0
                pp = a + b - c
                pa, pb, pc = abs(pp - a), abs(pp - b), abs(pp - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 0xFF
        elif f != 0:
            raise ValueError(f"{path}: 非法 filter {f}")
        out[y * stride : (y + 1) * stride] = line
        prev = line
    if channels == 4:
        rgb = bytearray(w * h * 3)
        for i in range(w * h):
            rgb[i * 3 : i * 3 + 3] = out[i * 4 : i * 4 + 3]
        return w, h, bytes(rgb)
    return w, h, bytes(out)


# ── 采集与对比 ────────────────────────────────────────────────────────────
def run_scene(exe: str, scene: str, frames: int, work: Path, timeout: int, backend: "str | None" = None):
    ppm = work / f"{scene}.ppm"
    env = dict(os.environ)
    env.update({
        "KWIK_SMOKE_FRAMES": str(frames),
        "KWIK_SMOKE_OFFSCREEN": "1",    # 窗口不弹出（渲染照常）
        "KWIK_FORCE_SCALE": "1",        # 固定 S₀=1：基线跨机、跨 CI 可复现
        "KWIK_CAPTURE": str(ppm),       # 后端逐帧回读（覆盖写）
    })
    if backend:
        env["KWIK_RENDER_BACKEND"] = backend
    t0 = time.time()
    try:
        # Python 3.6 兼容：不使用 3.7+ 的 capture_output/text/errors 参数
        p = subprocess.run([exe, scene], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           universal_newlines=True, timeout=timeout, env=env)
        rc, out = p.returncode, (p.stdout or "") + (p.stderr or "")
    except subprocess.TimeoutExpired as e:
        so = e.stdout if isinstance(e.stdout, str) else (e.stdout or b"").decode(errors="replace")
        se = e.stderr if isinstance(e.stderr, str) else (e.stderr or b"").decode(errors="replace")
        out = so + se
        return None, f"TIMEOUT ({timeout}s)", time.time() - t0, out
    errs = [l.strip() for l in out.splitlines() if ERROR_PAT.search(ANSI_PAT.sub("", l))]
    if rc != 0 or errs:
        return None, f"example rc={rc}" + (f"; {errs[0][:80]}" if errs else ""), time.time() - t0, out
    if not ppm.exists():
        return None, "无回读输出（KWIK_CAPTURE 未生效/场景无渲染帧）", time.time() - t0, out
    return ppm, None, time.time() - t0, out


def compare(a: bytes, b: bytes, w: int, h: int, max_diff: int):
    """返回 (最坏通道差, 超差像素数, 总像素数)。"""
    worst = 0
    bad = 0
    for i in range(0, w * h * 3, 3):
        d = abs(a[i] - b[i])
        d1 = abs(a[i + 1] - b[i + 1])
        d2 = abs(a[i + 2] - b[i + 2])
        if d1 > d:
            d = d1
        if d2 > d:
            d = d2
        if d > worst:
            worst = d
        if d > max_diff:
            bad += 1
    return worst, bad, w * h


def main():
    # Windows 控制台默认 GBK：example 输出含 UTF-8 替换字符时 print 会抛
    # UnicodeEncodeError，统一降级为替换字符
    try:
        sys.stdout.reconfigure(errors="replace")
    except AttributeError:
        pass
    argv = sys.argv[1:]
    repo = Path(__file__).resolve().parents[2]
    baseline_dir = repo / "test" / "golden"

    def take_opt(name, default):
        nonlocal argv
        if name in argv:
            i = argv.index(name)
            val = argv[i + 1]
            del argv[i : i + 2]
            return val
        return default

    exe = take_opt("--exe", "./example.exe" if os.name == "nt" else "./example")
    frames = int(take_opt("--frames", "40"))
    timeout = int(take_opt("--timeout", "240"))
    max_diff = int(take_opt("--max-diff", "3"))
    max_ratio = float(take_opt("--max-ratio", "0.001"))
    backend = take_opt("--backend", None)
    update = "--update" in argv
    keep = "--keep" in argv
    argv = [a for a in argv if not a.startswith("--")]
    scenes = argv or DEFAULT_SCENES

    if not Path(exe).exists() and not shutil.which(exe):
        print(f"example 不存在: {exe}（在 build/test 下运行或 --exe 指定）")
        return 2

    # 采集目录放 CWD（build/test）而非系统 temp：部分环境对临时目录的外来
    # 进程写盘有限制（example 打不开 ofstream），构建树内无此问题
    work = Path(tempfile.mkdtemp(prefix="golden-work-", dir="."))
    try:
        failed = 0
        for scene in scenes:
            ppm, err, secs, out = run_scene(exe, scene, frames, work, timeout, backend)
            if err:
                failed += 1
                print(f"{scene:<12} FAIL     {secs:5.1f}s  {err}")
                if keep:
                    print(f"    example 输出: {out[-1200:]}")
                continue
            w, h, rgb = read_ppm(ppm)
            base = baseline_dir / f"{scene}.png"
            if update:
                write_png(base, w, h, rgb)
                print(f"{scene:<12} UPDATE   {secs:5.1f}s  {w}x{h} -> {base.relative_to(repo)}")
                continue
            if not base.exists():
                failed += 1
                print(f"{scene:<12} FAIL     {secs:5.1f}s  基线缺失: {base.relative_to(repo)}（先 --update）")
                continue
            bw, bh, brgb = read_png(base)
            if (bw, bh) != (w, h):
                failed += 1
                print(f"{scene:<12} FAIL     {secs:5.1f}s  尺寸不一致 基线 {bw}x{bh} vs 采集 {w}x{h}")
                continue
            worst, bad, total = compare(rgb, brgb, w, h, max_diff)
            ratio = bad / total
            ok = ratio <= max_ratio
            if not ok:
                failed += 1
            print(f"{scene:<12} {'PASS' if ok else 'FAIL'}     {secs:5.1f}s  "
                  f"bad={ratio * 100:.3f}% maxdiff={worst} ({bad}/{total})")

        print(f"\n===== golden: {len(scenes) - failed}/{len(scenes)} passed"
              f"（max-diff={max_diff}, max-ratio={max_ratio * 100:.2f}%）=====")
        return 1 if failed else 0
    finally:
        if keep:
            print(f"\n采集目录保留: {work}")
        else:
            shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
