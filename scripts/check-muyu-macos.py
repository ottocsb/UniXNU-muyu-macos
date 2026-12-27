"""Run in WSL from the device checkout after defconfig."""
import json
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
for section in ("root", "userdata"):
    assert board[section] == spec[section], section
assert board["kernel"]["prelink"]["kernelcache_sha256"] == spec["kernel"]["prelink"]["kernelcache_sha256"]
payload = board["payload"]
assert payload["adt"]["root_match_volume_uuid"] == spec["root"]["os_volume_uuid"]
assert not payload["adt"]["ipad_identity"] and not payload["adt"]["persistent_data"]
assert not {"text_fixups", "trust_cache_sha256"}.intersection(payload)
assert "boot-manifest-hash" not in board["adt"]["chosen"].get("bytes", {})
print("muyu macOS profile OK", len(status["patch_order"]), "patch entries")

# Check patches against a temporary index, leaving the cached XNU tree untouched.
if "--patches" in sys.argv:
    import os
    import tempfile

    xnu = next((framework / "out/feeds").glob("xnu-*"))
    with tempfile.TemporaryDirectory() as temp:
        env = dict(os.environ, GIT_INDEX_FILE=str(Path(temp) / "index"))
        subprocess.run(["git", "read-tree", spec["os"]["xnu_revision"]], cwd=xnu, env=env, check=True)
        for patch in status["patch_order"]:
            data = Path(patch).read_bytes().replace(b"\r\n", b"\n")
            subprocess.run(["git", "apply", "--cached", "--whitespace=nowarn"],
                           cwd=xnu, env=env, input=data, check=True)
    print("XNU patch sequence OK (LF normalized)")
