// SPDX-License-Identifier: BSD-2-Clause-Patent
// macOS on muyu: en0 before there is a network driver, an IOEthernetController of the original IONetworkingFamily that carries no
// frames. IOTimeSyncFamily names its clock after the address of an IOEthernetInterface, and WindowServer waits for that clock.
// Derived from UniXNU-sheng package/ShengEthernet.cpp; the build checks the vtable against the collection's.
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <sys/errno.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-anon-enum-enum-conversion"
#define __PRIVATE_SPI__   // the shipped family uses IONetworkController's reserved slots 2-5
#include <IOKit/network/IOEthernetController.h>
#include <IOKit/network/IOEthernetInterface.h>
#include <IOKit/network/IONetworkMedium.h>
#pragma clang diagnostic pop

static_assert(sizeof(IOEthernetController) == MUYU_ETHERNET_CONTROLLER_SIZE, "IOEthernetController as the collection has it");

class MuyuEthernet : public IOEthernetController {
    OSDeclareDefaultStructors(MuyuEthernet)
    IOEthernetInterface *interface;
    const IONetworkMedium *medium;
    uint8_t address[6];
public:
    bool start(IOService *provider) override;
    // The family's start would wait for IOBSD, which IOResources has not matched while this controller starts on it.
    UInt32 getFeatures() const override {return kIONetworkFeatureNoBSDWait;}
    IOReturn getHardwareAddress(IOEthernetAddress *out) override {
        memcpy(out->bytes, address, sizeof address);
        return kIOReturnSuccess;
    }
    IOReturn enable(IONetworkInterface *) override {
        setLinkStatus(kIONetworkLinkValid | kIONetworkLinkActive, medium, 1000000000ULL);
        return kIOReturnSuccess;
    }
    IOReturn disable(IONetworkInterface *) override {
        setLinkStatus(kIONetworkLinkValid, nullptr);
        return kIOReturnSuccess;
    }
    UInt32 outputPacket(mbuf_t packet, void *) override {
        freePacket(packet);
        return ENOBUFS;
    }
    IOReturn setPromiscuousMode(bool) override {return kIOReturnSuccess;}
    IOReturn setMulticastMode(bool) override {return kIOReturnSuccess;}
    IOReturn setMulticastList(IOEthernetAddress *, UInt32) override {return kIOReturnSuccess;}
};

OSDefineMetaClassAndStructors(MuyuEthernet, IOEthernetController)

// A locally administered unicast address made from /chosen/unique-chip-id (FNV-1a).
static bool boardAddress(uint8_t out[6]) {
    IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane);
    OSData *id = chosen ? OSDynamicCast(OSData, chosen->getProperty("unique-chip-id")) : nullptr;
    uint8_t seed[8] = {};
    const bool ok = id && id->getLength() >= sizeof seed;
    if (ok) memcpy(seed, id->getBytesNoCopy(), sizeof seed);
    OSSafeReleaseNULL(chosen);
    uint64_t hash = 0xcbf29ce484222325ull;
    for (uint8_t byte : seed) hash = (hash ^ byte) * 0x100000001b3ull;
    for (unsigned i = 0; i < 6; ++i) out[i] = (uint8_t)(hash >> (8 * i));
    out[0] = (uint8_t)((out[0] & 0xfe) | 0x02);
    return ok;
}

bool MuyuEthernet::start(IOService *provider) {
    if (!boardAddress(address) || !IOEthernetController::start(provider)) return false;
    OSDictionary *media = OSDictionary::withCapacity(1);
    IONetworkMedium *automatic = IONetworkMedium::medium(kIOMediumEthernetAuto, 1000000000ULL);
    bool ok = media && automatic && IONetworkMedium::addMedium(media, automatic) && publishMediumDictionary(media);
    medium = ok ? IONetworkMedium::getMediumWithType(getMediumDictionary(), kIOMediumEthernetAuto) : nullptr;
    OSSafeReleaseNULL(automatic);
    OSSafeReleaseNULL(media);
    if (!medium || !setSelectedMedium(medium)) return false;
    setProperty("IOBuiltin", true);
    if (!attachInterface(reinterpret_cast<IONetworkInterface **>(&interface), false)) return false;
    interface->registerService();
    registerService();
    return true;
}
