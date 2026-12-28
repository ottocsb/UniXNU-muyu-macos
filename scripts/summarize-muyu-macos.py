#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Summarize P37 kernel diagnostics. Times are kernel uptime, in seconds."""
import argparse
from pathlib import Path
import re

PERF = re.compile(
    r"\[\s*(\d+\.\d+)\]: .*?muyu perf: ms=(\d+) copies=(\d+) cps_x100=\d+ "
    r"avg_us=(\d+) max_us=(\d+) bytes=(\d+) missed=(\d+) free_pages=(\d+) compressed_pages=(\d+)"
)
RUN = re.compile(r"muyu outside: ([\w-]+) \[0x([\da-f]+),0x([\da-f]+)\)")


def summarize(lines, start, end):
    samples = []
    candidates = []
    unused = 0
    for line in lines:
        if "muyu outside: window=" in line or "memory outside the span:" in line:
            print(line.strip())
        if run := RUN.search(line):
            reason, lo, hi = run.groups()
            lo, hi = int(lo, 16), int(hi, 16)
            if reason == "invalid" and lo == hi == 0:
                unused += 1
            else:
                print(run[0])
            if reason == "candidate":
                candidates.append((lo, hi))
        if match := PERF.search(line):
            t = float(match[1])
            row = tuple(map(int, match.groups()[1:]))
            # Only include complete intervals inside the chosen scene.
            if t - row[0] / 1000 >= start and t <= end:
                samples.append(row)
    print(f"unused slots={unused} candidate runs={len(candidates)} "
          f"before span check={sum(hi-lo for lo, hi in candidates) / 2**20:.2f} MiB")
    if not samples:
        raise SystemExit("No complete P37 copy intervals in the requested range")
    ms, frames, avg, peak, sizes, lost, free, compressed = zip(*samples)
    seconds = sum(ms) / 1000
    count = sum(frames)
    mean = sum(n * us for n, us in zip(frames, avg)) / count if count else 0
    print(f"intervals={len(samples)} measured={seconds:.3f}s copies={count} missed={sum(lost)} "
          f"copies/s={count/seconds:.2f} mean={mean/1000:.3f}ms max={max(peak)/1000:.3f}ms "
          f"volume={sum(sizes)/2**20:.1f} MiB")
    print(f"free={min(free)/64:.1f}..{max(free)/64:.1f} MiB "
          f"compressed logical pages={min(compressed)}..{max(compressed)}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--start", type=float, default=0)
    parser.add_argument("--end", type=float, default=float("inf"))
    args = parser.parse_args()
    with args.log.open(errors="replace") as stream:
        summarize(stream, args.start, args.end)
