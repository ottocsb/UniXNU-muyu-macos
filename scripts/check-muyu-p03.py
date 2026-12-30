"""Inspect a reviewed Android v0 image (UEFI + XNU ramdisk). No device access."""
import argparse
import hashlib
from pathlib import Path
import runpy
import struct
import tempfile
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
    "09d6f2dbf563cf84d28478ff3509dc50897367309d48ba8a6e30a161d8f7483b": "P15",
    "1a3faf6ca5a3ede42a1458cd8498ff40a7dfddcbd5d7d99e7f34d03afb64bbf5": "P16",
    "72b9230436a6d5bd012668a0ec7b0431865a4fd4925f19d83493f7ceeddf5bde": "P17",
    "3714d7de28bf5f2c477f71b6f65f843246bf57505b48d01680bdc11ab540f05a": "P18",
    "9344ed51145baf8551e3d4acf29be82f50f9cf708f19d38276410410374f4f6e": "P19",
    "531c56dc1f0683400979d45f59aac46ccb0fc1477d9eab286e2646964baa51dc": "P20",
    "3cf0f23ae7142165cf14b63e604ee656dbf45efc84a4842033a57de3230a62b6": "P21",
    "b6096cd0f13ec059131685c36dffa940850c2f3ae4b47c61c01226dd3120605f": "P22",
    "2a295a8fb59f0e39790d6dbccaa637913e129d398698a69e0633a5adb685281a": "P23",
    "0426600d7709cac55bb540d01fcd347e84a5679c132f41b6fc4310545731faa1": "P24",
    "261e085fa7f5be7293ff10023ea00f6d8684f15b1aaa2adf7a3c47a313f5987c": "P25",
    "7b56f71dd72ff942aca25baf51d781a8dcc52869862d59857921dc372e6afdf6": "P26",
    "d2c949d49860371d35b0e619da362064a7f7eea1cda566ccb7116b63f080711c": "P27",
    "859c040a0d6143a6762e40617886c33e1e7cc138be7fe13f8eede982d043c339": "P28",
    "2b5cfaa8f5058c64232d0f8ec4a9034487656624942871089afbe48e44642ffe": "P29",
    "5f8b616abc22aaf9da2be2a1035a9cf1d98ac67fe0f79d5289cfbd0f68608aca": "P30",
    "662e8fa145cf3c1442035aba785267858363154637483141163df2ce3be22925": "P31",
    "029f14a75cbf8cb5a7bbd4abf0dffecbf3f8653bc5a1cc6170fd1d1ca1a2f272": "P32",
    "df024e19c18f6d672ccb9656c00e0f0d5da40ff35f72f925618eb84ad510b920": "P33",
    "67b91c5faa5e857d1a213f9ec98ea72f5d80e5d67ea1df0fa0918e662fcf88f4": "P34",
    "f367b9e9b452e50ee3fff9fdaf4ba129b303f433c27913d5ba75dbecc04cf906": "P35",
    "f13ccbd44a57294172b07072e6d406c1d30471b2c50f2746bf697cadc3ed0974": "P36",
    "1e2502a5f01eebd38f04c03ed0a62eb359914abf37e47919746e34bd4ff76b91": "P37",
    "013ab65920a0bcd115337b412149a472177892cb8aeee577bb0369d7e4174a26": "P38",
    "0380684f35547641e8b298aa818bfd8fa84b476bce540f168deacca86094e62a": "P39",
    "398b3ab92ac26024dea0745510e3df68394bdcd7d95e4fabe55da06f505968c8": "P40",
    "48f024318aab11a8f7871020f4d41cf03a9234fba6eafa4caf8d4639f4f75f6c": "P41",
    "ac0eda468bc82a0e44cb4ec8fc003ee56c052927e50e58d782ab35c076cd09fe": "P42",
    "4570140aba0c58f106a6bc63180230c06228ba8c291f755e30c258fd7038d29d": "P43",
    "25760dc630b52f4b6f1af48f05b80c27f844497573d02ff25f131b3c79107ea0": "P44",
    "420fa7e306f6b5b64c33d4d1707ad1d77ed388e751a6cc01963b579a4ae2c0a9": "P45",
    "8802a6cec9d2ad4cd3a6364b9306d2cd411b5b8d4e2ff2c67244ace466fccccb": "P46",
    "da553b9d05323f81fb18e6da49e31f9dfbdebbb37211a425d863593f45f8661b": "P47",
}
STOCK_DTB3 = "754785b2757a57674cf939609b693a23097d3a66adad102c7027321b429e9610"


def pages(size):
    return (size + 4095) // 4096 * 4096


def verify_payload(packed, expected, framework):
    """Distinguish builds with identical boot arguments but different boot shims."""
    decode = runpy.run_path(str(framework / "scripts/unixnu/ramdisk.py"))["decode"]
    with tempfile.TemporaryDirectory() as work:
        source = Path(work) / "ramdisk"
        output = Path(work) / "payload.img"
        source.write_bytes(packed)
        decode(source, output)
        digest = hashlib.sha256()
        with output.open("rb") as stream:
            while block := stream.read(1 << 20):
                digest.update(block)
    if digest.hexdigest() != expected:
        raise ValueError("decoded payload SHA256 differs from the supplied manifest")
    print("payload SHA256", expected)


def check(image, payload_json, framework=None):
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
    if framework is not None:
        verify_payload(packed, payload_json["payload_sha256"], framework)
    print(f"{probe} FVMAIN files={len(inner['files'])} ramdisk={rd_size} decoded={size}")
    print("FD SHA256", hashlib.sha256(fd).hexdigest())
    print("boot SHA256", hashlib.sha256(image).hexdigest())


if __name__ == "__main__":
    import json
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("--framework", type=Path, help="UniXNU checkout for full payload verification (requires TianoCompress)")
    args = parser.parse_args()
    check(args.image.read_bytes(), json.loads(args.manifest.read_text()), args.framework)
