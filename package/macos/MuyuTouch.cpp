// SPDX-License-Identifier: BSD-2-Clause-Patent
// The panel's touches as an absolute mouse on the original IOHIDDevice: macOS ignores digitizer reports of a touch screen, but the
// cursor follows an absolute pointer. One finger is the left button, two or more are the right one (muyu-touch-drv=1).
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/hid/IOHIDDevice.h>
#include <kern/thread.h>
#include <libkern/c++/OSKext.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include "NvtTouchCore.h"
#include "../Touch27Report.h"

extern "C" kmod_info_t g_kernel_kmod_info;
extern "C" kern_return_t OSKextLoadKextWithIdentifier(const char *);
extern "C" void touchStaticInit(void) __asm__("__GLOBAL__sub_I_MuyuTouch.cpp");
extern "C" void novatekStaticInit(void) __asm__("__GLOBAL__sub_I_NativeNovatekTouch.cpp");
extern "C" IOService *native_novatek_touch_start(void);
extern "C" void muyu_touch_start(void);
extern "C" void native_touch_publish(const struct nvt_contact *contacts, unsigned count);
extern "C" int native_touch_sink_ready(void);
extern "C" {volatile uint32_t native_touch_hid_reports;}

static constexpr uint8_t kDescriptor[] = {
    0x05,0x01,0x09,0x02,0xa1,0x01,0x09,0x01,0xa1,0x00,
    0x05,0x09,0x19,0x01,0x29,0x02,0x15,0x00,0x25,0x01,0x95,0x02,0x75,0x01,0x81,0x02,   // two buttons
    0x95,0x01,0x75,0x06,0x81,0x03,
    0x05,0x01,0x09,0x30,0x09,0x31,0x15,0x00,0x26,0xff,0x7f,0x75,0x10,0x95,0x02,0x81,0x02,   // X, Y: 0..32767
    0xc0,0xc0
};

class MuyuTouch : public IOHIDDevice {
    OSDeclareDefaultStructors(MuyuTouch)
    IOWorkLoop *loop = nullptr;
    uint8_t report[5] = {};
    static IOReturn send(OSObject *owner, void *points, void *count, void *, void *) {
        auto *self = static_cast<MuyuTouch *>(owner);
        const auto *point = static_cast<const nvt_contact *>(points);
        const uintptr_t fingers = reinterpret_cast<uintptr_t>(count);
        if (!fingers && !self->report[0]) return kIOReturnSuccess;
        self->report[0] = fingers ? (fingers > 1 ? 2 : 1) : 0;
        if (fingers) {
            const uint16_t x = muyuTouchAxis(point->x, NVT_LONG_AXIS_MAX), y = muyuTouchAxis(point->y, NVT_SHORT_AXIS_MAX, true);
            memcpy(self->report + 1, &x, 2);
            memcpy(self->report + 3, &y, 2);
        }
        auto *buffer = IOBufferMemoryDescriptor::withBytes(self->report, sizeof self->report, kIODirectionNone);
        const IOReturn status = buffer ? self->handleReport(buffer, kIOHIDReportTypeInput, 0) : kIOReturnNoMemory;
        OSSafeReleaseNULL(buffer);
        native_touch_hid_reports = native_touch_hid_reports + 1;
        if (native_touch_hid_reports <= 8 || status)
            printf("muyu touch: %lu fingers at %d,%d: 0x%x\n", fingers, fingers ? point->x : -1, fingers ? point->y : -1, status);
        return status;
    }
public:
    IOWorkLoop *getWorkLoop() const override {return loop;}
    OSString *newTransportString() const override {return OSString::withCString("SPI");}
    OSString *newProductString() const override {return OSString::withCString("Muyu touch screen");}
    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override {
        *out = IOBufferMemoryDescriptor::withBytes(kDescriptor, sizeof kDescriptor, kIODirectionNone);
        return *out ? kIOReturnSuccess : kIOReturnNoMemory;
    }
    bool start(IOService *provider) override {
        loop = IOWorkLoop::workLoop();
        return loop && setProperty("HIDDefaultBehavior", true) && IOHIDDevice::start(provider);
    }
    void free() override {OSSafeReleaseNULL(loop); IOHIDDevice::free();}
    void submit(const nvt_contact *points, unsigned count) {
        loop->runAction(send, this, const_cast<nvt_contact *>(points), reinterpret_cast<void *>(uintptr_t(count)));
    }
};
OSDefineMetaClassAndStructors(MuyuTouch, IOHIDDevice)

static MuyuTouch *device;

void native_touch_publish(const struct nvt_contact *contacts, unsigned count) {if (device) device->submit(contacts, count);}
int native_touch_sink_ready(void) {return device != nullptr;}

// muyu-touch-test=1: taps the Spotlight item of the menu bar, then S and A on the Accessibility Keyboard where it first opens, in panel
// coordinates, to see the desktop answer in the log's pictures.
static void testTaps() {
    static constexpr struct {unsigned seconds; int x, y;} taps[] = {{135, 26480, 19901}, {15, 19812, 14194}, {2, 19050, 14194}};
    for (const auto &tap : taps) {
        IOSleep(tap.seconds * 1000);
        printf("muyu touch: test tap at %d,%d\n", tap.x, tap.y);
        const nvt_contact finger = {.x = tap.x, .y = tap.y};
        native_touch_publish(&finger, 1);
        IOSleep(80);
        native_touch_publish(nullptr, 0);
    }
}

static void touchThread(void *, wait_result_t) {
    OSDictionary *match = IOService::serviceMatching("IOHIDResource");
    kern_return_t status = OSKextLoadKextWithIdentifier("com.apple.iokit.IOHIDFamily");
    IOService *resource = match ? IOService::waitForMatchingService(match, 10000000000ULL) : nullptr;
    OSSafeReleaseNULL(match);
    void *handle = !status && resource ? OSMetaClass::preModLoad(g_kernel_kmod_info.name) : nullptr;
    if (handle) {
        touchStaticInit();
        novatekStaticInit();
        status = OSMetaClass::postModLoad(handle);
        MuyuTouch *touch = status ? nullptr : new MuyuTouch;
        if (touch && touch->init() && touch->attach(resource) && touch->start(resource)) device = touch;
    }
    printf("muyu touch: family 0x%x, resource %u, mouse %u\n", status, resource != nullptr, device != nullptr);
    if (device) printf("muyu touch: panel %u\n", native_novatek_touch_start() != nullptr);
    unsigned test = 0;
    if (device && PE_parse_boot_argn("muyu-touch-test", &test, sizeof test) && test) testTaps();
    thread_terminate(current_thread());
}

void muyu_touch_start(void) {
    unsigned on = 0;
    thread_t thread = nullptr;
    if (PE_parse_boot_argn("muyu-touch-drv", &on, sizeof on) && on && kernel_thread_start(touchThread, nullptr, &thread) == KERN_SUCCESS)
        thread_deallocate(thread);
}
