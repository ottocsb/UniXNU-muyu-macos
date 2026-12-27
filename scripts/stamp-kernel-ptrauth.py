"""Mark a linked arm64e kernel as kernel pointer-authentication ABI, as Apple clang does.

Upstream clang always writes the userspace subtype 0x80000002. DarwinBoot requires the kernel
member to carry the subtype of its collection (0xc0000002). The mark is only true for code built
with -fptrauth-function-pointer-type-discrimination, so check the indirect calls first.
"""
import array
import struct
import sys


def main(path):
    with open(path, "r+b") as stream:
        data = stream.read()
        magic, cpu, subtype, kind, count = struct.unpack_from("<5I", data)
        if (magic, cpu, kind) != (0xfeedfacf, 0x100000c, 2) or subtype not in (0x80000002, 0xc0000002):
            raise SystemExit("expected an arm64e MH_EXECUTE kernel")
        offset, plain, typed = 32, 0, 0
        for _ in range(count):
            command, length = struct.unpack_from("<II", data, offset)
            if command == 0x19 and data[offset + 8:offset + 24].rstrip(b"\0") == b"__TEXT_EXEC":
                start, size = struct.unpack_from("<QQ", data, offset + 40)
                words = array.array("I", data[start:start + size // 4 * 4])
                plain = sum(w & 0xfffffc1f == 0xd63f081f for w in words)   # blraaz
                typed = sum(w & 0xfffffc00 == 0xd73f0800 for w in words)   # blraa
            offset += length
        print(f"indirect calls: {typed} blraa, {plain} blraaz")
        if not typed or plain * 100 > typed:
            raise SystemExit("kernel lacks function pointer type discrimination; not marked")
        stream.seek(8)
        stream.write(struct.pack("<I", 0xc0000002))
        print("cpusubtype 0xc0000002")


if __name__ == "__main__":
    main(sys.argv[1])
