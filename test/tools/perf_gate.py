#!/usr/bin/env python3
"""性能门禁：10 / 20 / 60Hz 分阶段压测 + frameStats 扩展指标阈值校验。

用法（通常由 ctest 在 build/test 目录执行）:
  python ../../test/tools/perf_gate.py
  python ../../test/tools/perf_gate.py --exe ./example.exe --frames 1600

机制: 以 KWIK_SMOKE_FRAMES + KWIK_SMOKE_OFFSCREEN 启动 example perf，
页面按 10Hz/20Hz/60Hz 三阶段驱动 JS render → reconcile → layout → paint，
宿主以 16ms 写 HostState 驱动数据延迟；每阶段结束输出
`[perf] phase=<hz> {frameStats JSON}`。脚本校验阶段完整、指标字段齐全、
各阶段耗时/队列/GC 在阈值内且无错误日志。
"""
import json
import math
import os
import re
import subprocess
import sys
import time

REQUIRED_FIELDS = [
    "avgMs", "total", "dropped", "lastInputLatencyMs",
    "jsRenderMs", "reconcileMs", "layoutMs", "paintMs", "dataLatencyMs",
    "queueDepth", "maxQueueDepth", "gcHeapBytes", "gcObjectCount",
]
STAGE_FIELDS = ["jsRenderMs", "reconcileMs", "layoutMs", "paintMs"]
ERROR_PAT = re.compile(r"\[Error\]|failed: -4|Assertion|DEVICE_LOST")
ANSI_PAT = re.compile(r"\x1b\[[0-9;]*m")
PERF_PAT = re.compile(r"\[perf\]\s+([^\s{]+)\s+(\{.*\})")


def parse_perf_lines(out: str):
    entries = []
    for raw in out.splitlines():
        line = ANSI_PAT.sub("", raw)
        m = PERF_PAT.search(line)
        if not m:
            continue
        tag = m.group(1)
        try:
            stats = json.loads(m.group(2))
        except json.JSONDecodeError:
            continue
        entries.append((tag, stats))
    return entries


def main():
    try:
        sys.stdout.reconfigure(errors="replace")
    except AttributeError:
        pass

    argv = sys.argv[1:]

    def take_opt(name, default):
        nonlocal argv
        if name in argv:
            i = argv.index(name)
            val = argv[i + 1]
            del argv[i : i + 2]
            return val
        return default

    exe = take_opt("--exe", "./example.exe" if os.name == "nt" else "./example")
    frames = int(take_opt("--frames", "1600"))
    timeout = int(take_opt("--timeout", "180"))
    max_stage_ms = float(take_opt("--max-stage-ms", "25"))
    max_frame_ms = float(take_opt("--max-frame-ms", "80"))
    max_data_ms = float(take_opt("--max-data-ms", "100"))
    max_queue_depth = int(take_opt("--max-queue-depth", "3"))

    if not os.path.exists(exe):
        print(f"example 不存在: {exe}")
        return 2

    env = dict(os.environ)
    env.update({
        "KWIK_SMOKE_FRAMES": str(frames),
        "KWIK_SMOKE_OFFSCREEN": "1",
        "KWIK_FORCE_SCALE": "1",    # 与 golden 同口径，固定渲染负载
    })

    t0 = time.time()
    try:
        # Python 3.6 兼容：不使用 3.7+ 的 capture_output/text/errors 参数
        p = subprocess.run([exe, "perf"], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           universal_newlines=True, timeout=timeout, env=env)
        rc, out = p.returncode, (p.stdout or "") + (p.stderr or "")
    except subprocess.TimeoutExpired as e:
        so = e.stdout if isinstance(e.stdout, str) else (e.stdout or b"").decode(errors="replace")
        se = e.stderr if isinstance(e.stderr, str) else (e.stderr or b"").decode(errors="replace")
        out = so + se
        print(f"perf_gate FAIL: 超时（{timeout}s）\n{out[-1500:]}")
        return 1
    secs = time.time() - t0

    errors = [l.strip() for l in out.splitlines()
              if ERROR_PAT.search(ANSI_PAT.sub("", l))]
    entries = parse_perf_lines(out)
    tags = [tag for tag, _ in entries]
    phases = {tag[len("phase="):]: stats for tag, stats in entries if tag.startswith("phase=")}
    done = next((stats for tag, stats in entries if tag == "done"), None)
    failures = []

    if rc != 0:
        failures.append(f"example 退出码 {rc}")
    if errors:
        failures.append(f"错误日志: {errors[0][:120]}")
    if "start" not in tags:
        failures.append("缺少 [perf] start 日志")
    for hz in ("10hz", "20hz", "60hz"):
        if hz not in phases:
            failures.append(f"缺少阶段 {hz} 的指标快照")
    if done is None:
        failures.append("缺少 [perf] done 日志（压测未跑完）")

    def check_stats(label, stats):
        for key in REQUIRED_FIELDS:
            if key not in stats:
                failures.append(f"{label}: 缺字段 {key}")
                continue
            val = stats[key]
            if not isinstance(val, (int, float)) or not math.isfinite(val):
                failures.append(f"{label}: 字段 {key} 非有限数值 ({val!r})")
                continue
            if val < 0:
                failures.append(f"{label}: 字段 {key} 为负 ({val})")
        for key in STAGE_FIELDS:
            val = stats.get(key)
            if isinstance(val, (int, float)) and val > max_stage_ms:
                failures.append(f"{label}: {key}={val:.2f}ms > {max_stage_ms}ms")
        if isinstance(stats.get("avgMs"), (int, float)) and stats["avgMs"] > max_frame_ms:
            failures.append(f"{label}: avgMs={stats['avgMs']:.2f}ms > {max_frame_ms}ms")
        if isinstance(stats.get("dataLatencyMs"), (int, float)) and stats["dataLatencyMs"] > max_data_ms:
            failures.append(f"{label}: dataLatencyMs={stats['dataLatencyMs']:.2f}ms > {max_data_ms}ms")
        qd = stats.get("queueDepth")
        mqd = stats.get("maxQueueDepth")
        if isinstance(qd, (int, float)) and qd > max_queue_depth:
            failures.append(f"{label}: queueDepth={qd} > {max_queue_depth}")
        if isinstance(mqd, (int, float)) and mqd > max_queue_depth:
            failures.append(f"{label}: maxQueueDepth={mqd} > {max_queue_depth}")
        if isinstance(stats.get("gcHeapBytes"), (int, float)) and stats["gcHeapBytes"] <= 0:
            failures.append(f"{label}: gcHeapBytes 未采集（{stats.get('gcHeapBytes')}）")
        if isinstance(stats.get("gcObjectCount"), (int, float)) and stats["gcObjectCount"] <= 0:
            failures.append(f"{label}: gcObjectCount 未采集（{stats.get('gcObjectCount')}）")

    for hz in ("10hz", "20hz", "60hz"):
        if hz in phases:
            check_stats(hz, phases[hz])
    if done is not None:
        check_stats("done", done)
        if isinstance(done.get("total"), (int, float)) and done["total"] <= 0:
            failures.append("done: total 帧数为 0")

    for hz in ("10hz", "20hz", "60hz"):
        if hz not in phases:
            continue
        s = phases[hz]
        def fmt(k):
            v = s.get(k, 0)
            return f"{v:.2f}" if isinstance(v, float) else str(v)
        print(f"{hz:<5} js={fmt('jsRenderMs')}ms rec={fmt('reconcileMs')}ms "
              f"layout={fmt('layoutMs')}ms paint={fmt('paintMs')}ms "
              f"frame={fmt('avgMs')}ms data={fmt('dataLatencyMs')}ms "
              f"queue={fmt('queueDepth')}/{fmt('maxQueueDepth')} "
              f"gc={fmt('gcHeapBytes')}B/{fmt('gcObjectCount')}obj "
              f"frames={fmt('total')}")

    if failures:
        print("\n===== perf_gate: FAIL =====")
        for f in failures:
            print("  - " + f)
        if errors or done is None:
            print("--- example 输出尾部 ---")
            print(out[-1500:])
        return 1

    print(f"\n===== perf_gate: PASS ({secs:.1f}s) =====")
    return 0


if __name__ == "__main__":
    sys.exit(main())
