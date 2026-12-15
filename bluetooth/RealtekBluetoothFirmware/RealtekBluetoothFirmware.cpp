#include "RealtekBluetoothFirmware.hpp"
#include "BtRtl.h"
#include "RtlBluetoothOps.hpp"
#include <IOKit/usb/IOUSBHostDevice.h>
#include <libkern/libkern.h>
#include <pexpert/pexpert.h>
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

IOService *RealtekBluetoothFirmware::probe(IOService *provider, SInt32 *score)
{
    if (super::probe(provider, score) != this) {
        return nullptr;
    }

    int btOff = 0;
    if (PE_parse_boot_argn("-real88btoff", &btOff, sizeof(btOff))) {
        XYLog("Real88BT: disabled via -real88btoff boot-arg\n");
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

    // IOUSBHostDevice requires an open session from the matching driver before
    // setConfiguration/control requests are permitted (same handoff as upstream).
    if (!usbDev->open(this)) {
        XYLog("Real88BT: failed to open IOUSBHostDevice\n");
        if (auto *root = IORegistryEntry::getRegistryRoot()) {
            root->setProperty("Real88BTInitStage", "open-device");
            root->setProperty("Real88BTState", "error");
            root->setProperty("Real88BTReady", false);
        }
        return false;
    }

    m_pStateLock = IOLockAlloc();
    if (!m_pStateLock) {
        usbDev->close(this);
        return false;
    }

    IOLockLock(m_pStateLock);
    m_pUSBDevice = usbDev;
    m_pUSBDevice->retain();
    IOLockUnlock(m_pStateLock);

    bool ok = false;
    int lastAttempt = 0;
    for (int attempt = 0; attempt < 2 && !ok; ++attempt) {
        lastAttempt = attempt;
        if (auto *root = IORegistryEntry::getRegistryRoot()) {
            root->setProperty("Real88BTStartAttempt", (uint32_t)attempt, 32);
        }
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
        setProperty("Real88BTState", "error");
        if (auto *root = IORegistryEntry::getRegistryRoot()) {
            root->setProperty("Real88BTStartAttempts", (uint32_t)(lastAttempt + 1), 32);
        }
        if (auto root = IORegistryEntry::getRegistryRoot()) {
            OSBoolean *oldReady = OSDynamicCast(OSBoolean, root->getProperty("Real88BTReady"));
            if (!oldReady || !oldReady->isTrue()) {
                root->setProperty("Real88BTReady", false);
                root->setProperty("Real88BTState", "error");
            }
        }
        IOLockLock(m_pStateLock);
        if (m_pUSBDevice && m_pUSBDevice->isOpen(this)) {
            m_pUSBDevice->close(this);
        }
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

    // Release our device session so Apple's USB HCI transport / bluetoothd can
    // claim the operational controller exclusively.
    if (m_pUSBDevice->isOpen(this)) {
        m_pUSBDevice->close(this);
    }

    m_pUSBDevice->setProperty(kLoadedFlagKey, true);
    setProperty(kLoadedFlagKey, true);
    setProperty("Real88BTLEFeatures", leFeatures, 64);
    setProperty("Real88BTMaxAdvSets", static_cast<uint32_t>(maxAdvSets), 32);
    setProperty("Real88BTExtAdvSupported", ((leFeatures >> 12) & 1ULL) != 0ULL);

    setProperty("Real88BTVersion", "1.0.0");
    setProperty("Real88BTState", "ready");
    if (auto root = IORegistryEntry::getRegistryRoot()) {
        root->setProperty("Real88BTReady", true);
        root->setProperty("Real88BTVersion", "1.0.0");
        root->setProperty("Real88BTState", "ready");
        root->setProperty("Real88BTLEFeatures", leFeatures, 64);
        root->setProperty("Real88BTMaxAdvSets", static_cast<uint32_t>(maxAdvSets), 32);
        root->setProperty("Real88BTExtAdvSupported", ((leFeatures >> 12) & 1ULL) != 0ULL);
    }

    XYLog("Real88BT: started cleanly (leFeatures=0x%016llx maxAdvSets=%u)\n", leFeatures, maxAdvSets);
    return true;
}

void RealtekBluetoothFirmware::stop(IOService *provider)
{
    XYLog("Real88BT: stop\n");

    if (m_pStateLock) {
        IOLockLock(m_pStateLock);
        if (m_pUSBDevice && m_pUSBDevice->isOpen(this)) {
            m_pUSBDevice->close(this);
        }
        OSSafeReleaseNULL(m_pController);
        OSSafeReleaseNULL(m_pUSBDevice);
        IOLockUnlock(m_pStateLock);
    } else {
        if (m_pUSBDevice && m_pUSBDevice->isOpen(this)) {
            m_pUSBDevice->close(this);
        }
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
