/* SPDX-License-Identifier: ISC
 * Real88WiFiMenu - Tahoe native IO80211/WCL front end for Real88.
 *
 * Adapted from watchthelight-labs/WTLWireless (src/native/WTLWirelessNative.hpp,
 * ISC, Copyright (c) watchthelight) and the design of
 * ga403wm-hackintosh/kexts/itlmt7925Native (BSD-3-Clause-Clear, Copyright (c)
 * 2026 thanhnndev and contributors). The IO80211 class declarations under
 * abi/tahoe/ are generated from the macOS 26.7 kernel collection.
 *
 * Matches the Real88 core driver (IOProviderClass RTW88PCIDevice) in its own
 * category and engages only when the runtime ABI guard accepts the running
 * build. If it declines, the core falls back to its Ethernet interface.
 */
#pragma once
#include "IO80211Controller.h"
#include "IO80211WorkQueue.h"
#include "corecapture_min.h"
#include "Real88CoreApi.h"
#include <IOKit/IOTimerEventSource.h>

class Real88WiFiMenuIf;

class Real88WiFiMenu : public IO80211Controller {
    OSDeclareDefaultStructors(Real88WiFiMenu)

public:
    IOService *probe(IOService *provider, SInt32 *score) override;
    bool start(IOService *provider) override;
    void declineCore(IOService *provider, const char *why);
    void stop(IOService *provider) override;
    void free() override;
    IOReturn selectMedium(const IONetworkMedium *medium) override;
    IOReturn getHardwareAddress(IOEthernetAddress *address) override;
    IOWorkLoop *getWorkLoop() const override;
    IOReturn newUserClient(task_t task, void *securityID, UInt32 type, OSDictionary *properties, IOUserClient **handler) override;
    using IO80211Controller::newUserClient;

    /* IO80211Controller pure virtuals (abi/tahoe/IO80211Controller.h) */
    bool createWorkQueue() override;
    IO80211WorkQueue *getWorkQueue() const override;
    CCLogStream *getLogger() const override;
    IO80211FaultReporter *getFaultReporterFromDriver() override;
    int isCommandProhibited(int cmd) override;
    IOReturn handleCardSpecific(IO80211SkywalkInterface *i, unsigned long cmd, void *data, bool set) override;
    IOReturn getDRIVER_VERSION(IO80211SkywalkInterface *i, apple80211_version_data *d) override;
    IOReturn getHARDWARE_VERSION(IO80211SkywalkInterface *i, apple80211_version_data *d) override;
    IOReturn getCARD_CAPABILITIES(IO80211SkywalkInterface *i, apple80211_capability_data *d) override;
    IOReturn getPOWER(IO80211SkywalkInterface *i, apple80211_power_data *d) override;
    IOReturn setPOWER(IO80211SkywalkInterface *i, apple80211_power_data *d) override;
    IOReturn getCOUNTRY_CODE(IO80211SkywalkInterface *i, apple80211_country_code_data *d) override;
    IOReturn setCOUNTRY_CODE(IO80211SkywalkInterface *i, apple80211_country_code_data *d) override;
    void noteApCountry(const uint8_t cc[2]);
    IOReturn setGET_DEBUG_INFO(IO80211SkywalkInterface *i, apple80211_debug_command *d) override;

    /* Interface accessors */
    const struct real88_core_ops *coreOps() const { return ops; }
    void *coreHandle() const { return core; }
    IOWorkLoop *coreLoop() const { return provLoop; }
    const uint8_t *stationAddress() const { return mac; }

private:
    bool makeLogger(IOService *owner);
    bool makeFaultReporter(IOService *owner);
    void startCapturePipes(IOService *owner);
    bool makeInterface();
    void dropInterface();

    const struct real88_core_ops *ops = nullptr;
    void *core = nullptr;
    IOWorkLoop *provLoop = nullptr;
    IOWorkLoop *ownLoop = nullptr;
    IO80211WorkQueue *wq = nullptr;
    bool started = false;
    CCPipe *logPipe = nullptr;
    CCStream *logStream = nullptr;
    CCPipe *dataPipe = nullptr;
    CCStream *dataStream = nullptr;
    CCFaultReporter *ccFault = nullptr;
    IO80211FaultReporter *fault = nullptr;
    Real88WiFiMenuIf *iface = nullptr;
    uint8_t mac[6] = {};
    uint32_t powerState = 0;
    uint8_t countryCode[3] = {'X', 'Z', 0};
    bool countryFromOs = false;
    uint8_t apCountry[3] = {0, 0, 0};
    uint32_t rejected = 0;
    bool capsTraced = false;
};
