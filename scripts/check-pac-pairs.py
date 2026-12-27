"""Find code that signs a function pointer with one discriminator and calls it with another.

Only straight-line pairs are visible: mov+pacia, then mov+blraa within 24 instructions.
Usage: check-pac-pairs.py kernel.macho   (exit 1 when a mismatch is found)
"""
import bisect
import struct
import sys
from pathlib import Path

data = Path(sys.argv[1]).read_bytes()
texts, symbols = [], []


def commands(header):
    offset = header + 32
    for _ in range(struct.unpack_from("<I", data, header + 16)[0]):
        command, length = struct.unpack_from("<II", data, offset)
        yield command, offset
        offset += length


def image(header):
    for command, offset in commands(header):
        if command == 0x19:
            name, address, _, start, size = struct.unpack_from("<16s4Q", data, offset + 8)
            if name.rstrip(b"\0") == b"__TEXT_EXEC":
                texts.append((address, start, size))
        elif command == 0x2:
            table, count, strings, _ = struct.unpack_from("<4I", data, offset + 8)
            for i in range(count):
                index, kind, _, _, value = struct.unpack_from("<IBBHQ", data, table + 16 * i)
                if kind & 0xee == 0x0e:
                    end = data.index(b"\0", strings + index)
                    symbols.append((value, data[strings + index:end].decode()))


entries = [struct.unpack_from("<Q", data, o + 16)[0] for c, o in commands(0) if c == 0x80000035]
for header in entries or [0]:
    image(header)
symbols.sort()

pairs, bad = 0, {}
for address, start, size in texts:
    code = struct.unpack_from(f"<{size // 4}I", data, start)
    for i, call in enumerate(code):
        if call & 0xfffffc00 != 0xd73f0800:  # blraa xN, xM
            continue
        pointer, modifier, load = call >> 5 & 31, call & 31, code[i - 1]
        if load & 0xffe0001f != 0xd2800000 | modifier:  # mov xM, #disc
            continue
        for j in range(i - 2, max(i - 24, 0), -1):
            op = code[j]
            if op & 0xffe0ffff == 0xaa0003e0 | pointer:  # mov xN, xK
                pointer = op >> 16 & 31
            elif op & 0xfffffc1f == 0xdac10000 | pointer:  # pacia xN, xK
                sign = code[j - 1]
                if sign & 0xffe0001f == 0xd2800000 | (op >> 5 & 31):
                    pairs += 1
                    if (sign ^ load) >> 5 & 0xffff:
                        where = address + 4 * i
                        name = symbols[bisect.bisect_right(symbols, (where, "~")) - 1][1]
                        bad.setdefault(name, []).append(where)
                break
            elif op & 31 == pointer or op & 0x3a000000 == 0x28000000 and op >> 10 & 31 == pointer:
                break  # overwritten
            elif op & 0xfc000000 == 0x94000000 or op & 0xfffff800 == 0xd73f0800:
                break  # call
print(f"signed-then-called pairs={pairs} mismatched={sum(map(len, bad.values()))}")
for name, places in sorted(bad.items()):
    print(f"  {name}: {len(places)}, first {places[0]:#x}")
sys.exit(bool(bad))
