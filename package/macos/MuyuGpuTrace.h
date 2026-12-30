// SPDX-License-Identifier: BSD-2-Clause-Patent
// One reader on the log thread. No pointers, process IDs or surface contents
// from the native trace ring go into the diagnostic text.
#include "NativeGpuTrace.h"

struct MuyuGpuStats {
    unsigned submitted, retired, stamped, frames, waits, unmatched, recoveries;
    uint64_t ticks, maxTicks, beforeUs, transferUs, waitUs;
};

struct MuyuGpuTrace {
    struct Frame { uint64_t id, validated, transfer, pending, waited; };
    Frame slots[64];

    void observe(const NativeGpuTraceRecord &r, MuyuGpuStats &s) {
        const auto *v = r.value;
        if (r.event == GpuTraceSubmit) ++s.submitted;
        if (r.event == GpuTraceRecovery) ++s.recoveries;
        if (r.event == GpuTraceRetire) {
            ++s.retired;
            // Same CP stamp validity rules as NativeAdrenoSubmit::noteJobTime.
            if (v[6] == 31 && v[5] > v[4] && v[5] - v[4] < 19200000ULL * 60) {
                const uint64_t ticks = v[5] - v[4];
                ++s.stamped;
                s.ticks += ticks;
                if (ticks > s.maxTicks) s.maxTicks = ticks;
            }
        }
        if (r.event != GpuTraceDisplay) return;
        Frame &f = slots[v[0] % 64];
        if (v[1] == 1 && v[0]) {
            f = {v[0], r.us, 0, 0, 0};
            return;
        }
        if (!v[0] || f.id != v[0] || r.us < f.validated) {
            if (v[1] == 6) ++s.unmatched;
            return;
        }
        if (v[1] == 2) f.pending = r.us;
        if (v[1] == 3 && f.pending && f.pending <= r.us) {
            f.waited += r.us - f.pending;
            f.pending = 0;
        }
        if (v[1] == 7) f.transfer = r.us;
        if (v[1] != 6) return;
        if (f.transfer && f.transfer <= r.us && !f.pending) {
            ++s.frames;
            s.beforeUs += f.transfer - f.validated;
            s.transferUs += r.us - f.transfer;
            s.waitUs += f.waited;
            if (f.waited) ++s.waits;
        } else ++s.unmatched;
        f = {};
    }
};
