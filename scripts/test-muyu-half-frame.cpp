// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host execution of the reference AIR's arithmetic, not a Metal runtime test.
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <random>
#include <vector>
#include "NativeHalfCodes.h"
#include "../package/macos/MuyuHalfFrame.h"

using Grid = uint32_t __attribute__((vector_size(8)));
extern "C" void scanout_convert(const uint32_t *, uint32_t *, const uint32_t *, const uint32_t *, Grid);

static void compare(uint32_t width, uint32_t height, uint32_t pad, const uint16_t *thresholds) {
    alignas(16) const uint32_t args[] = {width, height, width * 2 + pad, width + pad};
    uint32_t codes[65536] = {};
    uint8_t table[32768] = {};
    for (unsigned i = 0; i < 65536; ++i) codes[i] = native_half::code(i, thresholds == native_half::kEncoded);
    for (unsigned bits = 0, code = 0; bits < 32768; ++bits) {
        while (code < 255 && bits >= thresholds[code]) ++code;
        table[bits] = bits > 0x7c00 ? 0 : code;
    }
    std::vector<uint64_t> src(args[2] / 2 * height);
    std::mt19937_64 rng(43);
    for (unsigned i = 0; i < src.size(); ++i)
        src[i] = i < 65536 ? (uint64_t(i) * 0x000100010001ULL) : rng();
    std::vector<uint32_t> cpu(args[3] * height + 8, 0xdeadbeef), air = cpu;
    MuyuHalfFrame frame = {reinterpret_cast<volatile uint8_t *>(cpu.data()),
        reinterpret_cast<const uint8_t *>(src.data()), args[3] * 4u, args[2] * 4u, width, height, table};
    for (uint32_t y = 0; y < height; y += 32)
        frame.rows(y, std::min(y + 32, height));
    for (uint32_t y = 0; y < (height + 7) / 8 * 8; ++y)
        for (uint32_t x = 0; x < (width + 15) / 16 * 16; ++x)
            scanout_convert(reinterpret_cast<const uint32_t *>(src.data()), air.data(), codes, args, Grid{x,y});
    assert(cpu == air);
}
int main() {
    for (uint32_t length : {0u, 1u, 524287u, 524288u, 524289u, 3200u * 2136 * 8, 0xffffffffu}) {
        MuyuCacheBands cache{length};
        uint64_t covered = 0;
        for (uint32_t i = 0; i < cache.count(); ++i) {
            assert(covered == uint64_t(i) * cache.bytes);
            assert(cache.size(i) && cache.size(i) <= cache.bytes);
            covered += cache.size(i);
        }
        assert(covered == length);
    }
    for (auto thresholds : {native_half::kEncoded, native_half::kLinear}) {
        compare(3200, 2136, 0, thresholds);
        compare(3199, 67, 6, thresholds);
        compare(1, 1, 2, thresholds);
    }
    puts("PASS: 7 cache ranges, 6 host AIR/CPU comparisons, 3200x2136, both encodings, padding and edge groups");
}
