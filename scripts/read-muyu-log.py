#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Read the kernel log MuyuLog.c left at the end of unixnu, from a tablet in TWRP. Only reads the tablet."""
import argparse
import struct
import subprocess

DEVICE = '/dev/block/by-name/unixnu'
WINDOW = 32 << 20

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('adb')
parser.add_argument('output')
args = parser.parse_args()


def shell(command):
    return subprocess.run([args.adb, 'exec-out', command], stdin=subprocess.DEVNULL, capture_output=True, check=True, timeout=120).stdout


def read(block, count):
    data = shell(f'dd if={DEVICE} bs=4096 skip={first + block} count={count} 2>/dev/null')
    if len(data) != count * 4096:
        raise SystemExit(f'Read {len(data)} of {count * 4096} bytes')
    return data


first = (int(shell(f'blockdev --getsize64 {DEVICE}')) - WINDOW) // 4096
magic, size, seconds = struct.unpack_from('<8s2Q', read(0, 1))
if magic != b'MUYULOG\0' or size > WINDOW - 4096:
    raise SystemExit('No log at the end of unixnu')
text = read(1, (size + 4095) // 4096)[:size]
with open(args.output, 'wb') as out:
    out.write(text)
print(f'{size} bytes, last written {seconds} s after boot')
