"""Run in WSL from the device checkout after defconfig."""
import json
import tempfile
from pathlib import Path
import subprocess
import sys
import tomllib

framework = Path(__file__).resolve().parents[2] / "UniXNU"
profile = "macos-27.3-26C5035r"
spec = tomllib.loads((framework / "profiles/os" / profile / "profile.toml").read_text())
status = json.loads(subprocess.check_output([
    sys.executable, framework / "unixnu", "status", "-D", Path(__file__).resolve().parents[1],
    "--os", profile, "--json"
]))
board = status["board"]
assert status["configured"] and status["configuration"] == "muyu-macos_defconfig"
assert board["board"]["name"] == "muyu" and board["board"]["soc"] == "SM8635"
assert board["os"]["target"] == "macosx"
assert board["arch"]["name"] == spec["os"]["arch"] == "arm64e"
assert board["os"]["xnu_revision"] == spec["os"]["xnu_revision"]
assert not board["kernel"]["archives"]
assert not board.get("bootimg", {}).get("dtb_node")
sys.path.insert(0, str(framework / "scripts"))
from unixnu.config import parse_config
from unixnu.devicetree import generate

config = parse_config(Path(status["config_path"]).read_text())
assert board["arch"]["page_size"] == 4096 and not config.get("XNU_ARM64_16K_PAGES")
assert config.get("XNU_KERNEL_CHAINED_FIXUPS") and not config.get("XNU_NATIVE_ARCH_TIMER")
for key in ("XNU_BUILD_ARCHIVES", "XNU_NATIVE_UFS", "XNU_NATIVE_ADRENO"):
    assert not config.get(key), key
for section in ("root", "userdata"):
    assert board[section] == spec[section], section
assert board["kernel"]["prelink"]["kernelcache_sha256"] == spec["kernel"]["prelink"]["kernelcache_sha256"]
payload = board["payload"]
assert payload["adt"]["root_match_volume_uuid"] == spec["root"]["os_volume_uuid"]
assert not payload["adt"]["ipad_identity"] and not payload["adt"]["persistent_data"]
assert not {"text_fixups", "trust_cache_sha256"}.intersection(payload)
assert "boot-manifest-hash" not in board["adt"]["chosen"].get("bytes", {})
with tempfile.TemporaryDirectory() as temp:
    dtb = Path(temp) / "hardware.dtb"
    source = board["device_tree"]["source"].removeprefix("device:")
    subprocess.run(["dtc", "-I", "dts", "-O", "dtb", "-o", dtb,
                    Path(__file__).resolve().parents[1] / source], check=True)
    # Test identity only. Never publish the synthetic ADT as a boot input.
    adt = generate(dtb, board, unique_chip_id="0000000000000001")
    assert spec["ipsw"]["product"].encode() + b"\0" in adt
    assert b"iPad" not in adt
print("muyu macOS profile OK", len(status["patch_order"]), "patch entries")

# Check patches against a temporary index, leaving the cached XNU tree untouched.
if "--patches" in sys.argv:
    import os

    xnu = Path(status["output"]) / "tree/refer/xnu"
    assert subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=xnu,
                                   text=True).strip() == spec["os"]["xnu_revision"]
    with tempfile.TemporaryDirectory() as temp:
        env = dict(os.environ, GIT_INDEX_FILE=str(Path(temp) / "index"))
        subprocess.run(["git", "read-tree", spec["os"]["xnu_revision"]], cwd=xnu, env=env, check=True)
        for patch in status["patch_order"]:
            data = Path(patch).read_bytes()
            assert b"\r\n" not in data, patch
            subprocess.run(["git", "apply", "--cached", "--whitespace=nowarn"],
                           cwd=xnu, env=env, input=data, check=True)
    print("XNU patch sequence OK (LF)")
