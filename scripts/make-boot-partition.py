#!/usr/bin/env python3
"""A boot image as the content of the boot partition, for a permanent installation: make-boot-partition.py AVBTOOL IN.img OUT.img

muyu's vbmeta chains to boot, and the boot loader refuses a partition without an AVB footer even when it is unlocked. The unsigned
footer (algorithm NONE) is the form of the recovery image that this tablet already starts; `fastboot boot` does not need it."""
import shutil
import subprocess
import sys

SIZE = 96 << 20                   # boot_a and boot_b
ROLLBACK_INDEX = 1790812800       # as OS4.0.4.0.XOYCNXM's boot.img, so that neither image is older than the stored index

avbtool, source, output = sys.argv[1:]
shutil.copyfile(source, output)
subprocess.run([sys.executable, '-I', avbtool, 'add_hash_footer', '--image', output, '--partition_name', 'boot', '--partition_size', str(SIZE),
                '--algorithm', 'NONE', '--rollback_index', str(ROLLBACK_INDEX)], check=True)
image, whole = open(source, 'rb').read(), open(output, 'rb').read()
assert len(whole) == SIZE and whole.startswith(image) and whole[-64:-60] == b'AVBf'
