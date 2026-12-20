#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""F03. Combine overlapping X1EFrameTrace v2 snapshots of one drag."""
import argparse
from collections import Counter
import math
from pathlib import Path
import re
import runpy
import statistics
import sys

parse = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                            'perf-suite/ui_smoothness_6layer.py'))['parse_ftrace_plist']


def report_timing(rows, steps):
    # hw_frame is read after programming the flip. Compare the arrival
    # times of those same swaps separately from their time in the driver.
    for name, delayed in (("跨一周期", False), ("跨多周期", True)):
        pairs = [(a, b) for a, b, n in zip(rows, rows[1:], steps)
                 if n and (n > 1) == delayed]
        if not pairs:
            continue
        arrivals = [(b['submit_ns'] - a['submit_ns']) / 1e6 for a, b in pairs]
        latency = [b['present_us'] / 1000 for _, b in pairs]
        print(f"{name} {len(pairs)} 组，提交间隔中位数 {statistics.median(arrivals):.3f} ms，"
              f"后一帧驱动耗时中位数 {statistics.median(latency):.3f} ms")


def measure(paths, trim=0, timing=False, reference=None):
    if not math.isfinite(trim) or trim < 0:
        raise ValueError("裁剪秒数须为非负有限值")
    frames = {}
    hz = None
    for path in paths:
        trace = parse(path)
        if not trace or not trace.get('records'):
            raise ValueError(f'{path} 无有效帧记录')
        if hz is not None and hz != trace['refresh_hz']:
            raise ValueError('采样中途切换了刷新率')
        hz = trace['refresh_hz']
        for frame in trace['records']:
            seq = frame['seq']
            old = frames.get(seq)
            if old and old['submit_ns'] != frame['submit_ns']:
                raise ValueError(f'序号 {seq} 属于不同轮次')
            if not old or not old['present_us']:
                frames[seq] = frame
    if len(frames) < 3 or min(frames) != 1 or max(frames) != len(frames):
        raise ValueError('序号不完整，需在 512 条记录被覆盖前多取快照')
    # Ignore the initial button press. present_us stops at programming for
    # flips, and at the end of the CPU copy for the fallback path.
    rows = [frames[i] for i in range(2, len(frames) + 1)]
    failed = sum(r['gpu_timeout'] or r['copy_failed'] for r in rows)
    if failed or any(not r['present_us'] for r in rows):
        raise ValueError(f'超时或复制失败 {failed} 帧，存在未完成或失败的帧')
    times = [r['submit_ns'] + 1000 * r['present_us'] for r in rows]
    if any(a >= b for a, b in zip(times, times[1:])):
        raise ValueError('画面更新时间未递增')
    # Validate the complete trace before excluding button-down / button-up.
    # Use elapsed time so that a slower run does not discard more seconds.
    if reference is not None or trim:
        if reference is not None:
            ranges = re.findall(r'\bsample_ns=(\d+)\.\.(\d+)(?=\s|$)', reference.read_text())
            if len(ranges) != 1:
                raise ValueError('请提供同一轮 check-drag-reference 的单次完整输出')
            low, high = map(int, ranges[0])
            if not times[0] <= low < high <= times[-1]:
                raise ValueError('驱动记录没有覆盖本轮窗口采样区间')
        else:
            low, high = times[0] + trim * 1e9, times[-1] - trim * 1e9
        rows = [r for r, t in zip(rows, times) if low <= t <= high]
        times = [t for t in times if low <= t <= high]
        if len(rows) < 2:
            raise ValueError('裁剪后不足两帧')
    dt = sorted((b-a)/1e6 for a, b in zip(times, times[1:]))
    deltas = [(b['hw_frame'] - a['hw_frame']) & 0xffffffff
              for a, b in zip(rows, rows[1:])]
    steps = Counter(deltas)
    if not any(r['hw_frame'] for r in rows):
        raise ValueError('没有面板帧计数')
    if any(n >= 0x80000000 for n in steps):
        raise ValueError('面板帧计数倒退')
    # Count hardware refreshes with no new submission. These can be
    # intentional when the window moves less than a point in one period.
    span = sum(delta * count for delta, count in steps.items())
    empty = sum((delta - 1) * count for delta, count in steps.items() if delta > 1)
    if reference is not None:
        print(f"窗口采样区间内保留 {(times[-1]-times[0])/1e9:.3f} 秒，", end="")
    elif trim:
        print(f"首尾各裁 {trim:g} 秒，保留 {(times[-1]-times[0])/1e9:.3f} 秒，", end="")
    print(f"{hz} Hz，直接翻帧 {sum(r['flipped'] for r in rows)}/{len(rows)}，"
          f"每秒更新 {1000/statistics.mean(dt):.2f} 次，"
          f"间隔中位数 {statistics.median(dt):.3f} ms，P95 {dt[int(.95*len(dt))]:.3f} ms，"
          f"跨刷新周期分布 {dict(sorted(steps.items()))}，"
          f"中间无新提交的周期 {empty}/{span}，同周期额外提交 {steps[0]}")
    if timing:
        # Driver programming times, not the physical panel scan. Short
        # traces cannot resolve a 1% tail independently of the worst gap.
        if len(dt) >= 100:
            tail = math.ceil(len(dt) / 100)
            print(f"驱动更新间隔 P99 {dt[math.ceil(.99 * len(dt)) - 1]:.2f} ms，"
                  f"最慢 1%（{tail} 个间隔）折合 {1000 / statistics.mean(dt[-tail:]):.1f} 帧/秒，"
                  f"最长 {dt[-1]:.2f} ms")
        report_timing(rows, deltas)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('paths', type=Path, nargs='+')
    interval = parser.add_mutually_exclusive_group()
    interval.add_argument('--trim', type=float, default=0,
                          help='从首尾各去除指定秒数，默认保留完整的拖动区间')
    interval.add_argument('--reference', type=Path,
                          help='只统计同一轮 check-drag-reference 输出所覆盖的时间')
    parser.add_argument('--timing', action='store_true',
                        help='对比连续刷新和跨过刷新周期时的提交节奏及驱动耗时')
    args = parser.parse_args()
    try:
        measure(args.paths, args.trim, args.timing, args.reference)
    except (ValueError, OSError) as err:
        sys.exit(str(err))
