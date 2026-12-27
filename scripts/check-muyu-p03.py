"""Inspect an offline P03..P07 image (Android v0, UEFI + XNU ramdisk). No device access."""
import hashlib
from pathlib import Path
import runpy
import struct
import sys
import zlib

here = Path(__file__).parent
p01 = runpy.run_path(str(here / "check-muyu-p01.py"))
fv = p01["fv"]
# Needed to read the ramdisk volume. Flash and USB storage drivers stay forbidden.
allowed = {"DarwinBoot", "UniXNURamDiskDxe", "DiskIoDxe", "Fat"}
REVIEWED = {
    "0bb8b436da0f78c4f8f085175d1e8282eab0dbe4df12743e11fe72ee9ba2a971": "P03",
    "c2fcf9d0e80aa68c74958931d0ea9397ad69a960255b45e08ef76c7bfa17f19a": "P04",
    "6de6c012264defcfd3fa7e770c439bbf401c6371140c86ae11ee070be10ed62e": "P04",  # P05: P04 firmware, fixed kernel
    "8c558529d8244072e9147643dd0e454838f41dbf63ee560c86f7ccf19774c619": "P06",
    "acaf8d263eceb1bf22fd33047bf55f5d92b282f6a39580277876af9ee58a66e6": "P06",  # P06 with the full DRAM range in the device tree
    "f112d72166d5a465005bf25edc4fd27e6174d30a4d392a00297f93f78ddacf3a": "P06",  # P07 first try: refused by DarwinBoot, the firmware did not load the Data seed
    "0997c2740ab6c0e6e182a2054d0e1bc0478c2634695b399146ad72b901a20eb4": "P07",
    "005fbf39487e5ceab556268f9b87a7e6e2cb95431bf7aa03be1d977e9873e4eb": "P08",
    "918cb7b1c2bc2b244798b59efd82d48079777601a27531898499c846989eb5a6": "P09",
    "05ef48e1c6fda074d84c651560c09f8a436036dccd8223386338cb86a5216711": "P10",
    "2324aad5ec04fe845468aa16e79f9d56f69a909e2ab198f0e1d60383fb17571c": "P11",
    "44fafef1acd5cc23d66bd2bcca0a0ada1318c3bef74551081052bd901da62f7a": "P12",
    "8725307d0bbf0110c4c00a5967a705fa16be0c7c60ad5fc9cc907aaa95d57f2b": "P13",
    "e1fe7ea6e9087d836bf57479fcbe66bf14cae1d1af5fa4c8f4e9052b38b41503": "P14",
}
STOCK_DTB3 = "754785b2757a57674cf939609b693a23097d3a66adad102c7027321b429e9610"


def pages(size):
    return (size + 4095) // 4096 * 4096


def check(image, payload_json):
    probe = REVIEWED.get(hashlib.sha256(image).hexdigest())
    if probe is None:
        raise ValueError("unreviewed image digest")
    f = struct.unpack_from("<10I", image, 8)
    kernel_size, kernel_addr, rd_size, rd_addr, second, _, tags, page, version, _ = f
    if image[:8] != b"ANDROID!" or (version, page, second) != (0, 4096, 0):
        raise ValueError("expected Android boot v0")
    if (kernel_addr, rd_addr, tags) != (0x8000, 0x1000000, 0x1e00000):
        raise ValueError("unexpected load offsets")
    start = 4096 + pages(kernel_size)
    if len(image) != start + pages(rd_size):
        raise ValueError("unexpected image length")

    gz = zlib.decompressobj(31)
    body = gz.decompress(image[4096:4096 + kernel_size])
    if not gz.eof or len(body) != 112 + fv["FD_SIZE"] or body[56:60] != b"ARMd":
        raise ValueError("unexpected shim or FD")
    if hashlib.sha256(gz.unused_data).hexdigest() != STOCK_DTB3:
        raise ValueError("expected the unmodified stock vendor_boot DTB 3")
    fd = body[112:]
    outer = fv["parse_fv"](fd, 0, "outer")
    expanded = fv["decompress_fvmain"](fd, outer)
    inner = fv["parse_fv"](expanded, 8, "FVMAIN")
    fv["verify_sec_entry_argument"](fd, expanded)
    guids = [i["guid"].lower() for v in (outer, inner) for i in v["files"]]
    for name, guid in p01["blocked"].items():
        if guids.count(guid.lower()) != (1 if name in allowed else 0):
            raise ValueError(f"unexpected count of firmware module {name}")
    if f"MUYU UEFI {probe}".encode("utf-16le") not in expanded:
        raise ValueError(f"missing {probe} marker")
    # The kernel sealing step vets the payload's arguments, so the firmware must pass the same ones.
    if (payload_json["kernel_args"] + "\0").encode("utf-16le") not in expanded:
        raise ValueError("firmware and payload kernel arguments differ")
    if payload_json.get("data_ramdisk_sha256") and "scratch-data.img\0".encode("utf-16le") not in expanded:
        raise ValueError("the payload has a Data seed but the firmware does not load it")

    packed = image[start:start + rd_size]
    magic, size, chunk, count = struct.unpack_from("<8sQII", packed)
    if magic != b"UNXNFAT1" or chunk != 1 << 20 or size != count * chunk:
        raise ValueError("ramdisk is not a packed FAT volume")
    if size != payload_json["payload_bytes"]:
        raise ValueError("ramdisk size differs from the payload")
    print(f"{probe} FVMAIN files={len(inner['files'])} ramdisk={rd_size} decoded={size}")
    print("FD SHA256", hashlib.sha256(fd).hexdigest())
    print("boot SHA256", hashlib.sha256(image).hexdigest())


if __name__ == "__main__":
    import json
    check(Path(sys.argv[1]).read_bytes(), json.loads(Path(sys.argv[2]).read_text()))
