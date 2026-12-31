#!/usr/bin/env python3
"""冒烟测试：遍历示例 → N 帧自动退出 → 扫描错误 → 报告

用法（在 build/test 目录）:
  python ../../tools/smoke.py            # 跑默认示例集（50 个）
  python ../../tools/smoke.py --ext      # 默认集 + 默认 OFF 扩展示例（需扩展 ON 构建）
  python ../../tools/smoke.py a b c      # 只跑指定示例
  python ../../tools/smoke.py --frames 400 --validation

判定: 进程退出码(KWIK_SMOKE_FRAMES 模式下 = Log::error 计数) + 输出扫描
([Error]/failed: -4/Assertion/DEVICE_LOST)
"""
import os
import re
import subprocess
import sys
import time

# 默认示例集：50 个非扩展示例（image 已稳定保留在默认集中；个别环境
# 如遇退出段错误可用 --exclude image 局部排除）。
DEMOS = [
    "view", "gradient", "text", "button", "flex", "grid", "stack", "image",
    "input", "textarea", "dropdown", "radiobutton", "checkbox", "slider",
    "progress", "switch", "line", "spinner", "tabs", "table", "richtext",
    "theme", "layer", "animation", "transition", "rotate", "scrollview",
    "lazylist", "scroll_events", "form_keyboard", "pointer_cursor", "gauge", "progressring", "spinbox", "glass", "timer",
    "chart", "datepicker", "car", "g2d", "g3d", "example", "selectable",
    "docs", "expansion", "video_stream", "video_media", "dataplane", "trend", "scope",
]

# 默认 OFF 扩展示例（KWIK_ENABLE_CODEEDITOR / KWIK_ENABLE_TEXTEDITOR）：
# 不进入默认构建的 DEMOS；显式 --ext 或点名运行（需扩展 ON 的构建）。
EXT_DEMOS = ["codeeditor", "texteditor"]
ERROR_PAT = re.compile(r"\[Error\]|failed: -4|Assertion|DEVICE_LOST")
ANSI_PAT = re.compile(r"\[[0-9;]*m")


def run_demo(demo: str, frames: int, validation: bool, exe: str, offscreen: bool = False):
    env = dict(os.environ)
    env["KWIK_SMOKE_FRAMES"] = str(frames)
    env["KWIK_VALIDATION"] = "1" if validation else "0"
    if offscreen:
        env["KWIK_SMOKE_OFFSCREEN"] = "1"    # example 冒烟路径跳过 Show（窗口不弹出）
    t0 = time.time()
    try:
        # Python 3.6 兼容：不使用 3.7+ 的 capture_output/text/errors 参数
        p = subprocess.run([exe, demo], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           universal_newlines=True, timeout=frames // 20 + 30, env=env)
        rc, out = p.returncode, (p.stdout or "") + (p.stderr or "")
    except subprocess.TimeoutExpired as e:
        # universal_newlines 时 e.stdout/e.stderr 为 str（或 None），统一成 str
        so = e.stdout if isinstance(e.stdout, str) else (e.stdout or b"").decode(errors="replace")
        se = e.stderr if isinstance(e.stderr, str) else (e.stderr or b"").decode(errors="replace")
        out = so + se
        return "TIMEOUT", out, time.time() - t0
    hits = [l.strip() for l in out.splitlines() if ERROR_PAT.search(ANSI_PAT.sub("", l))]
    status = "PASS" if rc == 0 and not hits else "FAIL"
    return status, hits, time.time() - t0


def main():
    argv = sys.argv[1:]
    frames, validation = 40, False
    if "--frames" in argv:
        i = argv.index("--frames")
        frames = int(argv[i + 1])
        del argv[i:i + 2]
    validation = "--validation" in argv
    offscreen = "--offscreen" in argv    # 窗口不弹出（渲染照常；手动运行不受影响）
    include_ext = "--ext" in argv        # 追加默认 OFF 扩展示例（需扩展 ON 构建）
    exclude = set()
    if "--exclude" in argv:              # 逗号分隔的排除集（如 deferred ext）
        i = argv.index("--exclude")
        exclude = set(argv[i + 1].split(","))
        del argv[i:i + 2]
    args = [a for a in argv if not a.startswith("--")]
    default_list = DEMOS + EXT_DEMOS if include_ext else DEMOS
    demos = [d for d in (args if args else default_list) if d not in exclude]

    exe = "./example.exe" if os.name == "nt" else "./example"
    results, failed = [], 0
    for demo in demos:
        status, detail, secs = run_demo(demo, frames, validation, exe, offscreen)
        if status != "PASS":
            failed += 1
        results.append((demo, status, secs, detail))
        print(f"{demo:<12} {status:<8} {secs:5.1f}s  " + ("; ".join(detail[:2])[:120] if detail else ""), flush=True)

    print(f"\n===== smoke: {len(demos) - failed}/{len(demos)} passed =====")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
