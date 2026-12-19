#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""F03. Combine overlapping X1EFrameTrace v2 snapshots of one drag."""
from collections import Counter
from pathlib import Path
import runpy
import statistics
import sys

parse = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                            'perf-suite/ui_smoothness_6layer.py'))['parse_ftrace_plist']


def measure(paths):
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
    dt = sorted((b-a)/1e6 for a, b in zip(times, times[1:]))
    if dt[0] <= 0:
        raise ValueError('画面更新时间未递增')
    steps = Counter((b['hw_frame']-a['hw_frame']) & 0xffffffff
                    for a, b in zip(rows, rows[1:]))
    if not any(r['hw_frame'] for r in rows):
        raise ValueError('没有面板帧计数')
    print(f"{hz} Hz，直接翻帧 {sum(r['flipped'] for r in rows)}/{len(rows)}，"
          f"每秒更新 {1000/statistics.mean(dt):.2f} 次，"
          f"间隔中位数 {statistics.median(dt):.3f} ms，P95 {dt[int(.95*len(dt))]:.3f} ms，"
          f"跨刷新周期分布 {dict(sorted(steps.items()))}")


if __name__ == '__main__':
    try:
        measure(sys.argv[1:])
    except (ValueError, OSError) as err:
        sys.exit(str(err))
