#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Exercise the applied macOS outside-memory selector with synthetic DT properties."""
import argparse
from pathlib import Path
import subprocess
import tempfile

STUBS = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/param.h>
typedef uint64_t pmap_paddr_t;
typedef int DTEntry;
#define ARM_VM_OUTSIDE_RANGES 64
#define PAGE_MASK 0x3fffULL
#define ARM_TT_TWIG_OFFMASK 0x1ffffffULL
#define kSuccess 0
static uint64_t gPhysBase = 0x8c1004000, gPhysSize = 6ULL << 30;
static uint64_t gDramBase = 0x80000000, gDramSize = 0xa80000000;
static struct { uint64_t base, end; } arm_vm_outside_table[64];
static unsigned arm_vm_outside_count, mode, auto_size;
static uint64_t arm_vm_outside_base, arm_vm_outside_end;
static uint64_t offers[64][2] = {
    {0x80000000, 0x1200000},
    {0x880000000, 0x2f900000},
    {0x8b0000000, 0x7f00000},
    {0x8b8100000, 0x1e00000},
    {0x8c0000000, 0x1004000},
    {0xa41004000, 0xbeffc000},
};
static uint64_t kept[2];
static void PE_parse_boot_argn(const char *key, uint32_t *dst, unsigned length) {
    assert(length == sizeof(*dst));
    if (!strcmp(key, "muyu-high-ram")) *dst = mode;
    if (!strcmp(key, "window-auto")) *dst = auto_size;
}
#define SecureDTLookupEntry(parent, name, entry) (*(entry) = 0)
static int SecureDTGetProperty(int node, const char *key, const void **dest, unsigned *size) {
    if (strstr(key, "-kept")) {
        *dest = kept;
        *size = sizeof(kept);
    } else {
        *dest = offers;
        *size = sizeof(offers);
    }
    return kSuccess;
}
"""

TEST = r"""
static void check(const char *result, unsigned count) {
    arm_vm_outside_count = muyu_events = 0;
    arm_vm_outside_base = arm_vm_outside_end = 0;
    arm_vm_outside_init();
    assert(!strcmp(result, muyu_result) && arm_vm_outside_count == count);
    for (unsigned i = 0; i < count; i++) {
        assert(arm_vm_outside_table[i].base >= arm_vm_outside_base);
        assert(arm_vm_outside_table[i].end <= arm_vm_outside_end);
    }
}
int main(void) {
    check("span-over-4GiB", 0);
    mode = 1;
    check("accepted", 3);
    assert(arm_vm_outside_base == 0x880000000 && arm_vm_outside_end == 0x8ba000000);
    for (unsigned i = 0; i < 3; i++) {
        assert(arm_vm_outside_table[i].base == offers[i+1][0]);
        assert(arm_vm_outside_table[i].end == offers[i+1][0] + offers[i+1][1]);
    }
    kept[0] = 0x880004000;
    kept[1] = 0x4000;
    check("accepted", 4);
    assert(arm_vm_outside_table[0].end == kept[0]);
    assert(arm_vm_outside_table[1].base == kept[0] + kept[1]);

    /* P39 retains the original three runs and clips the fourth before
     * alignment. Unoffered pages and the final partial twig stay out. */
    memset(kept, 0, sizeof(kept));
    mode = 2;
    check("unexpected-window", 0);
    gPhysBase = 0x96d004000;
    offers[4][1] = gPhysBase - offers[4][0];
    offers[5][0] = gPhysBase + gPhysSize;
    offers[5][1] = 0xb00000000 - offers[5][0];
    auto_size = 1;
    check("unexpected-window", 0);
    auto_size = 0;
    gPhysSize += 0x200000;
    check("unexpected-window", 0);
    gPhysSize = 6ULL << 30;
    check("accepted", 4);
    assert(arm_vm_outside_end == 0x96c000000);
    assert(arm_vm_outside_table[3].base == 0x8c0000000);
    assert(arm_vm_outside_table[3].end == 0x96c000000);
    offers[4][1] = 0x8000000;
    check("accepted", 4);
    assert(arm_vm_outside_table[3].end == 0x8c8000000);
    kept[0] = 0x8c0010000;
    kept[1] = 0x4000;
    check("accepted", 5);
    assert(arm_vm_outside_table[3].end == kept[0]);
    assert(arm_vm_outside_table[4].base == kept[0] + kept[1]);
    offers[4][0] -= 0x4000;
    check("accepted", 3); /* crosses the gap below the fourth run */
    mode = 1;
    gPhysBase = 0x8c1004000;
    memset(offers, 0, sizeof(offers));
    memset(kept, 0, sizeof(kept));
    check("no-candidates", 0);
    offers[0][0] = 0x8af800000;
    offers[0][1] = 0x1000000;
    check("no-candidates", 0); /* crosses a hole */
    offers[0][0] = 0x880000001;
    offers[0][1] = 0x10000;
    check("accepted", 1);
    assert(arm_vm_outside_table[0].base == 0x880004000);
    assert(arm_vm_outside_table[0].end == 0x880010000);
    gPhysBase = 0x880020000;
    check("no-candidates", 0); /* would share a twig with the window */
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("xnu", type=Path, help="patched xnu-work directory")
    args = parser.parse_args()
    source = (args.xnu / "osfmk/arm64/arm_vm_init.c").read_text()
    start = source.index("static bool\narm_vm_outside_pair(")
    end = source.index("/* The runs of memory outside the span, in the order", start)
    with tempfile.TemporaryDirectory() as d:
        binary = Path(d) / "selector"
        subprocess.run(["cc", "-std=c11", "-Wno-format", "-x", "c", "-", "-o", binary],
                       input=STUBS + source[start:end] + TEST, text=True, check=True)
        subprocess.run([binary], check=True)
    print("PASS: outside-memory selection, reservations, holes and alignment")


if __name__ == "__main__":
    main()
