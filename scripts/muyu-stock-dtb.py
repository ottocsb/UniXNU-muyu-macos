"""Reconstruct the ADB-observed DTB 3 + DTBO 0 for muyu OS4.0.4.0.XOYCNXM."""
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def read_image(path, digest):
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f"unexpected stock image {path.name}")
    return data


def extract(folder, output):
    vendor = read_image(folder / "vendor_boot.img", "cc2998844cfa6b9e6ca812333469ce27f90c98eb81934ad2e4072a93d3291f17")
    dtbo = read_image(folder / "dtbo.img", "efab786fa6de6f4b7d72ebb7f5541e3c21627b09faf6a76119143fd6002d4fef")
    page, = struct.unpack_from("<I", vendor, 12)
    ramdisk, = struct.unpack_from("<I", vendor, 24)
    header, size = struct.unpack_from("<II", vendor, 2096)
    offset = sum((n + page - 1) // page * page for n in (header, ramdisk))
    end = offset + size
    trees = []
    while offset < end:
        magic, length = struct.unpack_from(">II", vendor, offset)
        if magic != 0xd00dfeed or length < 40 or offset + length > end:
            raise ValueError("invalid vendor DTB")
        trees.append(vendor[offset:offset + length])
        offset += length
    count, table = struct.unpack_from(">II", dtbo, 16)
    if len(trees) != 4 or count != 1:
        raise ValueError("unexpected DTB/DTBO count")
    length, offset = struct.unpack_from(">II", dtbo, table)
    with tempfile.TemporaryDirectory() as temp:
        base, overlay, result = (Path(temp) / s for s in ("base", "overlay", "result"))
        base.write_bytes(trees[3])
        overlay.write_bytes(dtbo[offset:offset + length])
        subprocess.run(["fdtoverlay", "-i", base, "-o", result, overlay], check=True)
        with output.open("xb") as stream:
            stream.write(result.read_bytes())


if __name__ == "__main__":
    extract(Path(sys.argv[1]), Path(sys.argv[2]))
