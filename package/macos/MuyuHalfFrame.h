// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "MuyuHalfRow.h"

// The display driver checks mapping sizes before handing a frame to the pool.
struct MuyuHalfFrame {
    volatile uint8_t *dst;
    const uint8_t *src;
    uint64_t dstStride, srcStride;
    uint32_t width, height;
    const uint8_t *table;

    void rows(uint32_t begin, uint32_t end) const {
        for (uint32_t y = begin; y < end; ++y)
            muyuHalfRow(reinterpret_cast<volatile uint32_t *>(dst + dstStride * y),
                        reinterpret_cast<const uint64_t *>(src + srcStride * y), width, table);
    }
};

extern "C" void muyu_convert_half_frame(const MuyuHalfFrame *frame);
extern "C" void muyu_mapping_us(uint64_t map, uint64_t flush, uint64_t release);

// Each cache band starts at a 512 KiB boundary relative to the mapping.
// Keep a partial final band and cover the full mapping, including row padding.
struct MuyuCacheBands {
    static constexpr uint32_t bytes = 512u * 1024u;
    uint32_t length;
    uint32_t count() const { return length / bytes + (length % bytes != 0); }
    uint32_t size(uint32_t index) const {
        const uint32_t left = length - index * bytes;
        return left < bytes ? left : bytes;
    }
};
extern "C" void muyu_flush_frame(uint64_t address, unsigned length);
