// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <random>
#include <vector>
#include "../package/macos/MuyuHalfRow.h"

int main()
{
    std::mt19937_64 rng(41);
    uint8_t table[32768];
    for (auto &byte : table) byte = rng();
    for (uint32_t width : {0u, 1u, 2u, 3u, 4u, 5u, 7u, 8u, 9u, 3199u, 3200u, 65536u}) {
        std::vector<uint64_t> src(width);
        for (unsigned mode = 0; mode < 4; ++mode) {
            for (uint32_t i = 0; i < width; ++i) {
                uint64_t v = i;
                src[i] = mode == 0 ? rng() : mode == 1 ? v | (v << 16) | (v << 32)
                       : mode == 2 ? 0x3c007c007e008000ULL : (i / 8) * 0xabcd0123456789efULL;
            }
            for (unsigned offset : {1u, 2u}) {
                std::vector<uint32_t> got(width + 4, 0xdeadbeef), want = got;
                for (uint32_t x = 0; x < width; ++x) {
                    const uint64_t p = src[x];
                    const uint32_t r = p & 65535, g = (p >> 16) & 65535, b = (p >> 32) & 65535;
                    const uint32_t rv = r & 0x8000 ? 0 : table[r], gv = g & 0x8000 ? 0 : table[g], bv = b & 0x8000 ? 0 : table[b];
                    want[offset+x] = 0xff000000u | (rv << 16) | (gv << 8) | bv;
                }
                muyuHalfRow(got.data() + offset, src.data(), width, table);
                assert(got == want);
            }
        }
    }
    puts("PASS: 96 half-float rows, aligned and unaligned pairs, tails and guards");
}
