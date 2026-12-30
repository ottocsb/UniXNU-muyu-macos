// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdio>
#include "../package/macos/MuyuGpuTrace.h"

int main() {
    MuyuGpuTrace t{};
    MuyuGpuStats s{};
    t.observe({1, 10, GpuTraceSubmit, 0, {}}, s);
    t.observe({2, 20, GpuTraceRetire, 0, {1,0,0,0,100,19300,31}}, s);
    t.observe({3, 21, GpuTraceRetire, 0, {2,0,0,0,100,99,31}}, s);
    t.observe({4, 22, GpuTraceRetire, 0, {3,0,0,0,100,200,7}}, s);
    assert(s.submitted == 1 && s.retired == 3 && s.stamped == 1);
    assert(s.ticks == 19200 && s.maxTicks == 19200);
    auto event = [&](uint64_t us, uint64_t id, uint64_t step) {
        t.observe({0, us, GpuTraceDisplay, 0, {id,step}}, s);
    };
    event(30, 1, 1);
    event(40, 1, 2);
    event(41, 2, 1);
    s = {}; // Carry pending work across reporting periods.
    event(50, 1, 3);
    event(60, 1, 7);
    event(90, 1, 6);
    event(95, 2, 7);
    event(105, 2, 6);
    assert(s.frames == 2 && s.beforeUs == 84 && s.transferUs == 40);
    assert(s.waits == 1 && s.waitUs == 10);
    event(110, 1, 6);
    event(115, 0, 6);
    event(130, 3, 1);
    event(140, 67, 1);
    event(150, 3, 6);
    assert(s.frames == 2 && s.unmatched == 3);
    assert(s.serial == 1 && s.gapUs == 25 && s.gpuInGap == 0);
    t = {};
    s = {};
    event(1000, 1, 1);
    event(1100, 1, 7);
    event(18000, 1, 6);
    assert(s.overBudget == 1);
    s = {};
    t.observe({0, 30000, GpuTraceRetire, 0, {}}, s);
    event(36000, 2, 1);
    assert(s.serial == 1 && s.serialUs == 35000 && s.gapUs == 18000);
    assert(s.gpuInGap == 1 && s.gpuTailUs == 6000);
    t.observe({0, 56000, GpuTraceDisplay, 0, {3,1,0,0,0,0,0,0,2}}, s);
    event(106000, 4, 1);
    event(206000, 5, 1);
    event(306001, 6, 1);
    event(310000, 8, 1); // skipped ID
    event(309999, 9, 1); // out of order
    assert(s.accepted == 7 && s.queued == 1 && s.longIntervals == 1);
    for (auto n : s.intervals) assert(n == 1);
    assert(s.intervalUs == 205000 && s.serial == 1);
    puts("PASS: stamps, interleaving, waits, unmatched completions, cadence, gaps and exclusions");
}
