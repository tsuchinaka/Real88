/* SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause
 * RTW88PCIDevice.hpp — IOEthernetController subclass for PCIe rtw88 chips.
 *
 * Approach mirrors itlwm: present a transparent Ethernet interface to macOS
 * while doing 802.11 management internally.  The 802.11 state machine lives
 * in RTW88IEEE80211; this class handles IOKit life-cycle and the Ethernet
 * framing visible to macOS network stack.
 */
#pragma once

#include "RTW88IEEE80211.hpp"  /* para RTW88RxDelegate */
#include "Real88CoreApi.h"
#include <IOKit/IOLocks.h>

/* Pull in mbuf_t and related kernel types before any IOKit network headers */
#include <sys/kernel_types.h>

#include <IOKit/network/IOEthernetController.h>
#include <IOKit/network/IOEthernetInterface.h>
#include <IOKit/network/IOGatedOutputQueue.h>
#include <IOKit/network/IOMbufMemoryCursor.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOCommandGate.h>

/* Forward declarations */
class RTW88IEEE80211;
class RTW88UserClient;

/* RTW88PCIDevice --------------------------------------------------------- */
class RTW88PCIDevice : public IOEthernetController, public RTW88RxDelegate, public RTW88HwOps, public RTW88EventDelegate {
    OSDeclareDefaultStructors(RTW88PCIDevice)

    friend class RTW88UserClient;
    friend class RTW88IEEE80211;

public:
    /* IOService */
    bool     init(OSDictionary *props) override;
    bool     start(IOService *provider) override;
    void     stop(IOService *provider) override;
    void     free() override;
    IOReturn powerStateWillChangeTo(IOPMPowerFlags flags, unsigned long state,
                                     IOService *actor) override;

    /* IONetworkController */
    bool createWorkLoop() override;
    IOWorkLoop *getWorkLoop() const override;
    const OSString *newVendorString() const override;
    const OSString *newModelString() const override;
    IOReturn enable(IONetworkInterface *iface) override;
    IOReturn disable(IONetworkInterface *iface) override;
    IOReturn setMaxPacketSize(UInt32 maxSize) override;
    IOReturn getMaxPacketSize(UInt32 *maxSize) const override;
    IOReturn selectMedium(const IONetworkMedium *medium) override;
    bool     configureInterface(IONetworkInterface *iface) override;
    UInt32   outputPacket(mbuf_t m, void *param) override;
    /* Provide a gated output queue so outputPacket() is serialized through the
     * work loop.  Without this the stack calls outputPacket() concurrently,
     * racing rtw_pci_tx_write_data's BD fill (which reads ring->r.wp before the
     * irq_lock) and leaving a zeroed descriptor that stalls the TX DMA engine. */
    IOOutputQueue *createOutputQueue() override;

    /* IOEthernetController */
    IOReturn getHardwareAddress(IOEthernetAddress *addr) override;
    IOReturn setHardwareAddress(const IOEthernetAddress *addr) override;
    IOReturn setMulticastMode(bool active) override;
    IOReturn setMulticastList(IOEthernetAddress *addrs, UInt32 count) override;
    IOReturn setPromiscuousMode(bool active) override;
    IOReturn getPacketFilters(const OSSymbol *group, UInt32 *filters) const override;

    /* IOUserClient creation */
    IOReturn newUserClient(task_t owningTask, void *securityID,
                           UInt32 type, OSDictionary *properties,
                           IOUserClient **handler) override;

    /* Called from interrupt handler */
    void handleInterrupt(IOInterruptEventSource *src, int count);

    /* Resume a flow-control-stalled output queue once the IRQ bottom-half has
     * freed BE ring slots.  Called via a C trampoline from the compat layer. */
    void resumeTxIfStalled() override;

    /* Called from RTW88IEEE80211 to deliver RX frames to macOS */
    void injectRxFrame(mbuf_t m) override;

    /* RTW88EventDelegate (scan done / association / deauth). */
    void rtw88Event(RTW88Event ev, void *data) override;

    /* Platform function endpoint used by Real88WiFiMenu.kext: returns the
     * plain-C ops table (Real88CoreApi.h) and accepts claim/decline calls. */
    IOReturn callPlatformFunction(const OSSymbol *functionName, bool waitForFunction,
                                  void *p1, void *p2, void *p3, void *p4) override;
    using IOService::callPlatformFunction;
    /* The workloop the RX/interrupt path runs on. RTW88IEEE80211 attaches its
     * RX reorder flush timer here so all frame delivery is serialized on one
     * thread (injectRxFrame's queue+flush is not safe against concurrent
     * callers). */
    IOWorkLoop *getRxWorkLoop() override { return _workLoop; }
    using IOEthernetController::setLinkStatus;  /* evita ocultar las otras sobrecargas heredadas */
    void setLinkStatus(UInt32 status) override;
    /* Allocate an input mbuf via the IONetworkController allocator (sets
     * m_len and pkthdr.len consistently — required for inputPacket). */
    mbuf_t allocateInputPacket(uint32_t len) override;

    /* DMA helpers — used by Linux compat dma_alloc_coherent */
    void *allocCoherent(size_t size, IOPhysicalAddress *phys) override;
    void  freeCoherent(size_t size, void *virt, IOPhysicalAddress phys) override;
    void  freeCoherentByPhys(IOPhysicalAddress phys) override;
    /* Bounce buffer helpers for dma_map_single / dma_sync_single_for_cpu */
    void  setBounceOrigVA(IOPhysicalAddress phys, void *orig_va) override;
    void  syncBounceForCpu(IOPhysicalAddress dma, size_t size) override;

    /* PCI config space — used by Linux compat pci_read/write_config_* */
    UInt8  pciReadByte(int offset) override;
    UInt16 pciReadWord(int offset) override;
    UInt32 pciReadDword(int offset) override;
    void   pciWriteByte(int offset, UInt8 val) override;
    void   pciWriteWord(int offset, UInt16 val) override;
    void   pciWriteDword(int offset, UInt32 val) override;
    int    pciFindCapability(int cap) override;

    /* 802.11 state machine accessors */
    RTW88IEEE80211 *get80211() { return _ieee80211; }

    /* MMIO base — used by compat ioremap shim */
    volatile void *mmioBase() const override { return _mmioBase; }

private:
    bool     attachDevice();
    bool     setupInterrupt();
    bool     setupDMA();
    void     teardown();
    const char *chipDisplayName() const;
    void     publishHardwareIdentity();

    bool     setupMediumDict();
    void     addMedium(OSDictionary *mediums, IOMediumType type, UInt64 speed);

    static void interruptOccurred(OSObject *owner,
                                   IOInterruptEventSource *src, int count);

    void debugTimerFired(IOTimerEventSource *src);
    bool attachEthernetNow();
    static void fallbackTimerFired(OSObject *owner, IOTimerEventSource *src);
    void notifyNativeLink(bool up, uint64_t speed);
    void notifyNativeTxSpace();
    void notifyNativeScanDone(bool aborted);
    void notifyNativeJoinResult(int result, const uint8_t bssid[6]);

    static int coreSetCallbacks(void *core, const struct real88_fe_callbacks *cb);
    static int coreTxFrame(void *core, const uint8_t *frame, uint32_t len);
    static int coreSetEnabled(void *core, int enabled);
    static int coreGetMac(void *core, uint8_t mac[6]);
    static int coreGetLinkInfo(void *core, struct real88_link_info *out);
    static int coreScan(void *core);
    static int coreGetBss(void *core, uint32_t index, struct real88_bss_info *out);
    static int coreJoin(void *core, const struct real88_join_params *p);
    static int coreDisconnect(void *core);
    static int coreGetStatus(void *core, struct real88_status *out);
    static int coreGetLinkChan(void *core, struct real88_chan *out);
    static int coreGetRateInfo(void *core, struct real88_rate_info *out);
    static int coreGetChannels(void *core, struct real88_chan *out, uint32_t max, uint32_t *count);
    static int coreSetCountry(void *core, const char cc[2]);
    static int coreSetMac(void *core, const uint8_t mac[6]);

    IOPCIDevice            *_pciDev       = nullptr;
    IOMemoryMap            *_mmioMap      = nullptr;
    volatile void          *_mmioBase     = nullptr;
    IOWorkLoop             *_workLoop     = nullptr;
    IOCommandGate          *_cmdGate      = nullptr;
    IOInterruptEventSource *_intrSrc      = nullptr;
    IOTimerEventSource     *_debugTimer   = nullptr;
    IOTimerEventSource     *_fallbackTimer = nullptr;
    IOEthernetInterface    *_iface        = nullptr;
    IOGatedOutputQueue     *_txQueue      = nullptr;

    RTW88IEEE80211         *_ieee80211    = nullptr;
    RTW88UserClient        *_userClient   = nullptr;

    IOEthernetAddress       _macAddr;
    bool                    _enabled      = false;
    bool                    _initialized  = false;
    bool                    _linkUp       = false;
    bool                    _nativeClaimed = false;
    bool                    _fallbackAttached = false;
    IOLock                 *_apiLock      = nullptr;
    struct real88_fe_callbacks _apiCb     = {};
    bool                    _hasApiCb     = false;
    static const struct real88_core_ops sCoreOps;

    /* TX flow control: set when outputPacket() stalls the gated queue because
     * the BE ring is nearly full; cleared when the IRQ completion path frees
     * slots and resumes the queue.  See createOutputQueue()/outputPacket(). */
    volatile bool           _txStalled    = false;

    /* Linked-list of allocated DMA buffers for cleanup */
    struct DMAEntry {
        IOBufferMemoryDescriptor *desc;
        void    *virt;        /* kernel VA of the bounce/coherent buffer */
        IOPhysicalAddress phys;
        size_t   size;
        void    *orig_va;     /* original CPU VA for bounce mappings (NULL=coherent) */
        DMAEntry *next;
    };
    DMAEntry *_dmaList        = nullptr;
    IOSimpleLock *_dmaLock    = nullptr;

    /* Entries whose desc->complete()/release() was deferred because
     * preemption was disabled at free time (TX-completion interrupt path).
     * Drained by drainPendingFree() from preemption-enabled contexts. */
    DMAEntry     *_dmaPendingFree    = nullptr;
    IOSimpleLock *_pendingFreeLock   = nullptr;
    void          drainPendingFree();

    /* Back-pointer passed to compat layer */
    struct pci_dev *_compatPciDev = nullptr;
};
