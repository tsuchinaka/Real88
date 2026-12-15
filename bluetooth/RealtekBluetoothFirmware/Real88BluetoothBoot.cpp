// Real88 Bluetooth boot-time radio reset.
//
// The RTL8822CE Bluetooth function can be left in a state where its USB
// interface fails enumeration after a warm reboot (address failure until the
// machine is fully powered off). HP's DSDT exposes \_SB.BTRK, the same EC/GPIO
// reset sequence used by the HS10 _PRR power resource, which power-cycles the
// Bluetooth radio. Run it early on every boot, before XHCI enumerates HS10, so
// each boot hands macOS a clean controller. Also retries once if the firmware
// loader did not report ready.

#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/IORegistryEntry.h>
#include <IOKit/acpi/IOACPITypes.h>
#include <IOKit/acpi/IOACPIPlatformDevice.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <libkern/c++/OSNumber.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>
#include "Log.h"
#include "Real88BluetoothBoot.hpp"

#define super IOService
OSDefineMetaClassAndStructors(Real88BluetoothBoot, IOService)

static const char * const kBootResetKey = "Real88BTBootReset";

static uint64_t bootMs()
{
    uint64_t ns = 0;
    clock_get_uptime(&ns);
    return ns / 1000000ULL;
}

static void setRootNum(const char *key, uint64_t val)
{
    if (auto *root = IORegistryEntry::getRegistryRoot()) {
        root->setProperty(key, val, 64);
    }
}


IOACPIPlatformDevice *Real88BluetoothBoot::copySB()
{
    static const char *fullPaths[] = {
        "IOACPIPlane:/_SB",
        "IOACPIPlane:/acpi/_SB",
    };
    static const char *relPaths[] = {
        "/_SB",
        "_SB",
        "/acpi/_SB",
    };
    for (auto path : fullPaths) {
        IORegistryEntry *ent = IORegistryEntry::fromPath(path, nullptr);
        if (!ent) continue;
        auto *dev = OSDynamicCast(IOACPIPlatformDevice, ent);
        if (dev) {
            dev->retain();
            ent->release();
            return dev;
        }
        ent->release();
    }
    for (auto path : relPaths) {
        IORegistryEntry *ent = IORegistryEntry::fromPath(path, gIOACPIPlane);
        if (!ent) continue;
        auto *dev = OSDynamicCast(IOACPIPlatformDevice, ent);
        if (dev) {
            dev->retain();
            ent->release();
            return dev;
        }
        ent->release();
    }
    return nullptr;
}

bool Real88BluetoothBoot::evaluateBTRK(IOACPIPlatformDevice *sb, uint32_t value, IOReturn *out)
{
    *out = kIOReturnNotReady;
    if (!sb) return false;
    OSObject *param = OSNumber::withNumber(value, 32);
    if (!param) return false;
    OSObject *params[1] = { param };
    OSObject *result = nullptr;
    IOReturn ret = sb->IOACPIPlatformDevice::evaluateObject("BTRK", &result, params, 1, 0);
    if (result) result->release();
    param->release();
    *out = ret;
    return ret == kIOReturnSuccess;
}

bool Real88BluetoothBoot::isBTReady()
{
    auto *root = IORegistryEntry::getRegistryRoot();
    if (!root) return false;
    return OSDynamicCast(OSBoolean, root->getProperty("Real88BTReady")) == kOSBooleanTrue;
}

bool Real88BluetoothBoot::readGBTR(IOACPIPlatformDevice *sb, uint32_t *out)
{
    if (!sb || !out) return false;
    *out = 0;
    OSObject *result = nullptr;
    IOReturn ret = sb->IOACPIPlatformDevice::evaluateObject("GBTR", &result, nullptr, 0, 0);
    bool ok = false;
    if (ret == kIOReturnSuccess && result) {
        if (auto *num = OSDynamicCast(OSNumber, result)) {
            *out = num->unsigned32BitValue();
            ok = true;
        }
    }
    if (result) result->release();
    return ok;
}

IOReturn Real88BluetoothBoot::shutdownHandler(void *target, void *refCon, UInt32 messageType,
                                              IOService *provider, void *messageArgument, vm_size_t argSize)
{
    if (messageType != kIOMessageSystemWillRestart &&
        messageType != kIOMessageSystemWillPowerOff) {
        return kIOReturnSuccess;
    }

    IOACPIPlatformDevice *sb = copySB();
    if (!sb) return kIOReturnSuccess;

    uint32_t pinBefore = 0, pinAfter = 0;
    IOReturn r0 = kIOReturnError, r1 = kIOReturnError;
    readGBTR(sb, &pinBefore);
    evaluateBTRK(sb, 0, &r0);
    IOSleep(250);
    evaluateBTRK(sb, 1, &r1);
    IOSleep(150);
    readGBTR(sb, &pinAfter);
    XYLog("Real88BT: shutdown reset (%s) BTRK(0)=0x%08x BTRK(1)=0x%08x pin=%u->%u\n",
          messageType == kIOMessageSystemWillRestart ? "restart" : "poweroff",
          r0, r1, pinBefore, pinAfter);
    sb->release();
    return kIOReturnSuccess;
}

void Real88BluetoothBoot::resetThread(void *param, wait_result_t)
{
    auto *self = OSDynamicCast(Real88BluetoothBoot, static_cast<OSObject *>(param));
    if (!self) {
        thread_terminate(current_thread());
        return;
    }

    auto *root = IORegistryEntry::getRegistryRoot();

    // Wait briefly for the ACPI namespace/power resources to be published.
    IOACPIPlatformDevice *sb = nullptr;
    for (int i = 0; i < 50 && !sb; ++i) {
        sb = copySB();
        if (!sb) IOSleep(100);
    }
    if (!sb) {
        XYLog("Real88BT: boot reset could not find ACPI \\_SB\n");
        if (root) root->setProperty(kBootResetKey, "no-acpi-sb");
        thread_terminate(current_thread());
        return;
    }

    if (isBTReady()) {
        if (root) root->setProperty(kBootResetKey, "skipped-ready");
        sb->release();
        thread_terminate(current_thread());
        return;
    }

    auto doReset = [&](bool retry) {
        IOReturn r0 = kIOReturnError, r1 = kIOReturnError;
        uint32_t pinBefore = 0, pinLow = 0, pinAfter = 0;
        readGBTR(sb, &pinBefore);
        evaluateBTRK(sb, 0, &r0);
        // Hold BT disabled/reset longer than the original 200 ms so a running
        // controller with active links fully resets before BT_EN is released.
        IOSleep(500);
        readGBTR(sb, &pinLow);
        evaluateBTRK(sb, 1, &r1);
        IOSleep(400);
        readGBTR(sb, &pinAfter);
        XYLog("Real88BT: boot reset %s BTRK(0)=0x%08x BTRK(1)=0x%08x pin=%u->%u->%u\n",
              retry ? "retry" : "initial", r0, r1, pinBefore, pinLow, pinAfter);
        if (root) {
            root->setProperty(retry ? "Real88BTBootResetRetryBTRK0" : "Real88BTBootResetBTRK0", (uint32_t)r0, 32);
            root->setProperty(retry ? "Real88BTBootResetRetryBTRK1" : "Real88BTBootResetBTRK1", (uint32_t)r1, 32);
            root->setProperty("Real88BTBootResetPinBefore", pinBefore, 32);
            root->setProperty("Real88BTBootResetPinLow", pinLow, 32);
            root->setProperty("Real88BTBootResetPinAfter", pinAfter, 32);
        }
        return r0 == kIOReturnSuccess && r1 == kIOReturnSuccess;
    };

    setRootNum("Real88BTBootResetStartMs", bootMs());
    bool initialOk = doReset(false);
    setRootNum("Real88BTBootResetFirstEndMs", bootMs());
    if (!initialOk) {
        // ACPI/EC was not ready yet; retry immediately while still well before
        // the xHCI port powers HS10 (about 9 s after kext start).
        IOSleep(500);
        const bool earlyRetryOk = doReset(true);
        if (root) {
            root->setProperty("Real88BTBootResetRetries", 1u, 32);
            root->setProperty("Real88BTBootResetRetryOk", earlyRetryOk);
        }
        initialOk = earlyRetryOk;
    }
    setRootNum("Real88BTBootResetEndMs", bootMs());
    if (root) root->setProperty(kBootResetKey, initialOk ? "done" : "partial");

    // Never pulse the radio again once xHCI may be enumerating HS10 or the
    // firmware loader may be talking to it: a late reset during enumeration
    // makes the loader fail and leaves the controller in ROM fallback. Only
    // observe readiness for diagnostics.
    bool ready = false;
    for (int i = 0; i < 250; ++i) {
        if (isBTReady()) {
            ready = true;
            break;
        }
        IOSleep(100);
    }
    if (root) root->setProperty("Real88BTBootResetReady", ready);

    sb->release();
    thread_terminate(current_thread());
}

bool Real88BluetoothBoot::start(IOService *provider)
{
    m_pmNotifier = nullptr;
    if (!super::start(provider)) return false;

    int off = 0;
    if (PE_parse_boot_argn("-real88btresetoff", &off, sizeof(off)) ||
        PE_parse_boot_argn("-real88btoff", &off, sizeof(off))) {
        XYLog("Real88BT: boot radio reset disabled by boot-arg\n");
        if (auto *root = IORegistryEntry::getRegistryRoot())
            root->setProperty(kBootResetKey, "disabled");
        return true;
    }

    setProperty("Real88BTBootReset", "started");
    if (auto *root = IORegistryEntry::getRegistryRoot())
        root->setProperty(kBootResetKey, "started");

    m_pmNotifier = registerPrioritySleepWakeInterest(shutdownHandler, this, nullptr);
    if (!m_pmNotifier) {
        XYLog("Real88BT: failed to register shutdown reset interest\n");
    }

    thread_t th = nullptr;
    kern_return_t kr = kernel_thread_start(resetThread, this, &th);
    if (kr != KERN_SUCCESS) {
        XYLog("Real88BT: boot reset thread start failed: 0x%x\n", kr);
        if (auto *root = IORegistryEntry::getRegistryRoot())
            root->setProperty(kBootResetKey, "thread-failed");
        return true;
    }
    thread_deallocate(th);
    return true;
}

void Real88BluetoothBoot::stop(IOService *provider)
{
    if (m_pmNotifier) {
        m_pmNotifier->disable();
        m_pmNotifier->release();
        m_pmNotifier = nullptr;
    }
    super::stop(provider);
}
