// SPDX-License-Identifier: BSD-2-Clause-Patent
// One reader on the log thread. No pointers, process IDs or surface contents
// from the native trace ring go into the diagnostic text.
#include "NativeGpuTrace.h"

struct MuyuGpuStats {
    unsigned submitted, retired, stamped, frames, waits, unmatched, recoveries;
    uint64_t ticks, maxTicks, beforeUs, transferUs, waitUs;
    unsigned accepted, queued, longIntervals, intervals[4], serial, gpuInGap, overBudget;
    uint64_t intervalUs, serialUs, gapUs, gpuTailUs;
    unsigned jobsInGap, singleJobs;
    uint64_t preSubmitUs, jobUs, postJobUs, jobTicks;
};

struct MuyuGpuTrace {
    struct Frame { uint64_t id, validated, transfer, pending, waited; };
    Frame slots[64];
    uint64_t lastAccepted, lastId, lastRetired, lastGpu;
    uint64_t lastSubmit, lastTicks;
    unsigned gapRetires;

    // Adjacent validations only. A long pause can include an idle desktop.
    void arrival(uint64_t us, uint64_t id, uint64_t depth, MuyuGpuStats &s) {
        ++s.accepted;
        if (depth > 1) ++s.queued;
        if (lastAccepted && us >= lastAccepted && id == lastId + 1) {
            const uint64_t dt = us - lastAccepted;
            if (dt > 100000) ++s.longIntervals;
            else {
                ++s.intervals[dt <= 20000 ? 0 : dt <= 35000 ? 1 : dt <= 50000 ? 2 : 3];
                s.intervalUs += dt;
                if (lastRetired >= lastAccepted && lastRetired <= us) {
                    ++s.serial;
                    s.serialUs += dt;
                    s.gapUs += us - lastRetired;
                    // Global GPU activity, no assumption of surface ownership.
                    if (lastGpu > lastRetired && lastGpu <= us) {
                        ++s.gpuInGap;
                        s.gpuTailUs += us - lastGpu;
                        // Use the submit time carried by that very retirement.
                        // Keep only one stamped job wholly inside the gap.
                        if (lastSubmit >= lastRetired && lastSubmit <= lastGpu && lastTicks) {
                            ++s.jobsInGap;
                            if (gapRetires == 1) {
                                ++s.singleJobs;
                                s.preSubmitUs += lastSubmit - lastRetired;
                                s.jobUs += lastGpu - lastSubmit;
                                s.postJobUs += us - lastGpu;
                                s.jobTicks += lastTicks;
                            }
                        }
                    }
                }
            }
        }
        lastId = id;
        lastAccepted = us;
        lastRetired = 0;
    }

    void observe(const NativeGpuTraceRecord &r, MuyuGpuStats &s) {
        const auto *v = r.value;
        if (r.event == GpuTraceSubmit) ++s.submitted;
        if (r.event == GpuTraceRecovery) ++s.recoveries;
        if (r.event == GpuTraceRetire) {
            lastGpu = r.us;
            lastSubmit = v[3];
            lastTicks = 0;
            if (lastRetired) ++gapRetires;
            ++s.retired;
            // Same CP stamp validity rules as NativeAdrenoSubmit::noteJobTime.
            if (v[6] == 31 && v[5] > v[4] && v[5] - v[4] < 19200000ULL * 60) {
                const uint64_t ticks = v[5] - v[4];
                if (!v[7]) lastTicks = ticks; // exclude replays
                ++s.stamped;
                s.ticks += ticks;
                if (ticks > s.maxTicks) s.maxTicks = ticks;
            }
        }
        if (r.event != GpuTraceDisplay) return;
        Frame &f = slots[v[0] % 64];
        if (v[1] == 1 && v[0]) {
            arrival(r.us, v[0], v[8], s);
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
            if (v[0] == lastId) {
                lastRetired = r.us;
                gapRetires = 0;
            }
            if (r.us - f.validated > 16667) ++s.overBudget;
            s.beforeUs += f.transfer - f.validated;
            s.transferUs += r.us - f.transfer;
            s.waitUs += f.waited;
            if (f.waited) ++s.waits;
        } else ++s.unmatched;
        f = {};
    }
};
