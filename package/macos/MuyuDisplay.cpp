// SPDX-License-Identifier: BSD-2-Clause-Patent
// macOS on muyu: registers the display (GopFramebuffer), the software AES provider and the network interface, then starts them.
// Derived from UniXNU-sheng package/LegacyDisplayProbe.cpp and SoftwareAesProbe.cpp, without that board's other drivers.
//
// AppleImage4 waits without a limit for an IOAESAccelerator, and WindowServer waits for a TimeSync clock, which is named after the
// address of an IOEthernetInterface: without those two WindowServer never opens the display.
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOUserClient.h>
#include <kern/thread.h>
#include <libkern/OSKextLib.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSMetaClass.h>
#include <pexpert/pexpert.h>
#include <sys/proc.h>

extern kmod_info_t g_kernel_kmod_info;
extern "C" void displayStaticInit(void) __asm__("__GLOBAL__sub_I_NativeLegacyDisplay.cpp");
extern "C" void aesStaticInit(void) __asm__("__GLOBAL__sub_I_NativeAES.cpp");
extern "C" void ethernetStaticInit(void) __asm__("__GLOBAL__sub_I_MuyuEthernet.cpp");
extern "C" IOService *native_legacy_display_allocate(void);
extern "C" void native_legacy_display_probe(void);
extern "C" void native_legacy_display_late_probe(void);
extern "C" void muyu_log_start(void);
extern "C" void muyu_watchdog_start(void);
extern "C" void muyu_log_screen(const volatile uint32_t *pixels, unsigned width, unsigned height, unsigned stride);
extern "C" void muyu_touch_start(void);
extern "C" void sheng_gpu_power_probe(void);   // gpu-power=9 brings the GPU up on its own thread

static constexpr uint32_t kDotsPerInch = 344;   // 3200 x 2136 on 11.2 inches
static bool registered;
static uint32_t transfers, rejectedSwaps, framesSeen;

// What the display's user clients call, by selector: calls, calls that returned, failures and the last error.
extern "C" unsigned muyu_test_seconds(void);
extern "C" void muyu_set_display_method_trace(void (*observer)(IOUserClient *, uint32_t, uint32_t, bool));
static struct {uint32_t calls, returned, failed, error;} methods[128];

static void methodObserved(IOUserClient *client, uint32_t selector, uint32_t status, bool done) {
    if (selector >= 128 || strcmp(client->getMetaClass()->getClassName(), "IOMobileFramebufferUserClient")) return;
    auto &m = methods[selector];
    OSIncrementAtomic(done ? &m.returned : &m.calls);
    if (done && status) {
        OSIncrementAtomic(&m.failed);
        m.error = status;
    }
}

extern "C" volatile uint32_t native_legacy_swapstat[16], native_legacy_formats[10], native_legacy_direct[14], native_legacy_panel_off;

template <unsigned N> static void printCounters(const char *name, const volatile uint32_t (&values)[N]) {
    char line[240];
    int at = 0;
    for (unsigned i = 0; i < N; ++i) at += snprintf(line + at, sizeof line - at, " %x", values[i]);
    printf("muyu display: %s%s\n", name, line);
}

static void printMethods() {
    printCounters("swaps", native_legacy_swapstat);
    printCounters("formats", native_legacy_formats);
    printCounters("direct", native_legacy_direct);
    printf("muyu display: panel off %u\n", native_legacy_panel_off);
    char line[900];
    int at = 0;
    for (unsigned i = 0; i < 128 && at < (int)sizeof line - 40; ++i) {
        const auto &m = methods[i];
        if (!m.calls) continue;
        at += snprintf(line + at, sizeof line - at, " %u:%u", i, m.calls);
        if (m.returned != m.calls) at += snprintf(line + at, sizeof line - at, "/%u", m.returned);
        if (m.failed) at += snprintf(line + at, sizeof line - at, "!%u=%x", m.failed, m.error);
    }
    if (at) printf("muyu display: methods%s\n", line);
}

static bool loadFamily(const char *identifier) {
    const OSReturn status = OSKextLoadKextWithIdentifier(identifier);
    if (status == kOSReturnSuccess || status == kOSKextReturnStartStopError) return true;
    printf("muyu display: %s not loaded (0x%x)\n", identifier, status);
    return false;
}

static bool usableConsole(PE_Video &video) {
    return !PE_current_console(&video) && video.v_baseAddr && video.v_width && video.v_height && video.v_depth == 32 &&
           !video.v_rotate && video.v_width <= 16384 && video.v_height <= 16384 && video.v_rowBytes >= video.v_width * 4 &&
           video.v_rowBytes <= UINT64_MAX / video.v_height;
}

// bsd_init, after IOMobileGraphicsFamily was loaded. A kext load holds the kext lock while it takes the class lock, and postModLoad
// takes them the other way round, so the families load first and all three classes register in one pass on this thread.
void native_legacy_display_probe(void) {
    muyu_watchdog_start();
    static bool entered;
    if (entered) return;
    entered = true;
    if (!loadFamily("com.apple.iokit.IOCryptoAcceleratorFamily") || !loadFamily("com.apple.iokit.IONetworkingFamily")) return;
    void *handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!handle) return;
    displayStaticInit();
    aesStaticInit();
    ethernetStaticInit();
    const OSReturn status = OSMetaClass::postModLoad(handle);
    registered = status == kOSReturnSuccess;
    printf("muyu display: classes registered 0x%x\n", status);
    if (muyu_test_seconds()) muyu_set_display_method_trace(methodObserved);
}

static bool startOnResources(const char *name) {
    IOService *parent = IOService::getResourceService();
    IOService *service = OSDynamicCast(IOService, OSMetaClass::allocClassWithName(name));
    if (!service) return false;
    bool attached = false, started = false;
    if (service->init() && (attached = service->attach(parent))) started = service->start(parent);
    if (attached && !started) service->detach(parent);
    service->release();
    printf("muyu display: %s %s\n", name, started ? "started" : "did not start");
    return started;
}

// NativeAES registers itself once its known-answer tests pass, MuyuEthernet once its interface is attached. Then, for ten minutes,
// the busy services whose matching has not ended: they hold up the network names, TimeSync and through them WindowServer.
static void servicesThread(void *, wait_result_t) {
    startOnResources("NativeAES");
    startOnResources("MuyuEthernet");
    char last[320] = "";
    for (unsigned round = 0; round < 60; ++round) {
        IOSleep(10000);
        char line[320];
        int at = snprintf(line, sizeof line, "busy %u:", (unsigned)IOService::getServiceRoot()->getBusyState());
        IORegistryIterator *all = IORegistryIterator::iterateOver(gIOServicePlane, kIORegistryIterateRecursively);
        while (OSObject *object = all ? all->getNextObject() : nullptr) {
            IOService *service = OSDynamicCast(IOService, object);
            if (!service || !service->getBusyState() || (service->getState() & kIOServiceMatchedState)) continue;
            if (at < (int)sizeof line - 1) at += snprintf(line + at, sizeof line - at, " %s", service->getName());
        }
        OSSafeReleaseNULL(all);
        if (strcmp(line, last)) printf("muyu display: %s\n", line);
        strlcpy(last, line, sizeof last);
        if (muyu_test_seconds()) printMethods();
    }
    thread_terminate(current_thread());
}

static bool setWord(IORegistryEntry *entry, const char *key, uint32_t value) {
    OSData *data = OSData::withBytes(&value, sizeof value);
    const bool ok = data && entry->setProperty(key, data);
    OSSafeReleaseNULL(data);
    return ok;
}

// The firmware framebuffer as a provider with one memory range, in /arm-io as the display subsystem.
static IOService *makeNub(const PE_Video &video) {
    IOService *nub = new IOService;
    IODeviceMemory *memory = IODeviceMemory::withRange(video.v_baseAddr, video.v_rowBytes * video.v_height);
    OSArray *ranges = OSArray::withCapacity(1);
    IORegistryEntry *armIO = IORegistryEntry::fromPath("/arm-io", gIODTPlane);
    const char type[] = "display-subsystem";
    OSData *typeData = OSData::withBytes(type, sizeof type);
    bool ok = nub && memory && ranges && armIO && typeData && nub->init() && ranges->setObject(memory);
    if (ok) {
        nub->setDeviceMemory(ranges);
        nub->setName("NativeGOPFramebuffer");
        ok = setWord(nub, "dot-pitch", kDotsPerInch) && nub->setProperty("device_type", typeData) &&
             nub->attach(IOService::getResourceService()) && nub->start(IOService::getResourceService());
        nub->setName("gop-display", gIODTPlane);
        ok = ok && nub->attachToParent(armIO, gIODTPlane);
    }
    OSSafeReleaseNULL(typeData);
    OSSafeReleaseNULL(armIO);
    OSSafeReleaseNULL(ranges);
    OSSafeReleaseNULL(memory);
    if (!ok) OSSafeReleaseNULL(nub);
    return nub;
}

#include "MuyuHalfFrame.h"

// One built-in display. The caller participates and keeps both mappings alive
// until every claimed band has been written and drained on its own CPU.
static IOLock *halfGate;
extern "C" void flush_dcache64(addr64_t address, unsigned length, int physical);

struct HalfJob {
    const MuyuHalfFrame *pixels;
    uint64_t address;
    MuyuCacheBands cache;
    uint32_t count() const {
        return pixels ? (pixels->height + 31) / 32 : cache.count();
    }
    void run(uint32_t band) const {
        if (pixels) {
            const uint32_t begin = band * 32;
            const uint32_t remaining = pixels->height - begin;
            pixels->rows(begin, begin + (remaining < 32 ? remaining : 32));
        } else {
            flush_dcache64(address + uint64_t(band) * MuyuCacheBands::bytes, cache.size(band), false);
        }
    }
};
static const HalfJob *halfFrame;
static uint32_t halfNext, halfActive;

// Enter and leave with halfGate held. A helper can join a frame at any time.
static void convertBands() {
    const HalfJob *frame = halfFrame;
    ++halfActive;
    while (halfNext < frame->count()) {
        const uint32_t band = halfNext++;
        IOLockUnlock(halfGate);
        frame->run(band);
        IOLockLock(halfGate);
    }
    __asm__ volatile("dsb sy" ::: "memory");
    if (!--halfActive) IOLockWakeup(halfGate, &halfActive, true);
}

static void halfWorker(void *, wait_result_t) {
    IOLockLock(halfGate);
    for (;;) {
        while (!halfFrame || halfNext == halfFrame->count())
            IOLockSleep(halfGate, &halfFrame, THREAD_UNINT);
        convertBands();
    }
}

static void startHalfWorkers() {
    unsigned requested = 0;
    if (!muyu_test_seconds() || !PE_parse_boot_argn("muyu-half-workers", &requested, sizeof requested)
        || !requested || requested > 3 || halfGate) return;
    halfGate = IOLockAlloc();
    if (!halfGate) return;
    unsigned started = 0;
    for (; started < requested; ++started) {
        thread_t thread = nullptr;
        if (kernel_thread_start(halfWorker, nullptr, &thread) != KERN_SUCCESS) break;
        thread_deallocate(thread);
    }
    printf("muyu display: half workers=%u\n", started);
}

static void runHalfJob(const HalfJob *frame) {
    IOLockLock(halfGate);
    while (halfFrame) IOLockSleep(halfGate, &halfNext, THREAD_UNINT);
    halfNext = 0;
    halfFrame = frame;
    IOLockWakeup(halfGate, &halfFrame, false);
    convertBands();
    while (halfActive) IOLockSleep(halfGate, &halfActive, THREAD_UNINT);
    halfFrame = nullptr;
    IOLockWakeup(halfGate, &halfNext, true);
    IOLockUnlock(halfGate);
}

extern "C" void muyu_convert_half_frame(const MuyuHalfFrame *frame) {
    if (!halfGate) {
        frame->rows(0, frame->height);
        return;
    }
    const HalfJob job = {frame, 0, {0}};
    runHalfJob(&job);
}

extern "C" void muyu_flush_frame(uint64_t address, unsigned length) {
    if (!halfGate || length <= MuyuCacheBands::bytes || (address & 0x3fff)) {
        flush_dcache64(address, length, false);
        return;
    }
    const HalfJob job = {nullptr, address, {length}};
    runHalfJob(&job);
}

// bsd_autoconf, after IOKitBSDInit: IOSurface matches the IOBSD resource.
void native_legacy_display_late_probe(void) {
    muyu_log_start();
    if (!registered) {
        printf("muyu display: not started\n");
        return;
    }
    startHalfWorkers();
    thread_t thread = nullptr;
    if (kernel_thread_start(servicesThread, nullptr, &thread) == KERN_SUCCESS) thread_deallocate(thread);

    loadFamily("com.apple.iokit.IOSurface");
    OSDictionary *matching = IOService::nameMatching("IOSurfaceRoot");
    IOService *surface = matching ? IOService::waitForMatchingService(matching, 5000000000ULL) : nullptr;
    OSSafeReleaseNULL(matching);
    PE_Video video = {};
    const bool console = usableConsole(video);
    IOService *display = surface && console ? native_legacy_display_allocate() : nullptr;
    IOService *nub = display && display->init() ? makeNub(video) : nullptr;
    SInt32 score = 0;
    const bool started = nub && display->probe(nub, &score) == display && display->attach(nub) && display->start(nub);
    // A display that failed half way stays allocated: bring-up reads the line below, nothing uses the object.
    printf("muyu display: surface %u console %u nub %u started %u, %lux%lu\n", surface != nullptr, console, nub != nullptr, started,
           video.v_width, video.v_height);
    OSSafeReleaseNULL(surface);
    muyu_touch_start();
    sheng_gpu_power_probe();
}

// The display's hooks.
extern "C" {
bool native_legacy_gop_mapping_observed(IOService *, IOMemoryMap *map, uint32_t width, uint32_t height) {
    muyu_log_screen(reinterpret_cast<const volatile uint32_t *>(map->getVirtualAddress()), width, height, unsigned(map->getLength() / height / 4));
    unsigned scale = 2;
    PE_parse_boot_argn("offline-legacy-unit-scale", &scale, sizeof scale);
    IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane);
    const bool ok = chosen && setWord(chosen, "display-scale", scale) && setWord(chosen, "display-rotation", 0);
    OSSafeReleaseNULL(chosen);
    return ok;
}
__attribute__((noreturn)) void native_legacy_backend_guard(unsigned slot, void *, void *caller) {
    panic("muyu display: unclassified slot %u called from %p", slot, caller);
}
void native_legacy_client_enter(task_t, uint32_t) {}
void native_legacy_client_observed(IOReturn status, IOUserClient *client) {
    printf("muyu display: pid %d opens the display: 0x%x %s\n", proc_selfpid(), status, client ? client->getMetaClass()->getClassName() : "-");
}
void native_legacy_frame_observed(unsigned kind, uint64_t lit, uint64_t, uint64_t, uint64_t, uint64_t) {
    if (framesSeen++ < 8) printf("muyu display: frame %u kind %u, %llu lit pixels\n", framesSeen, kind, lit);
}
void native_legacy_swap_validation_observed(bool accepted, unsigned reason, const void *, const void *) {
    if (!accepted && rejectedSwaps++ < 8) printf("muyu display: swap refused, reason %u\n", reason);
}
void native_legacy_surface_rejected(uint64_t width, uint64_t height, uint32_t format, uint32_t planes, uint64_t stride, uint64_t, uint64_t) {
    if (rejectedSwaps < 8) printf("muyu display: surface refused %llux%llu format %08x planes %u stride %llu\n", width, height, format, planes, stride);
}
void native_legacy_transfer_observed(IOReturn status, const void *, uint64_t bytes) {
    if (transfers++ < 4 || status) printf("muyu display: copy 0x%x, %llu bytes\n", status, bytes);
}
bool native_legacy_prepare_scanout(void) {return true;}
void native_legacy_registration_observed(IOService *) {}
void native_legacy_swap_stage(unsigned) {}
void native_legacy_pm_observed(unsigned, IOReturn, unsigned long) {}
void native_legacy_frame_colors_observed(const uint32_t *, const uint64_t *, uint64_t) {}
void native_legacy_retirement_observed(IOService *) {}
static unsigned vsyncTicks, vsyncLate, vsyncRate;
void native_legacy_vsync_observed(unsigned event, unsigned hz) {
    if (event == 4) __atomic_store_n(&vsyncRate, hz, __ATOMIC_RELAXED);
    if (event == 1) __atomic_fetch_add(&vsyncTicks, 1u, __ATOMIC_RELAXED);
    if (event == 3) __atomic_fetch_add(&vsyncLate, 1u, __ATOMIC_RELAXED);
}
bool native_legacy_gpu_offer(void *, IOMemoryDescriptor *, uint64_t, uint32_t, uint32_t, uint32_t) {return false;}
void native_legacy_gpu_fallback_observed(int) {}
}

#include "MuyuGpuTrace.h"

// Report at the same cadence as the copy timer. Retirements may cross samples.
extern "C" void muyu_report_gpu_trace(void) {
    if (!native_gpu_trace_enabled()) return;
    static MuyuGpuTrace trace;
    static NativeGpuTraceRecord rows[64];
    static uint64_t cursor;
    uint64_t lost = 0;
    MuyuGpuStats s = {};
    for (unsigned i = 0; i < 64; ++i) {
        const unsigned bytes = native_gpu_trace_since(&cursor, rows, sizeof(rows), &lost);
        for (unsigned j = 0; j < bytes / sizeof(rows[0]); ++j) trace.observe(rows[j], s);
        if (bytes < sizeof(rows)) break;
    }
    printf("muyu pace: hz=%u notify=%u late=%u accepted=%u queued=%u long=%u bins=%u,%u,%u,%u interval_us=%llu serial=%u serial_us=%llu gap_us=%llu gpu_gap=%u tail_us=%llu over=%u\n",
           __atomic_load_n(&vsyncRate, __ATOMIC_RELAXED), __atomic_exchange_n(&vsyncTicks, 0u, __ATOMIC_RELAXED),
           __atomic_exchange_n(&vsyncLate, 0u, __ATOMIC_RELAXED), s.accepted, s.queued, s.longIntervals,
           s.intervals[0], s.intervals[1], s.intervals[2], s.intervals[3], s.intervalUs, s.serial, s.serialUs,
           s.gapUs, s.gpuInGap, s.gpuTailUs, s.overBudget);
    printf("muyu gap: valid=%u single=%u pre_us=%llu job_us=%llu post_us=%llu ticks=%llu\n",
           s.jobsInGap, s.singleJobs, s.preSubmitUs, s.jobUs, s.postJobUs, s.jobTicks);
    printf("muyu trace: submit=%u retire=%u stamped=%u ticks=%llu max_ticks=%llu frames=%u before_us=%llu transfer_us=%llu waits=%u wait_us=%llu unmatched=%u lost=%llu recovery=%u\n",
           s.submitted, s.retired, s.stamped, s.ticks, s.maxTicks, s.frames, s.beforeUs,
           s.transferUs, s.waits, s.waitUs, s.unmatched, lost, s.recoveries);
}
