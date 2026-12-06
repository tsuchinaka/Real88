#include "RealtekBluetoothFirmware.hpp"
#include "BtRtl.h"
#include "RtlBluetoothOps.hpp"
#include <IOKit/pwr_mgt/RootDomain.h>
#include <IOKit/usb/IOUSBHostDevice.h>
#include <libkern/libkern.h>
#include "Hci.h"
#include "linux.h"
#include "Log.h"

#define super IOService
OSDefineMetaClassAndStructors(RealtekBluetoothFirmware, IOService)

struct USBDeviceID {
    uint16_t vendorID;
    uint16_t productID;
};

static const USBDeviceID supportedDevices[] = {
    { 0x0BDA, 0x8761 },
    { 0x0BDA, 0x8821 },
    { 0x0BDA, 0xB720 },
    { 0x0BDA, 0xB723 },
    { 0x0BDA, 0xB728 },
    { 0x0BDA, 0xB822 },
    { 0x0BDA, 0xC821 },
    { 0x0BDA, 0xC82C },
    { 0x0BDA, 0xD723 },
    { 0x0BDA, 0x1724 },
    { 0x0BDA, 0x2852 },
    { 0x0BDA, 0x385A },
    { 0x0BDA, 0x4852 },
    { 0x0BDA, 0x8771 },
    { 0x0BDA, 0x887B },
    { 0x0BDA, 0xB009 },
    { 0x0BDA, 0xB00C }, // RTL8822CE BT
    { 0x0BDA, 0xC123 }, // RTL8822CU BT
    { 0x0BDA, 0xC822 }, // RTL8822CE BT alternate PID
    { 0x0BDA, 0xC852 }
};

static constexpr const char *kLoadedFlagKey = "Real88BTFirmwareLoaded";

bool RealtekBluetoothFirmware::isFirmwareLoadedOnDevice(IOService *dev)
{
    if (!dev) return false;
    return OSDynamicCast(OSBoolean, dev->getProperty(kLoadedFlagKey)) == kOSBooleanTrue;
}

IOReturn RealtekBluetoothFirmware::pmInterestHandler(void *target, void *, UInt32 messageType,
                                                     IOService *, void *, vm_size_t)
{
    auto *self = OSDynamicCast(RealtekBluetoothFirmware, static_cast<OSObject *>(target));
    if (!self) return kIOReturnSuccess;

    if (messageType == kIOMessageSystemWillRestart || messageType == kIOMessageSystemWillPowerOff) {
        IOUSBHostDevice *dev = nullptr;
        bool shouldDrop = false;
        if (self->m_pStateLock) {
            IOLockLock(self->m_pStateLock);
            if (!self->m_bDroppedOnShutdown && self->m_pUSBDevice) {
                self->m_bDroppedOnShutdown = true;
                dev = self->m_pUSBDevice;
                dev->retain();
                shouldDrop = true;
            }
            IOLockUnlock(self->m_pStateLock);
        }
        if (shouldDrop && dev) {
            XYLog("Real88BT: system restart/poweroff -> issuing EP0 0xFC66 drop_fw + 0x0C03 HCI_RESET\n");
            const bool ok = BtRtl::sendEP0DropFirmwareAndReset(dev, self);
            if (auto root = IORegistryEntry::getRegistryRoot()) {
                root->setProperty("Real88BTShutdownDropOk", ok);
            }
            dev->release();
        }
    }
    return kIOReturnSuccess;
}

IOService *RealtekBluetoothFirmware::probe(IOService *provider, SInt32 *score)
{
    if (super::probe(provider, score) != this) {
        return nullptr;
    }

    auto *dev = OSDynamicCast(IOUSBHostDevice, provider);
    if (!dev || !dev->getDeviceDescriptor()) {
        return nullptr;
    }

    if (isFirmwareLoadedOnDevice(dev)) {
        XYLog("Real88BT: firmware already marked loaded on USB device; yielding\n");
        return nullptr;
    }

    const uint16_t vendorID = OSSwapLittleToHostInt16(dev->getDeviceDescriptor()->idVendor);
    const uint16_t productID = OSSwapLittleToHostInt16(dev->getDeviceDescriptor()->idProduct);

    for (size_t i = 0; i < sizeof(supportedDevices) / sizeof(supportedDevices[0]); ++i) {
        if (vendorID == supportedDevices[i].vendorID && productID == supportedDevices[i].productID) {
            XYLog("Real88BT: matched Realtek USB BT VID=0x%04x PID=0x%04x\n", vendorID, productID);
            *score += 2000;
            return this;
        }
    }

    return nullptr;
}

bool RealtekBluetoothFirmware::start(IOService *provider)
{
    XYLog("Real88BT: start\n");
    if (!super::start(provider)) {
        return false;
    }

    auto *usbDev = OSDynamicCast(IOUSBHostDevice, provider);
    if (!usbDev) {
        return false;
    }

    if (isFirmwareLoadedOnDevice(usbDev)) {
        return false;
    }

    m_pStateLock = IOLockAlloc();
    if (!m_pStateLock) {
        return false;
    }

    IOLockLock(m_pStateLock);
    m_pUSBDevice = usbDev;
    m_pUSBDevice->retain();
    m_bDroppedOnShutdown = false;
    IOLockUnlock(m_pStateLock);

    bool ok = false;
    for (int attempt = 0; attempt < 2 && !ok; ++attempt) {
        if (attempt == 1) {
            XYLog("Real88BT: retrying setup after USB device reset\n");
            m_pUSBDevice->reset();
            IOSleep(150);
        }
        m_pController = new RtlBluetoothOps();
        if (!m_pController) {
            break;
        }
        if (m_pController->initWithDevice(this, m_pUSBDevice)) {
            ok = true;
            break;
        }
        OSSafeReleaseNULL(m_pController);
    }

    if (!ok || !m_pController) {
        XYLog("Real88BT: failed to initialize RTL BT firmware\n");
        if (auto root = IORegistryEntry::getRegistryRoot()) {
            root->setProperty("Real88BTReady", false);
        }
        IOLockLock(m_pStateLock);
        OSSafeReleaseNULL(m_pUSBDevice);
        IOLockUnlock(m_pStateLock);
        return false;
    }

    uint64_t leFeatures = 0;
    uint8_t maxAdvSets = 0;
    m_pController->probeLeCapabilities(leFeatures, maxAdvSets);

    // Release exclusive IOUSBHostInterface ownership immediately so Apple's
    // IOBluetoothHostControllerUSBTransport can claim the operational BT device.
    m_pController->releaseTransport();
    OSSafeReleaseNULL(m_pController);

    m_pUSBDevice->setProperty(kLoadedFlagKey, true);
    setProperty(kLoadedFlagKey, true);
    setProperty("Real88BTLEFeatures", leFeatures, 64);
    setProperty("Real88BTMaxAdvSets", static_cast<uint32_t>(maxAdvSets), 32);
    setProperty("Real88BTExtAdvSupported", ((leFeatures >> 12) & 1ULL) != 0ULL);

    if (auto root = IORegistryEntry::getRegistryRoot()) {
        root->setProperty("Real88BTReady", true);
        root->setProperty("Real88BTLEFeatures", leFeatures, 64);
        root->setProperty("Real88BTMaxAdvSets", static_cast<uint32_t>(maxAdvSets), 32);
        root->setProperty("Real88BTExtAdvSupported", ((leFeatures >> 12) & 1ULL) != 0ULL);
    }

    if (auto *pmRoot = getPMRootDomain()) {
        m_pPmNotifier = pmRoot->registerInterest(gIOGeneralInterest, pmInterestHandler, this, nullptr);
    }

    XYLog("Real88BT: started cleanly (leFeatures=0x%016llx maxAdvSets=%u)\n", leFeatures, maxAdvSets);
    return true;
}

void RealtekBluetoothFirmware::stop(IOService *provider)
{
    XYLog("Real88BT: stop\n");

    if (m_pPmNotifier) {
        m_pPmNotifier->remove();
        m_pPmNotifier = nullptr;
    }

    if (m_pStateLock) {
        IOLockLock(m_pStateLock);
        OSSafeReleaseNULL(m_pController);
        OSSafeReleaseNULL(m_pUSBDevice);
        IOLockUnlock(m_pStateLock);
    } else {
        OSSafeReleaseNULL(m_pController);
        OSSafeReleaseNULL(m_pUSBDevice);
    }

    super::stop(provider);
}

void RealtekBluetoothFirmware::free()
{
    if (m_pStateLock) {
        IOLockFree(m_pStateLock);
        m_pStateLock = nullptr;
    }
    super::free();
}
