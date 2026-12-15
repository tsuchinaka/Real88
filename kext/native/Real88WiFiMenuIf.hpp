/* SPDX-License-Identifier: ISC
 * Real88WiFiMenuIf - Tahoe IO80211InfraProtocol station interface for Real88.
 * Adapted from watchthelight-labs/WTLWireless (src/native/WTLWirelessNativeIf.hpp,
 * ISC, Copyright (c) watchthelight) and ga403wm-hackintosh itlmt7925Native
 * (BSD-3-Clause-Clear, Copyright (c) 2026 thanhnndev and contributors).
 */
#pragma once
#include "IO80211InfraProtocol.h"
#include "Real88CoreApi.h"
#include "skywalk_min.h"
#include <IOKit/IOLocks.h>
#include <IOKit/IOTimerEventSource.h>

class Real88WiFiMenu;

class Real88WiFiMenuIf : public IO80211InfraProtocol {
    OSDeclareDefaultStructors(Real88WiFiMenuIf)

public:
    static const uint32_t kNumTx = 4;

    static Real88WiFiMenuIf *withController(Real88WiFiMenu *controller, uint32_t ifId, uint32_t role);
    bool startWithInfo(Real88WiFiMenu *controller, IOSkywalkEthernetInterface::RegistrationInfo *info);

    bool init() override;
    void free() override;
    void stop(IOService *provider) override;
    IOReturn enable(uint32_t options) override;
    IOReturn disable(uint32_t options) override;
    void setInterfaceEnable(bool enabled) override;
    uint32_t getHardwareAssists() override;
    IOReturn processBSDCommand(__ifnet *netif, uint32_t command, void *data) override;
    IOReturn newUserClient(task_t task, void *securityID, uint32_t type, OSDictionary *properties, IOUserClient **handler) override;
    using IO80211InfraProtocol::newUserClient;

    CCLogStream *getLogger() const override;
    IO80211Controller *getController() override;
    uint32_t getTxQueueDepth() override;
    uint32_t getRxQueueCapacity() override;
    IOSkywalkPacketQueue *getMultiCastQueue() override;
    uint16_t getTxHeadroom() override;
    IOSkywalkRxCompletionQueue *getRxCompQueue() override;
    IOSkywalkTxCompletionQueue *getTxCompQueue() override;
    IOSkywalkTxSubmissionQueue *getTxSubQueue(apple80211_wme_ac ac) override;
    IOSkywalkPacketBufferPool *getTxPacketPool() override;
    IOSkywalkPacketBufferPool *getRxPacketPool() override;
    IOReturn enableDatapath() override;
    IOReturn disableDatapath() override;
    uint8_t getNumTxQueues() override;

    uint32_t submitPackets(IOSkywalkPacket *const *packets, uint32_t count);
    static void tick(OSObject *owner, IOTimerEventSource *);

#define REAL88_IFACE_DECLS
#include "iface_stubs.inc"
#undef REAL88_IFACE_DECLS

    IOReturn setWCL_LINK_STATE_UPDATE(apple80211_wcl_update_link_state *a1) override;

private:
    bool createPoolAndQueues();
    void destroyPoolAndQueues();
    bool bindCore();
    void unbindCore();
    void drainRx();
    void completeTx();
    void pollControl();
    void restartTx();
    bool linkUp() const;
    bool linkChan(real88_chan *c);
    bool rateInfo(real88_rate_info *r);
    static void cbRx(void *ctx, const uint8_t *frame, uint32_t len);
    static void cbLink(void *ctx, int up, uint64_t speed);
    static void cbTxSpace(void *ctx);
    static void cbScanDone(void *ctx, int status, uint32_t count);
    static void cbJoinResult(void *ctx, int result, const uint8_t bssid[6]);
    static IOReturn gatedTx(OSObject *owner, void *arg, void *, void *, void *);
    static IOReturn gatedSetEnabled(OSObject *owner, void *arg, void *, void *, void *);
    static IOReturn gatedSetMac(OSObject *owner, void *mac, void *rc, void *, void *);
    static IOReturn gatedSetCountry(OSObject *owner, void *rc, void *, void *, void *);

    struct RxFrame { uint32_t length; uint8_t bytes[1600]; };
    struct TxItem { const uint8_t *bytes; uint32_t length; int result; };
    static const uint32_t kRxRing = 512, kRxBatch = 128, kTickMs = 2, kTxBatch = 64;

    Real88WiFiMenu *ctl = nullptr;
    const struct real88_core_ops *ops = nullptr;
    void *core = nullptr;
    uint8_t curMac[6] = {};
    void *bsdIf = nullptr;
    uint8_t followedMac[6] = {};
    uint8_t followTries = 0, followWait = 0;
    uint32_t macFollows = 0, macFollowFails = 0;
    void followAddress();

    bool scanActive = false, scanDeliverNow = false;
    uint32_t scanPolls = 0, scansRequested = 0, scansDelivered = 0, scanResultsPosted = 0, scanTraced = 0;
    uint8_t scanSsidLen = 0;
    uint8_t scanSsid[32] = {};
    struct real88_bss_info *bssSnap = nullptr;
    uint8_t *beaconMsg = nullptr;
    static const uint32_t kBssSnap = 128, kBeaconHeader = 0x44, kScanTimeoutPolls = 2500;
    void serviceScan();
    void deliverScanResults();
    void postEvent(uint32_t code, void *data, unsigned long length);
    static IOReturn gatedScan(OSObject *owner, void *rc, void *, void *, void *);
    static IOReturn gatedSnapBss(OSObject *owner, void *count, void *, void *, void *);

    bool joinActive = false;
    bool nmLinkUp = false;
    bool nmEverJoined = false;
    bool linkDownPending = false;
    uint8_t nmBssid[6] = {};
    uint8_t wantSsidLen = 0;
    uint8_t wantSsid[32] = {};
    uint32_t joinPolls = 0, reannouncePolls = 0;
    uint32_t joinsRequested = 0, joinsOk = 0, joinsFailed = 0, leaves = 0, linkDowns = 0;
    uint32_t beaconReports = 0;
    uint8_t *lqmMsg = nullptr;
    uint32_t lqmTick = 0;
    bool tahoeEvents = true;
    bool useCandidate = true;
    bool wclReadyEnabled = false;
    bool wclReadyPending = false;
    uint32_t wclReadyPosts = 0;
    void postWclReady();
    int32_t lqReported = -3;
    void reportLinkQuality(int32_t lq);
    uint32_t assocTraced = 0, linkStatusTraced = 0, linkStateTraced = 0, bssInfoTraced = 0, extBssTraced = 0, miscTraced = 0;
    struct real88_status *statusBuf = nullptr;
    struct real88_bss_info *curBss = nullptr;
    static const uint32_t kJoinTimeoutPolls = 3000;
    void serviceJoin();
    void finishJoin(bool ok, const uint8_t bssid[6]);
    void postLinkStatus(const uint8_t bssid[6], bool up, uint32_t reason);
    bool currentBss(uint8_t bssid[6]);
    static IOReturn gatedJoin(OSObject *owner, void *params, void *rc, void *, void *);
    static IOReturn gatedDisconnect(OSObject *owner, void *, void *, void *, void *);
    static IOReturn gatedStatus(OSObject *owner, void *, void *, void *, void *);
    static IOReturn gatedFindBss(OSObject *owner, void *bssid, void *found, void *, void *);
    static IOReturn gatedRateInfo(OSObject *owner, void *out, void *, void *, void *);

public:
    void requestWclReady() { if (wclReadyEnabled) __atomic_store_n(&wclReadyPending, true, __ATOMIC_RELEASE); }

private:
    IOWorkLoop *coreLoop = nullptr;
    IOWorkLoop *queued = nullptr;
    IOSkywalkPacketBufferPool *pool = nullptr;
    IOSkywalkTxSubmissionQueue *txSub[kNumTx] = {};
    IOSkywalkTxCompletionQueue *txComp = nullptr;
    IOSkywalkRxCompletionQueue *rxComp = nullptr;
    IOSkywalkRxSubmissionQueue *rxSub = nullptr;
    IOTimerEventSource *dpTimer = nullptr;
    IOLock *lock = nullptr;
    RxFrame *rxRing = nullptr;
    TxItem *txBatch = nullptr;
    IOSkywalkPacket *pendingTx[512] = {};
    uint32_t pendingCount = 0;
    uint32_t rxHead = 0, rxTail = 0;
    uint16_t headroom = 0;
    bool bound = false, dpEnabled = false;
    bool radioUp = false, linkDirty = false, txSpace = false, txPendingFull = false, scanDone = false, joinDone = false;
    uint64_t radioSpeed = 0;
    int scanStatus = 0, joinResult = 0;
    uint32_t scanCount = 0;
    uint8_t joinBssid[6] = {};
    uint32_t ticks = 0;
    uint32_t rxReceived = 0, rxDelivered = 0, rxDropped = 0, rxRingFull = 0, rxOversize = 0, rxPeak = 0;
    uint32_t txSent = 0, txDropped = 0, txStalled = 0, txCompleted = 0;
    uint32_t rxFailTraced = 0;
    bool firstTxTraced = false, firstRxTraced = false, assistsTraced = false, mediaTraced = false;
};
