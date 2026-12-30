#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Summarize P37 and later kernel diagnostics. Times are kernel uptime, in seconds."""
import argparse
from pathlib import Path
import re

PERF = re.compile(
    r"\[\s*(\d+\.\d+)\]: .*?muyu perf: ms=(\d+) copies=(\d+) cps_x100=\d+ "
    r"avg_us=(\d+) max_us=(\d+) bytes=(\d+) missed=(\d+) free_pages=(\d+) compressed_pages=(\d+)"
)
MAPPING = re.compile(r" mappings=(\d+) map_us=(\d+) flush_us=(\d+) release_us=(\d+)")
PACE = re.compile(
    r"muyu pace: hz=(\d+) notify=(\d+) late=(\d+) accepted=(\d+) queued=(\d+) long=(\d+) "
    r"bins=(\d+),(\d+),(\d+),(\d+) interval_us=(\d+) serial=(\d+) serial_us=(\d+) "
    r"gap_us=(\d+) gpu_gap=(\d+) tail_us=(\d+) over=(\d+)"
)
GAP = re.compile(
    r"muyu gap: valid=(\d+) single=(\d+) pre_us=(\d+) job_us=(\d+) post_us=(\d+) ticks=(\d+)"
)
TRACE = re.compile(
    r"muyu trace: submit=(\d+) retire=(\d+) stamped=(\d+) ticks=(\d+) max_ticks=(\d+) "
    r"frames=(\d+) before_us=(\d+) transfer_us=(\d+) waits=(\d+) wait_us=(\d+) unmatched=(\d+) lost=(\d+) recovery=(\d+)"
)
BOOT = re.compile(r"vm_page_bootstrap: (\d+) free pages, (\d+) wired pages")
TOTAL = re.compile(r"memory outside the span: (\d+) pages adopted, (\d+) refused")
COUNTS = re.compile(r" adopted=(\d+) refused=(\d+)")
PAGE = 16384  # muyu-macos-root
RUN = re.compile(r"muyu outside: ([\w-]+) \[0x([\da-f]+),0x([\da-f]+)\)")


def log_seconds(stamp):
    # XNU libkern/os/log.c prints seconds and a minimum-width %06u
    # microsecond field. P47 includes 162.1000112, i.e. 163.000112 s.
    seconds, microseconds = stamp.split('.')
    return int(seconds) + int(microseconds.ljust(6, '0')) / 1_000_000


def summarize_trace(rows, intervals):
    # CP timestamps count 19.2 MHz ticks per job. Jobs and display swaps are
    # independent populations: never add a job mean to a display frame mean.
    submit, retire, valid, ticks, _, frames, before, transfer, waits, wait, unmatched, lost, recovery = map(sum, zip(*rows))
    print(f"trace intervals={len(rows)}/{intervals} submit={submit} retire={retire} stamped={valid} "
          f"lost={lost} unmatched={unmatched} recovery={recovery}")
    if valid:
        print(f"GPU per job mean={ticks/19200/valid:.3f}ms max={max(r[4] for r in rows)/19200:.3f}ms")
    if frames:
        print(f"display frames={frames} validation-to-transfer={before/1000/frames:.3f}ms "
              f"transfer-to-retire={transfer/1000/frames:.3f}ms waits={waits} wait-total={wait/1000:.3f}ms")


def summarize_pace(rows, intervals):
    rates = sorted({row[0] for row in rows})
    (_, notify, late, accepted, queued, pauses, a, b, c, d, elapsed,
     serial, serial_us, gap, gpu, tail, over, ms) = map(sum, zip(*rows))
    print(f"pace intervals={len(rows)}/{intervals} configured={rates}Hz "
          f"notifications={notify} ({notify*1000/ms:.2f}/s) late={late} "
          f"accepted={accepted} queued={queued} validation-to-retire>16667us={over}")
    print(f"validation intervals <=20/35/50/100ms={a}/{b}/{c}/{d} >100ms={pauses}")
    if a+b+c+d:
        print(f"validation interval <=100ms mean={elapsed/1000/(a+b+c+d):.3f}ms")
    if serial:
        print(f"serial pairs={serial} interval={serial_us/1000/serial:.3f}ms "
              f"previous-validation-to-retire={(serial_us-gap)/1000/serial:.3f}ms "
              f"retire-to-next-validation={gap/1000/serial:.3f}ms")
    if gpu:
        print(f"gaps with global GPU retirement={gpu} last-retire-to-validation={tail/1000/gpu:.3f}ms")


def summarize(lines, start, end):
    samples = []
    traces = []
    mappings = []
    pacing = []
    gaps = []
    gap = None
    pace = None
    trace = None
    candidates = []
    unused = 0
    bootstrap = total = None
    runs = []
    span = None
    for line in lines:
        if match := BOOT.search(line):
            bootstrap = sum(map(int, match.groups()))
        if match := TOTAL.search(line):
            total = tuple(map(int, match.groups()))
        if "muyu outside: window=" in line or "memory outside the span:" in line:
            print(line.strip())
        if run := RUN.search(line):
            reason, lo, hi = run.groups()
            lo, hi = int(lo, 16), int(hi, 16)
            if reason == "invalid" and lo == hi == 0:
                unused += 1
            elif reason == "run":
                counts = COUNTS.match(line, run.end())
                if not counts:
                    raise SystemExit("Incomplete adoption record")
                adopted, refused = map(int, counts.groups())
                if (adopted + refused) * PAGE != hi - lo:
                    raise SystemExit(f"Page count mismatch for {run[0]}")
                runs.append((lo, hi, adopted, refused))
                print(run[0] + counts[0])
            else:
                print(run[0])
            if reason == "aligned-span":
                span = lo, hi
            if reason == "candidate":
                candidates.append((lo, hi))
        if hit := PACE.search(line):
            pace = hit
        if hit := GAP.search(line):
            gap = hit
        if hit := TRACE.search(line):
            trace = hit
        if match := PERF.search(line):
            t = log_seconds(match[1])
            row = tuple(map(int, match.groups()[1:]))
            # Only include complete intervals inside the chosen scene.
            if t - row[0] / 1000 >= start and t <= end:
                samples.append(row)
                if pace:
                    pacing.append((*map(int, pace.groups()), row[0]))
                if gap:
                    gaps.append(tuple(map(int, gap.groups())))
                if timing := MAPPING.match(line, match.end()):
                    mappings.append(tuple(map(int, timing.groups())))
                # Trace may be joined to unrelated output with no timestamp.
                # Use the paired PERF interval for both records.
                if trace:
                    traces.append(tuple(map(int, trace.groups())))
            trace = None
            pace = None
            gap = None
    print(f"unused slots={unused} candidate runs={len(candidates)} "
          f"before span check={sum(hi-lo for lo, hi in candidates) / 2**20:.2f} MiB")
    if total and total[0] and not runs:
        raise SystemExit("Missing per-run adoption records")
    if runs:
        if not span or not 0 < span[1] - span[0] <= 4 * 2**30:
            raise SystemExit("Missing or invalid adoption span")
        last = span[0]
        for lo, hi, _, _ in sorted(runs):
            if lo % PAGE or hi % PAGE or not last <= lo < hi <= span[1]:
                raise SystemExit("Unaligned, overlapping or out-of-span adoption range")
            last = hi
        if [(lo, hi) for lo, hi, _, _ in runs] != candidates:
            raise SystemExit("Adoption ranges differ from candidates")
        if (sum(r[2] for r in runs), sum(r[3] for r in runs)) != total:
            raise SystemExit("Per-run page counts differ from adoption summary")
    if total is not None:
        print(f"adopted={total[0]*PAGE/2**20:.2f} MiB refused={total[1]*PAGE/2**20:.2f} MiB")
        if bootstrap is not None:
            print(f"bootstrap + adopted={(bootstrap+total[0])*PAGE/2**30:.4f} GiB")
    if not samples:
        raise SystemExit("No complete copy intervals in the requested range")
    ms, frames, avg, peak, sizes, lost, free, compressed = zip(*samples)
    seconds = sum(ms) / 1000
    count = sum(frames)
    mean = sum(n * us for n, us in zip(frames, avg)) / count if count else 0
    print(f"intervals={len(samples)} measured={seconds:.3f}s copies={count} missed={sum(lost)} "
          f"copies/s={count/seconds:.2f} mean={mean/1000:.3f}ms max={max(peak)/1000:.3f}ms "
          f"volume={sum(sizes)/2**20:.1f} MiB")
    print(f"free={min(free)/64:.1f}..{max(free)/64:.1f} MiB "
          f"compressed logical pages={min(compressed)}..{max(compressed)}")
    if mappings:
        n, mapped, flushed, released = map(sum, zip(*mappings))
        if n:
            print(f"mapping intervals={len(mappings)}/{len(samples)} frames={n} "
                  f"map={mapped/1000/n:.3f}ms flush={flushed/1000/n:.3f}ms release={released/1000/n:.3f}ms")
    if traces:
        summarize_trace(traces, len(samples))
    if pacing:
        summarize_pace(pacing, len(samples))
    if gaps:
        valid, single, pre, job, post, ticks = map(sum, zip(*gaps))
        print(f"gap intervals={len(gaps)}/{len(samples)} valid-last-job={valid} single-retirement={single}")
        if single:
            print(f"single-retirement gap={(pre+job+post)/1000/single:.3f}ms "
                  f"pre-submit={pre/1000/single:.3f}ms submit-to-retire={job/1000/single:.3f}ms "
                  f"post-retire={post/1000/single:.3f}ms CP={ticks/19200/single:.3f}ms")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--start", type=float, default=0)
    parser.add_argument("--end", type=float, default=float("inf"))
    args = parser.parse_args()
    with args.log.open(errors="replace") as stream:
        summarize(stream, args.start, args.end)
