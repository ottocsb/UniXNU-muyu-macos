#!/usr/bin/env python3
"""Exercise the phase-2 shim in a temporary Data directory on a Mac."""
from pathlib import Path
import os
import plistlib
import subprocess
import tempfile

if os.getuid() < 501:
    raise SystemExit("Run as an ordinary macOS user")
source = Path(__file__).with_name("muyu-apfs-boot-util.c").resolve()
with tempfile.TemporaryDirectory() as work:
    root = Path(work).resolve()
    login = root / "Library/Preferences/com.apple.loginwindow.plist"
    prefs = root / "Users/test/Library/Preferences/com.apple.universalaccess.plist"
    login.parent.mkdir(parents=True)
    (login.parent / "com.apple.PowerManagement.plist").write_bytes(plistlib.dumps({}))
    prefs.parent.mkdir(parents=True)
    shim = root / "shim"
    subprocess.run(["xcrun", "clang", "-Wall", "-Wextra", "-Werror", f'-DDATA="{root}"',
                    source, "-framework", "CoreFoundation", "-o", shim], check=True)

    def boot(locked, phase="2", user="test"):
        data = plistlib.dumps(dict(autoLoginUser=user, autoLoginUserScreenLocked=locked))
        login.write_bytes(data)
        subprocess.run([shim, phase], check=True)
        assert login.read_bytes() == data

    language = prefs.with_name(".GlobalPreferences.plist")
    receipt = prefs.with_name(".muyu-zh-Hans-v1")
    previous = dict(AppleLanguages=["en-US", "zh-Hans-CN", "fr-FR"], AppleLocale="en_US", other=7)
    language.write_bytes(plistlib.dumps(previous))
    boot(False, "1")
    boot(False, user="../test")
    assert not receipt.exists() and plistlib.loads(language.read_bytes()) == previous
    boot(False)
    assert receipt.exists()
    assert plistlib.loads(language.read_bytes()) == dict(previous, AppleLanguages=["zh-Hans-CN", "en-US", "fr-FR"])
    language.write_bytes(plistlib.dumps(previous))
    boot(False)
    assert plistlib.loads(language.read_bytes()) == previous
    receipt.unlink()
    language.write_bytes(b"broken")
    boot(False)
    assert language.read_bytes() == b"broken" and not receipt.exists()
    language.unlink()
    boot(False)
    assert plistlib.loads(language.read_bytes()) == dict(AppleLanguages=["zh-Hans-CN"])
    prefs.unlink()

    original = dict(virtualKeyboardOnOff=False, AssistiveControlType=2, other=[42, {"keep": True}])
    raw = plistlib.dumps(original, fmt=plistlib.FMT_BINARY)
    prefs.write_bytes(raw)
    prefs.chmod(0o600)
    subprocess.run(["xattr", "-w", "org.unixnu.test", "unchanged", prefs], check=True)
    boot(False)
    boot(True, "1")
    boot(True, user="../test")
    assert prefs.read_bytes() == raw
    boot(True)
    assert plistlib.loads(prefs.read_bytes()) == dict(original, virtualKeyboardOnOff=True)
    assert subprocess.check_output(["xattr", "-p", "org.unixnu.test", prefs]).strip() == b"unchanged"
    assert prefs.stat().st_mode & 0o777 == 0o600
    inode = prefs.stat().st_ino
    boot(True)
    assert prefs.stat().st_ino == inode
    prefs.write_bytes(b"broken")
    boot(True)
    assert prefs.read_bytes() == b"broken"
    other = root / "other"
    other.write_bytes(raw)
    prefs.unlink()
    prefs.symlink_to(other)
    boot(True)
    assert prefs.is_symlink() and other.read_bytes() == raw
    prefs.unlink()
    boot(False)
    assert plistlib.loads(prefs.read_bytes()) == dict(virtualKeyboardOnOff=True, AssistiveControlType=2)
    print("PASS: first language, user override, locked repair, existing settings, no-op, malformed file, symlink, first boot")
