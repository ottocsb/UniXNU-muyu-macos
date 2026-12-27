#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Read the kernel log MuyuLog.c left at the end of unixnu, from a tablet in TWRP. Only reads the tablet."""
import argparse
import struct
import subprocess
import zlib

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
panic = read(WINDOW // 4096 - 8, 8)
if panic[0]:
    message, tail = (part.replace(b'\0', b'').decode(errors='replace') for part in (panic[:4096], panic[4096:]))
    print(f'PANIC\n{message}\n--- end of the message buffer ---\n{tail[-6000:]}')

# The pictures of the screen, oldest first: OUTPUT with .<seconds>.png.
SHOTS, SHOT_BLOCKS = 12, 419
base = WINDOW // 4096 - 8 - SHOTS * SHOT_BLOCKS
for slot in range(SHOTS):
    head, number, seconds, width, height = struct.unpack_from('<8s2Q2I', read(base + slot * SHOT_BLOCKS, 1))
    if head != b'MUYUSHO\0' or width * height * 4 > (SHOT_BLOCKS - 1) * 4096:
        continue
    raw = read(base + slot * SHOT_BLOCKS + 1, SHOT_BLOCKS - 1)[:width * height * 4]
    rgb = bytearray(width * height * 3)
    rgb[0::3], rgb[1::3], rgb[2::3] = raw[2::4], raw[1::4], raw[0::4]
    rows = b''.join(b'\0' + rgb[y * width * 3:(y + 1) * width * 3] for y in range(height))
    chunks = ((b'IHDR', struct.pack('>2I5B', width, height, 8, 2, 0, 0, 0)), (b'IDAT', zlib.compress(rows)), (b'IEND', b''))
    with open(f'{args.output}.{seconds:04}.png', 'wb') as out:
        out.write(b'\x89PNG\r\n\x1a\n' + b''.join(struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d)) for t, d in chunks))
    print(f'screen {number} at {seconds} s')
