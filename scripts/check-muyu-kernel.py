"""Check a completed muyu macOS build, including stale deployment flags."""
import hashlib
import json
from pathlib import Path
import struct
import sys


def require(ok, message):
    if not ok:
        raise SystemExit(message)


work = Path(sys.argv[1])
objects = work / "tree/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837"
count = 0
for path in objects.rglob("*.json"):
    if not path.name.endswith((".o.json", ".cpo.json")):
        continue
    args = json.loads(path.read_text().strip().rstrip(","))["arguments"]
    targets = [arg for arg in args if arg.startswith("--target=")]
    require(targets and all(t in ("--target=arm64e-apple-ios27.0", "--target=arm64e-apple-ios27.0.0")
                            for t in targets), f"unexpected target in {path}: {targets}")
    count += 1
require(count, "no compile records")
record = json.loads((work / "kernel/kernel.json").read_text())
fileset = record["format"] == "MH_FILESET"
if fileset:
    require(record["page_size"] in (4096, 16384) and record["mapping_complete"], "incomplete mapping")
    require(not record["missing"] and not record["stubbed"], "unresolved closure")
    require(not record["allow_missing"], "unexpected allow-missing")
    require(record["inputs"]["kernelcache_sha256"] == "d1003b5143ffd88439b4d45b6017f587171cfe6855660bed05370a2ea5db9fe9",
            "unexpected kernelcache")
    print("closure", len(record["closure"]), "runtime_qualified", record["runtime_qualified"],
          "loadable", record["loadable"])
else:
    require(record["format"] == "MH_EXECUTE" and record["prelink_skipped"], "unexpected format")
data = (work / "kernel/kernel.macho").read_bytes()
magic, cpu, subtype, kind = struct.unpack_from("<4I", data)
require((magic, cpu, subtype & 255, kind) == (0xfeedfacf, 0x100000c, 2, 12 if fileset else 2),
        "unexpected Mach-O header")
digest = hashlib.sha256(data).hexdigest()
require(digest == record["candidate_sha256"] and len(data) == record["candidate_bytes"], "mismatched output")
print(count, "compile records,", record["format"], len(data), digest)
