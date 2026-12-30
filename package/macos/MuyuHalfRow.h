// SPDX-License-Identifier: BSD-2-Clause-Patent
// RGBA16F to opaque BGRA8. The caller validates both row lengths and supplies
// GopFramebuffer's lookup table, including its infinity and NaN handling.
static inline uint32_t muyuHalfPixel(uint64_t p, const uint8_t *table)
{
    const uint16_t r = p, g = p >> 16, b = p >> 32;
    return 0xff000000u | (r < 32768 ? uint32_t(table[r]) << 16 : 0u)
                       | (g < 32768 ? uint32_t(table[g]) << 8 : 0u)
                       | (b < 32768 ? uint32_t(table[b]) : 0u);
}

static inline void muyuHalfRow(volatile uint32_t *out, const uint64_t *in,
                               uint32_t width, const uint8_t *table)
{
    // ARM64 little-endian. Keep naturally aligned accesses to device memory.
    if (width && (reinterpret_cast<uintptr_t>(out) & 7)) {
        *out++ = muyuHalfPixel(*in++, table);
        --width;
    }
    typedef uint64_t Pair __attribute__((may_alias));
    volatile Pair *pairs = reinterpret_cast<volatile Pair *>(out);
    while (width >= 4) {
        const uint64_t a = in[0], b = in[1], c = in[2], d = in[3];
        const uint64_t first = muyuHalfPixel(a, table);
        if (((a ^ b) | (a ^ c) | (a ^ d)) == 0) {
            const uint64_t both = first | (first << 32);
            pairs[0] = both;
            pairs[1] = both;
        } else {
            pairs[0] = first | (uint64_t(muyuHalfPixel(b, table)) << 32);
            pairs[1] = muyuHalfPixel(c, table) | (uint64_t(muyuHalfPixel(d, table)) << 32);
        }
        in += 4;
        pairs += 2;
        width -= 4;
    }
    out = reinterpret_cast<volatile uint32_t *>(pairs);
    for (uint32_t x = 0; x < width; ++x)
        out[x] = muyuHalfPixel(in[x], table);
}
