"""Inspect the offline P01 or P02 image. No device access. A GUID check cannot audit opaque DXE code."""
import hashlib
from pathlib import Path
import runpy
import struct
import sys
import zlib

fv = runpy.run_path(str(Path(__file__).with_name("verify-firmware-fd.py")))
blocked = {
    "UFSDxe": "0d35cd8e-97ea-4f9a-96af-0f0d89f76567",
    "SdccDxe": "f10f76db-42c1-533f-34a8-69be24653110",
    "UsbMsdDxe": "5af77f10-90df-4e7e-8325-a17ec09d5443",
    "UsbMassStorageDxe": "9fb4b4a7-42c0-4bcd-8540-9bcc6711f83e",
    "MassStorage": "fb14ecd8-9432-48b8-a692-ae4bc19d568b",
    "DiskIoDxe": "6b38f7b4-ad98-40e9-9093-aca2b5a253c4",
    "PartitionDxe": "1fa1f39e-feff-4aae-bd7b-38a070a3b609",
    "Fat": "961578fe-b6b7-44c3-af35-6bc705cd2b1f",
}
for name in ("UniXNU", "UniXNUDxe", "UniXNURamDiskDxe", "DarwinBoot"):
    blocked[name] = str(fv["REQUIRED_MODULES"][name])


def check(image):
    if image[:8] != b"ANDROID!" or struct.unpack_from("<I", image, 40)[0] != 4:
        raise ValueError("expected Android boot v4")
    size, ramdisk, _, header = struct.unpack_from("<4I", image, 8)
    if ramdisk or header != 1584 or any(image[44:1580]) or any(image[4096 + size:]):
        raise ValueError("unexpected header, cmdline, ramdisk or tail")
    gz = zlib.decompressobj(31)
    body = gz.decompress(image[4096:4096 + size], 112 + fv["FD_SIZE"] + 1)
    if not gz.eof or len(body) != 112 + fv["FD_SIZE"] or body[56:60] != b"ARMd":
        raise ValueError("unexpected shim or FD size")
    if hashlib.sha256(gz.unused_data).hexdigest() != "5f7bd525d0026a9fae5f9073a4900ba741f67d74a58f480849c58a658575078c":
        raise ValueError("expected OS4.0.4.0.XOYCNXM DTB 3 + DTBO 0")
    fd = body[112:]
    outer = fv["parse_fv"](fd, 0, "outer")
    expanded = fv["decompress_fvmain"](fd, outer)
    inner = fv["parse_fv"](expanded, 8, "FVMAIN")
    fv["verify_sec_entry_argument"](fd, expanded)
    guids = {item["guid"].lower() for volume in (outer, inner) for item in volume["files"]}
    digest = hashlib.sha256(image).hexdigest()
    builds = {
        "8592589968f447ca3403442d314cfa4212bf792c0e8d8903373deb6d34437b39": "P01",
        "21d60f01d3f649e1aedc1c0b1b2125ac687034fc570de1cb656333dd7deef3b4": "P02",
    }
    probe = builds.get(digest)
    if probe is None:
        raise ValueError("unreviewed image digest")
    excluded = blocked.copy()
    if probe == "P02":
        loader = excluded.pop("DarwinBoot")
        if sum(item["guid"] == loader for item in inner["files"]) != 1:
            raise ValueError("expected one DarwinBoot DXE")
        for marker in ("DarwinBoot rev", "Largest descriptor", "FB %lx"):
            if marker.encode("utf-16le") not in expanded:
                raise ValueError(f"missing {marker}")
    for name, guid in excluded.items():
        if guid in guids:
            raise ValueError(f"unexpected firmware module {name}")
    if f"MUYU UEFI {probe}  BDS AfterConsole".encode("utf-16le") not in expanded:
        raise ValueError(f"missing {probe} console marker")
    print(f"{probe} FVMAIN files={len(inner['files'])}, excluded GUIDs={len(excluded)}")
    print("FD SHA256", hashlib.sha256(fd).hexdigest())
    print("boot SHA256", hashlib.sha256(image).hexdigest())


if __name__ == "__main__":
    check(Path(sys.argv[1]).read_bytes())
