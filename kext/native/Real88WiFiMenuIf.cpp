/* SPDX-License-Identifier: ISC
 * Real88WiFiMenuIf.cpp - interface lifecycle, Skywalk queues and data path.
 * Adapted from watchthelight-labs/WTLWireless (src/native/WTLWirelessNativeIf.cpp,
 * ISC, Copyright (c) watchthelight) and ga403wm-hackintosh itlmt7925Native
 * (BSD-3-Clause-Clear, Copyright (c) 2026 thanhnndev and contributors).
 * Request handlers are in Real88WiFiMenuReq.cpp. */
#include "Real88WiFiMenuIf.hpp"
#include "Real88WiFiMenu.hpp"
#include "Real88NativeTrace.hpp"
#include <IOKit/IOLib.h>
#include <pexpert/pexpert.h>
#include <IOKit/network/IONetworkMedium.h>
#include <net/ethernet.h>
#include <net/kpi_interface.h>
#include <string.h>
#include <sys/kpi_mbuf.h>

#define super IO80211InfraProtocol
OSDefineMetaClassAndStructors(Real88WiFiMenuIf, IO80211InfraProtocol)

namespace {
// Sizes Apple's PCIe layer uses with its bus-state words at 0: TxSubmission / TxCompletion 0x200, RxSubmission / RxCompletion
// 0x400, one pool of 0x1300 packets of 0x800 bytes.
const uint32_t kTxCapacity = 0x200;
const uint32_t kRxCapacity = 0x400;
const uint32_t kPoolPackets = 0x1300;
const uint32_t kPoolBufferSize = 0x800;

uint32_t txSubmissionAction(OSObject *owner, IOSkywalkTxSubmissionQueue *, IOSkywalkPacket *const *packets, uint32_t count, void *) {
    return ((Real88WiFiMenuIf *)owner)->submitPackets(packets, count);
}
uint32_t rxSubmissionAction(OSObject *, IOSkywalkRxSubmissionQueue *, IOSkywalkPacket *const *, uint32_t, void *) { return 0; }
uint32_t txCompletionAction(OSObject *, IOSkywalkTxCompletionQueue *, IOSkywalkPacket **, uint32_t, void *) { return 0; }
uint32_t rxCompletionAction(OSObject *, IOSkywalkRxCompletionQueue *, IOSkywalkPacket **, uint32_t, void *) { return 0; }

template <typename T>
inline T &field(IOSkywalkEthernetInterface::RegistrationInfo *info, size_t off) { return *(T *)((uint8_t *)info + off); }
inline void rel(OSObject *o) { if (o) o->release(); }
inline uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
} // namespace

// ---- creation and start --------------------------------------------------------------------------------------------------

Real88WiFiMenuIf *Real88WiFiMenuIf::withController(Real88WiFiMenu *controller, uint32_t ifId, uint32_t role) {
    // the steps of Apple's initWithProviderAndParameters: init(), init(provider, address), role, id, attach
    Real88WiFiMenuIf *i = OSTypeAlloc(Real88WiFiMenuIf);
    if (!i) return nullptr;
    if (!i->init()) { i->release(); return nullptr; }
    ether_addr station;
    memcpy(&station, controller->stationAddress(), 6);
    if (!i->IO80211SkywalkInterface::init(controller, &station)) { i->release(); return nullptr; }
    i->setInterfaceRole(role);
    i->setInterfaceId(ifId);
    i->ctl = controller;
    if (!i->attach(controller)) { i->release(); return nullptr; }
    return i;
}

bool Real88WiFiMenuIf::init() {
    if (!super::init()) return false;
    lock = IOLockAlloc();
    bssSnap = (struct real88_bss_info *)IOMalloc(kBssSnap * sizeof(struct real88_bss_info));
    beaconMsg = (uint8_t *)IOMalloc(kBeaconHeader + REAL88_BSS_IE_MAX);
    statusBuf = (struct real88_status *)IOMalloc(sizeof(struct real88_status));
    curBss = (struct real88_bss_info *)IOMalloc(sizeof(struct real88_bss_info));
    lqmMsg = (uint8_t *)IOMalloc(0x1dc);
    uint32_t v = tahoeEvents ? 1u : 0u;
    if (PE_parse_boot_argn("real88wifilqm", &v, sizeof(v))) tahoeEvents = v != 0;
    v = wclReadyEnabled ? 1u : 0u;
    if (PE_parse_boot_argn("real88wclready", &v, sizeof(v))) wclReadyEnabled = v != 0;
    wclReadyPending = wclReadyEnabled;
    v = useCandidate ? 1u : 0u;
    if (PE_parse_boot_argn("real88wificand", &v, sizeof(v))) useCandidate = v != 0;
    return lock != nullptr && bssSnap != nullptr && beaconMsg != nullptr && statusBuf != nullptr && curBss != nullptr && lqmMsg != nullptr;
}

bool Real88WiFiMenuIf::createPoolAndQueues() {
    IOSkywalkPacketBufferPool::PoolOptions po;
    bzero(&po, sizeof(po));
    po.packets0 = po.packets1 = kPoolPackets;
    po.bufferSize = kPoolBufferSize;
    po.one = 1;
    po.flags = 1;
    pool = IOSkywalkPacketBufferPool::withName("Real88WiFiMenuPool", this, 1, &po);
    real88Trace(ctl, "sw:pool=%s", pool ? "ok" : "null");
    if (!pool) return false;
    rxSub = IOSkywalkRxSubmissionQueue::withPool(pool, kRxCapacity, 0, 0, this, rxSubmissionAction, this, 0);
    for (uint32_t i = 0; i < kNumTx; i++) {
        txSub[i] = IOSkywalkTxSubmissionQueue::withPool(pool, kTxCapacity, i, this, txSubmissionAction, this, 0);
        if (!txSub[i]) { real88Trace(ctl, "sw:txSub[%u]=null", i); return false; }
    }
    txComp = IOSkywalkTxCompletionQueue::withPool(pool, kTxCapacity, kNumTx, this, txCompletionAction, this, 0);
    rxComp = IOSkywalkRxCompletionQueue::withPool(pool, kRxCapacity, kNumTx + 1, this, rxCompletionAction, this, 0);
    real88Trace(ctl, "sw:queues rxSub=%d txComp=%d rxComp=%d", rxSub != nullptr, txComp != nullptr, rxComp != nullptr);
    return rxSub && txComp && rxComp;
}

bool Real88WiFiMenuIf::startWithInfo(Real88WiFiMenu *controller, IOSkywalkEthernetInterface::RegistrationInfo *info) {
    ctl = controller;
    ops = controller->coreOps();
    core = controller->coreHandle();
    coreLoop = controller->coreLoop();
    if (coreLoop) coreLoop->retain();
    if (!info || field<uint32_t>(info, 0) != 1 || field<uint32_t>(info, 4) != 0x130 || !ops || !core || !coreLoop) {
        real88Trace(ctl, "sw:bad info or no core");
        return false;
    }
    // Apple's interface start: for role 1, deferBSDAttach(true) before IO80211InfraInterface::start
    if (getInterfaceRole() == 1) {
        IOReturn dr = deferBSDAttach(true);
        real88Trace(ctl, "sw:deferBSDAttach=%x", dr);
    }
    bool sup = super::start(controller);
    real88Trace(ctl, "sw:IO80211InfraInterface::start=%d", sup);
    if (!sup) return false;
    IO80211WorkQueue *wq = getWorkQueue();
    real88Trace(ctl, "sw:getWorkQueue=%s", wq ? "ok" : "null");
    if (!wq) return false;
    if (!createPoolAndQueues()) { destroyPoolAndQueues(); return false; }
    IOSkywalkPacketQueue *queues[kNumTx + 2];
    uint32_t n = 0;
    for (uint32_t i = 0; i < kNumTx; i++) queues[n++] = txSub[i];
    queues[n++] = txComp;
    queues[n++] = rxComp;
    wq->retain();
    queued = wq;
    for (uint32_t i = 0; i < n; i++) {
        IOReturn r = wq->addEventSource(queues[i]);
        if (r != kIOReturnSuccess) {
            real88Trace(ctl, "sw:addEventSource[%u]=%x", i, r);
            destroyPoolAndQueues();
            return false;
        }
    }
    real88Trace(ctl, "sw:addEventSource x%u ok", n);
    rxRing = (RxFrame *)IOMalloc(sizeof(RxFrame) * kRxRing);
    txBatch = (TxItem *)IOMalloc(sizeof(TxItem) * kTxBatch);
    dpTimer = IOTimerEventSource::timerEventSource(this, tick);
    if (!rxRing || !txBatch || !dpTimer || queued->addEventSource(dpTimer) != kIOReturnSuccess) {
        real88Trace(ctl, "sw:timer or ring setup failed");
        destroyPoolAndQueues();
        return false;
    }
    if (!bindCore()) { destroyPoolAndQueues(); return false; }
    headroom = field<uint16_t>(info, 0x3c);
    field<uint32_t>(info, 0x48) -= headroom;
    field<uint32_t>(info, 0x4c) -= headroom;
    IOReturn rr = registerInfraEthernetInterface(info, queues, n, pool, pool);
    real88Trace(ctl, "sw:registerInfraEthernetInterface=%x", rr);
    if (rr != kIOReturnSuccess) { destroyPoolAndQueues(); return false; }
    // Apple's interface start, after a successful registration: registerService(kIOServiceAsynchronous), setRunningState(false)
    if (getInterfaceRole() == 1) {
        registerService(kIOServiceAsynchronous);
        setRunningState(false);
        real88Trace(ctl, "sw:published, running state false");
    }
    dpTimer->setTimeoutMS(10);
    return true;
}

bool Real88WiFiMenuIf::bindCore() {
    struct real88_fe_callbacks cb;
    bzero(&cb, sizeof(cb));
    cb.version = REAL88_CORE_API_V1;
    cb.size = sizeof(cb);
    cb.ctx = this;
    cb.rx = cbRx;
    cb.link = cbLink;
    cb.tx_space = cbTxSpace;
    cb.scan_done = cbScanDone;
    cb.join_result = cbJoinResult;
    if (!ops || !core || !ops->set_callbacks || ops->set_callbacks(core, &cb) != 0) {
        real88Trace(ctl, "dp:core refused the callbacks (another front end?)");
        return false;
    }
    IOLockLock(lock);
    bound = true;
    IOLockUnlock(lock);
    real88Trace(ctl, "dp:bound");
    return true;
}

void Real88WiFiMenuIf::unbindCore() {
    bool was;
    IOLockLock(lock);
    was = bound;
    bound = false;
    IOLockUnlock(lock);
    if (was && ops && core) {
        if (coreLoop && ops->set_enabled) coreLoop->runAction(gatedSetEnabled, this, (void *)0);
        if (ops->set_callbacks) ops->set_callbacks(core, nullptr);
        real88Trace(ctl, "dp:unbound");
    }
}

// Reverse of start; Apple's stop does for each queue: disable, removeEventSource, release.
void Real88WiFiMenuIf::destroyPoolAndQueues() {
    unbindCore();
    dpEnabled = false;
    if (dpTimer) {
        dpTimer->cancelTimeout();
        if (queued) queued->removeEventSource(dpTimer);
        dpTimer->release();
        dpTimer = nullptr;
    }
    while (pendingCount && txComp) {        // give the packets back while the completion queue still exists
        if (txComp->enqueuePackets(pendingTx, 1, 0) != kIOReturnSuccess) break;
        memmove(pendingTx, pendingTx + 1, (--pendingCount) * sizeof(pendingTx[0]));
    }
    if (rxRing) { IOFree(rxRing, sizeof(RxFrame) * kRxRing); rxRing = nullptr; }
    if (txBatch) { IOFree(txBatch, sizeof(TxItem) * kTxBatch); txBatch = nullptr; }
    IOSkywalkPacketQueue *all[kNumTx + 2];
    uint32_t n = 0;
    for (uint32_t i = 0; i < kNumTx; i++) { all[n++] = txSub[i]; txSub[i] = nullptr; }
    all[n++] = txComp;
    all[n++] = rxComp;
    txComp = nullptr;
    rxComp = nullptr;
    for (uint32_t i = 0; i < n; i++) {
        if (!all[i]) continue;
        all[i]->disable();
        if (queued) queued->removeEventSource(all[i]);
        all[i]->release();
    }
    rel(rxSub);     rxSub = nullptr;
    rel(queued);    queued = nullptr;
    rel(pool);      pool = nullptr;
    rel(coreLoop);  coreLoop = nullptr;
}

void Real88WiFiMenuIf::stop(IOService *provider) {
    destroyPoolAndQueues();
    super::stop(provider);
}

void Real88WiFiMenuIf::free() {
    destroyPoolAndQueues();
    if (bssSnap) { IOFree(bssSnap, kBssSnap * sizeof(struct real88_bss_info)); bssSnap = nullptr; }
    if (beaconMsg) { IOFree(beaconMsg, kBeaconHeader + REAL88_BSS_IE_MAX); beaconMsg = nullptr; }
    if (statusBuf) { IOFree(statusBuf, sizeof(struct real88_status)); statusBuf = nullptr; }
    if (curBss) { IOFree(curBss, sizeof(struct real88_bss_info)); curBss = nullptr; }
    if (lqmMsg) { IOFree(lqmMsg, 0x1dc); lqmMsg = nullptr; }
    if (lock) { IOLockFree(lock); lock = nullptr; }
    super::free();
}

// ---- accessors -----------------------------------------------------------------------------------------------------------

CCLogStream *Real88WiFiMenuIf::getLogger() const { return ctl ? ctl->getLogger() : nullptr; }
IO80211Controller *Real88WiFiMenuIf::getController() { return ctl; }
uint32_t Real88WiFiMenuIf::getTxQueueDepth() { return kTxCapacity; }
uint32_t Real88WiFiMenuIf::getRxQueueCapacity() { return kRxCapacity; }
IOSkywalkPacketQueue *Real88WiFiMenuIf::getMultiCastQueue() { return nullptr; }   // optional in Apple's driver; not created
uint16_t Real88WiFiMenuIf::getTxHeadroom() { return headroom; }
IOSkywalkRxCompletionQueue *Real88WiFiMenuIf::getRxCompQueue() { return rxComp; }
IOSkywalkTxCompletionQueue *Real88WiFiMenuIf::getTxCompQueue() { return txComp; }
IOSkywalkTxSubmissionQueue *Real88WiFiMenuIf::getTxSubQueue(apple80211_wme_ac ac) { return (uint32_t)ac < kNumTx ? txSub[(uint32_t)ac] : nullptr; }
IOSkywalkPacketBufferPool *Real88WiFiMenuIf::getTxPacketPool() { return pool; }
IOSkywalkPacketBufferPool *Real88WiFiMenuIf::getRxPacketPool() { return pool; }
uint8_t Real88WiFiMenuIf::getNumTxQueues() { return kNumTx; }

uint32_t Real88WiFiMenuIf::getHardwareAssists() {
    // the core takes complete Ethernet frames; no checksum or segmentation offload
    if (!assistsTraced) { assistsTraced = true; real88Trace(ctl, "if:hardware assists=0"); }
    return 0;
}

// ---- enable / disable -----------------------------------------------------------------------------------------------------

IOReturn Real88WiFiMenuIf::enableDatapath() {
    if (!bound || !dpTimer) return kIOReturnNotReady;
    if (dpEnabled) return kIOReturnSuccess;
    real88Trace(ctl, "dp:enable queues");
    txComp->enable();
    rxComp->enable();
    for (uint32_t i = 0; i < kNumTx; i++) txSub[i]->enable();
    dpEnabled = true;
    setRunningState(true);
    coreLoop->runAction(gatedSetEnabled, this, (void *)1);
    setProperty("Real88NativeDatapath", true);
    dpTimer->setTimeoutMS(kTickMs);
    real88Trace(ctl, "dp:enabled");
    return kIOReturnSuccess;
}

IOReturn Real88WiFiMenuIf::disableDatapath() {
    if (!dpEnabled) return kIOReturnSuccess;
    real88Trace(ctl, "dp:disable queues");
    dpEnabled = false;
    setRunningState(false);
    if (coreLoop && bound) coreLoop->runAction(gatedSetEnabled, this, (void *)0);
    for (uint32_t i = 0; i < kNumTx; i++) if (txSub[i]) txSub[i]->disable();
    // the completion queues stay enabled until every submitted packet has been returned (completeTx on the tick)
    setProperty("Real88NativeDatapath", false);
    return kIOReturnSuccess;
}

IOReturn Real88WiFiMenuIf::enable(uint32_t options) {
    real88Call(ctl, 'E', 1);
    real88Trace(ctl, "if:enable options=%x", options);
    IOReturn result = super::enable(options);
    if (result == kIOReturnSuccess && bound) result = enableDatapath();
    real88Trace(ctl, "if:enable result=%x", result);
    return result;
}

IOReturn Real88WiFiMenuIf::disable(uint32_t options) {
    real88Call(ctl, 'E', 0);
    real88Trace(ctl, "if:disable options=%x", options);
    disableDatapath();
    IOReturn result = super::disable(options);
    real88Trace(ctl, "if:disable result=%x", result);
    return result;
}

void Real88WiFiMenuIf::setInterfaceEnable(bool enabled) {
    real88Trace(ctl, "if:setInterfaceEnable=%u", enabled);
    super::setInterfaceEnable(enabled);
}

IOReturn Real88WiFiMenuIf::newUserClient(task_t task, void *securityID, uint32_t type, OSDictionary *properties, IOUserClient **handler) {
    real88Call(ctl, 'W', type);
    return super::newUserClient(task, securityID, type, properties, handler);
}

IOReturn Real88WiFiMenuIf::processBSDCommand(__ifnet *netif, uint32_t command, void *data) {
    real88Call(ctl, 'B', command);
    if (netif && !bsdIf) { bsdIf = netif; real88Trace(ctl, "if:bsd interface seen (command %x)", command); }
    bool media = command == 0xc02c6938 || command == 0xc0286938;   // SIOCGIFXMEDIA / SIOCGIFMEDIA
    IOReturn result = super::processBSDCommand(netif, command, data);
    if (media && !mediaTraced) { mediaTraced = true; real88Trace(ctl, "if:first media query result=%x", result); }
    if (command == 0x8020693c && netif) followAddress();   // SIOCSIFLLADDR
    return result;
}

// Keep the firmware port MAC equal to the BSD interface's link-layer address.
// macOS may assign a locally-administered address without going through slot 470.
void Real88WiFiMenuIf::followAddress() {
    if (!bsdIf || !ops || !ops->set_mac || !coreLoop) return;
    uint8_t m[6];
    if (ifnet_lladdr_copy_bytes((ifnet_t)bsdIf, m, sizeof(m)) != 0) return;
    if ((m[0] & 1) || !(m[0] | m[1] | m[2] | m[3] | m[4] | m[5])) return;
    if (!memcmp(m, followedMac, 6)) {
        if (!followTries || followTries >= 6 || ++followWait < 4) return;
    } else {
        followTries = 0;
    }
    followWait = 0;
    int rc = -2;
    if (coreLoop->runAction(gatedSetMac, this, m, &rc) != kIOReturnSuccess) rc = -2;
    real88Trace(ctl, "if:follow lladdr %02x:%02x:%02x:%02x:%02x:%02x -> %d", m[0], m[1], m[2], m[3], m[4], m[5], rc);
    if (rc == 0) {
        memcpy(followedMac, m, 6);
        memcpy(curMac, m, 6);
        macFollows++;
        followTries = 0;
    } else {
        macFollowFails++;
        followTries++;
        memcpy(followedMac, m, 6);
    }
    char s[80];
    snprintf(s, sizeof(s), "follows %u failed %u last rc %d tries %u", macFollows, macFollowFails, rc, followTries);
    setProperty("Real88NativeMacFollow", s);
}

// ---- core callbacks (core gate held) ---------------------------------------------------------------------------------------

void Real88WiFiMenuIf::cbRx(void *ctx, const uint8_t *frame, uint32_t len) {
    Real88WiFiMenuIf *i = (Real88WiFiMenuIf *)ctx;
    if (!i || !frame) return;
    IOLockLock(i->lock);
    uint32_t next = (i->rxHead + 1) % kRxRing;
    if (!i->rxRing || len < 14 || len > sizeof(RxFrame::bytes)) { i->rxDropped++; i->rxOversize++; }
    else if (next == i->rxTail) { i->rxDropped++; i->rxRingFull++; }
    else {
        RxFrame &f = i->rxRing[i->rxHead];
        f.length = len;
        memcpy(f.bytes, frame, len);
        i->rxHead = next;
        i->rxReceived++;
        uint32_t depth = (next + kRxRing - i->rxTail) % kRxRing;
        if (depth > i->rxPeak) i->rxPeak = depth;
    }
    IOLockUnlock(i->lock);
}

void Real88WiFiMenuIf::cbLink(void *ctx, int up, uint64_t speed) {
    Real88WiFiMenuIf *i = (Real88WiFiMenuIf *)ctx;
    IOLockLock(i->lock);
    i->radioUp = up != 0;
    i->radioSpeed = speed;
    i->linkDirty = true;
    if (!up && i->nmLinkUp) i->linkDownPending = true;   // serviceJoin tells the Family (0xd8 down) from the tick
    IOLockUnlock(i->lock);
}

void Real88WiFiMenuIf::cbTxSpace(void *ctx) {
    Real88WiFiMenuIf *i = (Real88WiFiMenuIf *)ctx;
    IOLockLock(i->lock);
    i->txSpace = true;
    IOLockUnlock(i->lock);
}

void Real88WiFiMenuIf::cbScanDone(void *ctx, int status, uint32_t count) {
    Real88WiFiMenuIf *i = (Real88WiFiMenuIf *)ctx;
    IOLockLock(i->lock);
    i->scanDone = true;
    i->scanStatus = status;
    i->scanCount = count;
    IOLockUnlock(i->lock);
}

void Real88WiFiMenuIf::cbJoinResult(void *ctx, int result, const uint8_t bssid[6]) {
    Real88WiFiMenuIf *i = (Real88WiFiMenuIf *)ctx;
    IOLockLock(i->lock);
    i->joinDone = true;
    i->joinResult = result;
    if (bssid) memcpy(i->joinBssid, bssid, 6);
    IOLockUnlock(i->lock);
}

// ---- gated calls into the core ----------------------------------------------------------------------------------------------

IOReturn Real88WiFiMenuIf::gatedSetEnabled(OSObject *owner, void *arg, void *, void *, void *) {
    Real88WiFiMenuIf *i = (Real88WiFiMenuIf *)owner;
    if (!i || !i->ops || !i->core || !i->ops->set_enabled) return kIOReturnNotReady;
    return i->ops->set_enabled(i->core, arg != nullptr) == 0 ? kIOReturnSuccess : kIOReturnError;
}

IOReturn Real88WiFiMenuIf::gatedTx(OSObject *owner, void *arg, void *, void *, void *) {
    Real88WiFiMenuIf *i = (Real88WiFiMenuIf *)owner;
    uint32_t n = (uint32_t)(uintptr_t)arg;
    for (uint32_t k = 0; k < n; k++) {
        TxItem &t = i->txBatch[k];
        t.result = (i->ops && i->core && i->ops->tx_frame) ? i->ops->tx_frame(i->core, t.bytes, t.length) : REAL88_TX_DROPPED;
        if (t.result == REAL88_TX_STALL) {
            for (uint32_t j = k + 1; j < n; j++) i->txBatch[j].result = REAL88_TX_STALL;
            break;
        }
    }
    return kIOReturnSuccess;
}

// ---- data path ----------------------------------------------------------------------------------------------------------------

// Tx submission dequeue (work queue). Returns how many packets were consumed; a stalled frame and everything after it stay in
// the queue and are asked for again once the core reports space.
uint32_t Real88WiFiMenuIf::submitPackets(IOSkywalkPacket *const *packets, uint32_t count) {
    if (!dpEnabled || !bound || !packets || !txBatch) return 0;
    bool up;
    IOLockLock(lock);
    up = radioUp;
    IOLockUnlock(lock);
    if (!up) { txStalled++; return 0; }
    uint32_t n = 0;
    if (pendingCount + 1 > 512) { txPendingFull = true; return 0; }
    for (; n < count && n < kTxBatch && pendingCount + n < 512; n++) {
        IOSkywalkPacket *p = packets[n];
        TxItem &t = txBatch[n];
        t.bytes = nullptr;
        t.length = 0;
        t.result = REAL88_TX_DROPPED;
        if (!p) break;
        bool single = p->getPacketBufferCount() == 1;
        uint32_t len = p->getDataLength(), size = single ? p->getBufferSize() : 0;
        uint16_t offset = single ? p->getDataOffset() : 0;
        const uint8_t *base = single ? (const uint8_t *)p->getDataVirtualAddress() : nullptr;
        if (base && len >= 14 && len <= 1514 && offset <= size && len <= size - offset) {
            t.bytes = base + offset;
            t.length = len;
        }
    }
    if (!n) return 0;
    if (!firstTxTraced) { firstTxTraced = true; real88Trace(ctl, "dp:first TX batch %u", n); }
    coreLoop->runAction(gatedTx, this, (void *)(uintptr_t)n);
    uint32_t used = 0;
    for (; used < n; used++) {
        TxItem &t = txBatch[used];
        if (t.result == REAL88_TX_STALL) { txStalled++; break; }
        if (t.result == REAL88_TX_OK) txSent++; else txDropped++;
        pendingTx[pendingCount++] = packets[used];     // completed on the next tick, after the queue recorded the consumption
    }
    if (used == n && n < count && pendingCount >= 512) txPendingFull = true;
    return used;
}

// 0.4.11: one shift at the end instead of a memmove per packet
void Real88WiFiMenuIf::completeTx() {
    uint32_t done = 0;
    while (done < pendingCount && txComp) {
        if (txComp->enqueuePackets(&pendingTx[done], 1, 0) != kIOReturnSuccess) break;
        done++;
    }
    if (!done) return;
    pendingCount -= done;
    if (pendingCount) memmove(pendingTx, pendingTx + done, pendingCount * sizeof(pendingTx[0]));
    txCompleted += done;
}

// 0.4.11: the Tx queues restart on the tick after the core frees a slot (or completions free pending room), not on the
// 10 ms control poll; the 10 ms wait capped upload near 190 Mbit/s (128 frames per poll)
void Real88WiFiMenuIf::restartTx() {
    bool space;
    IOLockLock(lock);
    space = txSpace;
    txSpace = false;
    IOLockUnlock(lock);
    if (txPendingFull && pendingCount < 512 - kTxBatch) { txPendingFull = false; space = true; }
    if (space && dpEnabled)
        for (uint32_t i = 0; i < kNumTx; i++) txSub[i]->requestDequeue(nullptr, 1);
}

// Ring -> pool packets -> Rx completion queue. Allocation acquires a handle; prepareWithQueue materialises the buffer for the
// copy; the enqueue finalises the packet for the stack.
void Real88WiFiMenuIf::drainRx() {
    for (uint32_t batch = 0; batch < kRxBatch; batch++) {
        RxFrame f;
        IOLockLock(lock);
        bool ready = rxHead != rxTail;
        if (ready) { f = rxRing[rxTail]; rxTail = (rxTail + 1) % kRxRing; }
        IOLockUnlock(lock);
        if (!ready) break;
        IOSkywalkPacket *p = nullptr;
        IOReturn r = pool->allocatePacket(1, &p, 1);
        const char *step = "allocate";
        if (r == kIOReturnSuccess && p) {
            step = "prepare";
            r = p->prepareWithQueue(nullptr, 0, 0);
            void *data = r == kIOReturnSuccess && p->getPacketBufferCount() == 1 ? p->getDataVirtualAddress() : nullptr;
            if (r == kIOReturnSuccess) { step = "buffer"; if (!data || p->getBufferSize() < f.length) r = kIOReturnNoSpace; }
            if (r == kIOReturnSuccess) {
                memcpy(data, f.bytes, f.length);
                step = "length";
                r = p->setDataOffsetAndLength(0, f.length);
            }
            if (r == kIOReturnSuccess) {
                step = "metadata";
                IOSkywalkNetworkPacket *np = static_cast<IOSkywalkNetworkPacket *>(p);
                uint32_t l2 = 14;
                uint16_t type = rd16(f.bytes + 12);
                for (uint32_t tag = 0; tag < 2 && (type == 0x8100 || type == 0x88a8); tag++) {
                    if (f.length < l2 + 4) { r = kIOReturnBadArgument; break; }
                    type = rd16(f.bytes + l2 + 2);
                    l2 += 4;
                }
                bool broadcast = true;
                for (uint32_t b = 0; b < 6; b++) if (f.bytes[b] != 0xff) broadcast = false;
                if (r == kIOReturnSuccess) r = np->setHeadroom(0);
                if (r == kIOReturnSuccess) r = np->setLinkHeaderLength((uint8_t)l2);
                // the setters set the flag whatever the argument: call them only when the flag is true
                if (r == kIOReturnSuccess && broadcast) r = np->setIsLinkBroadcast(true);
                else if (r == kIOReturnSuccess && (f.bytes[0] & 1)) r = np->setIsLinkMulticast(true);
                if (r == kIOReturnSuccess) r = np->setRxChecksumInfo(0, 0);   // no hardware validation claimed
            }
            if (r == kIOReturnSuccess) { step = "enqueue"; r = rxComp->enqueuePackets(&p, 1, 0); }
            if (r != kIOReturnSuccess) pool->deallocatePacket(p);
        }
        if (r == kIOReturnSuccess && p) {
            if (++rxDelivered == 1) real88Trace(ctl, "dp:first RX delivered");
        } else {
            IOLockLock(lock);
            rxDropped++;
            IOLockUnlock(lock);
            if (rxFailTraced++ < 8) real88Trace(ctl, "dp:RX failed step=%s rc=%x len=%u", step, r, f.length);
        }
    }
}

bool Real88WiFiMenuIf::linkUp() const {
    bool up;
    IOLockLock(lock);
    up = radioUp;
    IOLockUnlock(lock);
    return up;
}

// Every 10 ms on the work queue: apply what the core flagged. The link state reaches the Family here (setLinkState) and the
// BSD layer through the controller's setLinkStatus. Scan and join events are stage C / D work (Real88WiFiMenuReq.cpp).
void Real88WiFiMenuIf::pollControl() {
    bool dirty, up;
    uint64_t speed;
    IOLockLock(lock);
    dirty = linkDirty;
    linkDirty = false;
    up = radioUp;
    speed = radioSpeed;
    if (dirty && up) txSpace = true;     // frames refused while the link was down are asked for again
    IOLockUnlock(lock);
    // take the request only once the data path is up; a request made while it is down waits for the next poll
    if (dpEnabled && __atomic_exchange_n(&wclReadyPending, false, __ATOMIC_ACQ_REL)) postWclReady();
    if (dirty && ctl) {
        ctl->setLinkStatus(kIONetworkLinkValid | (up ? kIONetworkLinkActive : 0), up ? ctl->getSelectedMedium() : nullptr, up ? speed : 0);
        bool ok = IO80211InfraInterface::setLinkState((IO80211LinkState)(up ? 2 : 1), 0, false, 0, 0);
        real88Trace(ctl, "dp:link=%u family=%u state=%u", up, ok, IO80211InfraInterface::linkState());
        setProperty("Real88NativeRadioLink", up);
    }
}

void Real88WiFiMenuIf::tick(OSObject *owner, IOTimerEventSource *) {
    Real88WiFiMenuIf *i = (Real88WiFiMenuIf *)owner;
    if (!i->bound || !i->dpTimer) return;
    i->completeTx();
    if (i->dpEnabled) i->drainRx();
    if ((++i->ticks % (10 / kTickMs)) == 0) i->pollControl();
    i->restartTx();
    if ((i->ticks % (10 / kTickMs)) == 0) i->serviceScan();
    if ((i->ticks % (10 / kTickMs)) == 0) i->serviceJoin();
    if ((i->ticks % 250) == 0) i->followAddress();   // twice a second
    if ((i->ticks % 500) == 0) {                 // once a second at the 2 ms tick
        uint32_t received, dropped, full, oversize, peak;
        IOLockLock(i->lock);
        received = i->rxReceived; dropped = i->rxDropped; full = i->rxRingFull; oversize = i->rxOversize; peak = i->rxPeak;
        IOLockUnlock(i->lock);
        char s[160];
        snprintf(s, sizeof(s), "rx %u delivered %u dropped %u ringfull %u oversize %u peak %u", received, i->rxDelivered, dropped, full, oversize, peak);
        i->setProperty("Real88NativeRx", s);
        snprintf(s, sizeof(s), "tx %u dropped %u stalled %u completed %u pending %u", i->txSent, i->txDropped, i->txStalled, i->txCompleted, i->pendingCount);
        i->setProperty("Real88NativeTx", s);
    }
    i->dpTimer->setTimeoutMS(i->dpEnabled ? kTickMs : 10);
}
