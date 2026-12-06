// SPDX-License-Identifier: GPL-3.0-only
// Real88BLE — Lilu plugin enabling BLE Extended Advertising and multi-set
// Random Address sequencing for Realtek RTL8822CE on macOS Sequoia (15.x).
//
// Daemon page hook & APFS verification rescue model follow BTLEAdvFixup / BlueToolFixup
// (GPL-3.0-only). Only modifies /usr/sbin/bluetoothd pages in RAM and Realtek USB BT HCI
// commands on the fly; nothing on the sealed system volume changes.

#include <Headers/kern_api.hpp>
#include <Headers/kern_user.hpp>
#include <Headers/kern_util.hpp>
#include <Headers/plugin_start.hpp>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/usb/IOUSBHostDevice.h>
#include <kern/thread_call.h>
#include <mach/mach_time.h>
#include <sys/vnode.h>

#include "Real88BLEModel.hpp"
#include "Real88BLEHci.hpp"
#include "Real88BLEDaemonPatches.hpp"
#include "Real88BLEVerify.hpp"

// Note: _cs_validate_page hook patches /usr/sbin/bluetoothd in RAM as pages validate.
static mach_vm_address_t orig_cs_validate {};
static mach_vm_address_t orig_apfs_verify {};
static mach_vm_address_t orig_device_request {};
static mach_vm_address_t orig_pipe_io {};
static mach_vm_address_t orig_init_pipe {};
static mach_vm_address_t orig_init_pipe_config {};

static bool patchScanning = true;
static bool patchDupFilter = false;
static bool patchLocalKeys = false;
static bool patchIrkList = false;
static bool forceOwnPublic = false;
static bool apfsHookWanted = true;
static bool keepSymbols = false;

static R88BLE::PatchedPages *patchedPages {};
static uint8_t *pageScratch {};
static IOLock *pagesLock {};
static vnode_t bluetoothdVnode {};
static uint32_t bluetoothdVid {};
static thread_call_t publishCall {};
static mach_vm_address_t apfsVerifyAddress {};

static uint32_t daemonPatchHits {};
static uint32_t corePatchHits {};
static uint32_t revalidations {};
static uint32_t verifyRescues {};
static uint32_t verifyRescueFailures {};
static uint32_t localKeysPages {};
static uint32_t irkPages {};

static R88BLE::HciState hciState {};
static IOLock *hciLock {};
static void *hciOwner {};
static constexpr uint32_t kExtraTimeoutMS = 1000U;

static IOSimpleLock *irkLock {};
static void *interruptPipe {};
static constexpr uint8_t kIrkMarkerQueueCap = 16U;
static uint8_t irkMarkerQueue[kIrkMarkerQueueCap] {};
static uint8_t irkMarkerHead {};
static uint8_t irkMarkerCount {};
static uint64_t irkMarkerSinceNs {};
static bool irkResolutionOn {};
static int32_t irkLastAddStatus = -1;
static int32_t irkLastResolutionStatus = -1;
static constexpr uint64_t kIrkMarkerExpiryNs = 2000000000ULL;

static int32_t advInjPending {};
static int32_t maskInjPending {};

static uint32_t commandsSeen {}, extraCommands {}, extraFailures {}, setAddresses {}, enableAddresses {};
static uint32_t rotatedRefreshes {}, eventMaskUpdates {}, pipeEventsSeen {}, nopRewrites {}, ownConnRewrites {};
static uint32_t irkAdds {}, irkRemoves {}, irkClears {}, irkUnknown {}, irkSendFailures {}, irkMarkers {}, irkMarkersRewritten {};

static uint32_t bumpCounter(uint32_t &c) {
    return __atomic_add_fetch(&c, 1, __ATOMIC_RELAXED);
}

static bool decIfPositive(int32_t *counter) {
    int32_t cur = __atomic_load_n(counter, __ATOMIC_ACQUIRE);
    while (cur > 0) {
        if (__atomic_compare_exchange_n(counter, &cur, cur - 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            return true;
    }
    return false;
}

static void noteRoot(const char *key, uint32_t value) {
    if (auto *root = IORegistryEntry::getRegistryRoot()) {
        root->setProperty(key, value, 32);
    }
}

static void noteRootStr(const char *key, const char *value) {
    if (!value) return;
    if (auto *root = IORegistryEntry::getRegistryRoot()) {
        root->setProperty(key, value);
    }
}

static uint64_t nowNs() {
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns;
}

static const uint8_t *readRunningKC(void *, uint64_t addr, uint64_t) {
    return reinterpret_cast<const uint8_t *>(addr);
}

static void findApfsVerify() {
    uint32_t result = R88BLE::KcNoHeader;
    if (auto *kc = MachInfo::create()) {
        const mach_vm_address_t base = kc->findKernelBase();
        MachInfo::deleter(kc);
        uint64_t value = 0;
        if (base) {
            result = R88BLE::kcFindSymbol(nullptr, readRunningKC, base,
                                             "com.apple.filesystems.apfs", "_apfs_vnop_verify", value);
        }
        if (result == R88BLE::KcFound) {
            apfsVerifyAddress = value;
        }
    }
    if (result != R88BLE::KcFound) {
        SYSLOG("real88ble", "early _apfs_vnop_verify lookup missed (%u)", result);
    }
    noteRoot("Real88BLEVerifyLookup", result);
}

static void publishVerifyTelemetry(thread_call_param_t, thread_call_param_t) {
    uint32_t count = 0;
    uint32_t full = 0;
    if (pagesLock && patchedPages) {
        IOLockLock(pagesLock);
        count = static_cast<uint32_t>(patchedPages->count);
        full = patchedPages->full;
        IOLockUnlock(pagesLock);
    }
    noteRoot("Real88BLEPatchedPages", count);
    noteRoot("Real88BLEPatchedPagesFull", full);
    noteRoot("Real88BLEDaemonHits", __atomic_load_n(&daemonPatchHits, __ATOMIC_RELAXED));
    noteRoot("Real88BLECoreHits", __atomic_load_n(&corePatchHits, __ATOMIC_RELAXED));
    noteRoot("Real88BLEVerifyRescues", __atomic_load_n(&verifyRescues, __ATOMIC_RELAXED));
    noteRoot("Real88BLEVerifyRevalidations", __atomic_load_n(&revalidations, __ATOMIC_RELAXED));
    noteRoot("Real88BLEVerifyRescueFailures", __atomic_load_n(&verifyRescueFailures, __ATOMIC_RELAXED));
    if (patchLocalKeys) {
        noteRoot("Real88BLELocalKeysPages", __atomic_load_n(&localKeysPages, __ATOMIC_RELAXED));
    }
    if (patchIrkList) {
        noteRoot("Real88BLEIrkPages", __atomic_load_n(&irkPages, __ATOMIC_RELAXED));
        noteRoot("Real88BLEIrkLastAddStatus", static_cast<uint32_t>(__atomic_load_n(&irkLastAddStatus, __ATOMIC_RELAXED)));
        noteRoot("Real88BLEIrkResolutionStatus", static_cast<uint32_t>(__atomic_load_n(&irkLastResolutionStatus, __ATOMIC_RELAXED)));
    }
    noteRoot("Real88BLEPipeEventsSeen", __atomic_load_n(&pipeEventsSeen, __ATOMIC_RELAXED));
    noteRoot("Real88BLENopRewrites", __atomic_load_n(&nopRewrites, __ATOMIC_RELAXED));
}

static void patched_cs_validate_page(vnode_t vp, memory_object_t pager, memory_object_offset_t page_offset,
                                     const void *data, int *validated_p, int *tainted_p, int *nx_p) {
    char path[PATH_MAX];
    int pathlen = PATH_MAX;
    if (!vp || vn_getpath(vp, path, &pathlen) != 0 || LIKELY(strcmp(path, "/usr/sbin/bluetoothd") != 0)) {
        FunctionCast(patched_cs_validate_page, orig_cs_validate)(vp, pager, page_offset, data, validated_p, tainted_p, nx_p);
        return;
    }

    const bool keep = data && patchedPages && pageScratch && pagesLock;
    const R88BLE::PatchedPage *again = nullptr;
    if (keep) {
        IOLockLock(pagesLock);
        if (bluetoothdVnode == vp && bluetoothdVid == vnode_vid(vp)) {
            again = R88BLE::patchedPageAt(*patchedPages, page_offset, static_cast<const uint8_t *>(data));
        }
        if (again) {
            lilu_os_memcpy(const_cast<void *>(data), again->original, PAGE_SIZE);
            bumpCounter(revalidations);
        }
        lilu_os_memcpy(pageScratch, data, PAGE_SIZE);
    }

    FunctionCast(patched_cs_validate_page, orig_cs_validate)(vp, pager, page_offset, data, validated_p, tainted_p, nx_p);

    if (data) {
        for (const auto &p : R88BLE::kSequoiaPatches) {
            if (p.kind == R88BLE::PatchKind::Scanning && !patchScanning) continue;
            if (p.kind == R88BLE::PatchKind::DupFilter && !patchDupFilter) continue;
            if (p.kind == R88BLE::PatchKind::LocalKeys && !patchLocalKeys) continue;
            if (p.kind == R88BLE::PatchKind::IrkList && !patchIrkList) continue;

            if (KernelPatcher::findAndReplace(const_cast<void *>(data), PAGE_SIZE, p.find, p.size, p.replace, p.size)) {
                bumpCounter(daemonPatchHits);
                if (p.kind == R88BLE::PatchKind::Core) bumpCounter(corePatchHits);
                if (p.kind == R88BLE::PatchKind::LocalKeys) bumpCounter(localKeysPages);
                if (p.kind == R88BLE::PatchKind::IrkList) bumpCounter(irkPages);
            }
        }
    }

    if (!keep)
        return;

    if (again && validated_p && *validated_p && !(tainted_p && *tainted_p)) {
        lilu_os_memcpy(const_cast<void *>(data), again->patched, PAGE_SIZE);
    }

    const uint32_t vid = vnode_vid(vp);
    if (bluetoothdVnode != vp || bluetoothdVid != vid) {
        patchedPages->count = 0;
        bluetoothdVnode = vp;
        bluetoothdVid = vid;
    }

    const bool added = R88BLE::recordPatchedPage(*patchedPages, page_offset, pageScratch, static_cast<const uint8_t *>(data));
    IOLockUnlock(pagesLock);
    if (added && publishCall) {
        thread_call_enter(publishCall);
    }
}

struct VerifyArgs {
    void *desc;
    vnode_t vp;
    off_t foffset;
    uint8_t *buf;
    size_t bufsize;
    size_t *verifyBlockSize;
    void **verifyContext;
    int flags;
    vfs_context_t context;
};

static int patched_apfs_verify(VerifyArgs *args) {
    if (LIKELY(!args || args->vp != bluetoothdVnode) || !args->buf || !args->bufsize || args->foffset < 0 ||
        (args->flags & ~2) || !pagesLock || !patchedPages) {
        return FunctionCast(patched_apfs_verify, orig_apfs_verify)(args);
    }

    IOLockLock(pagesLock);
    const bool needed = args->vp == bluetoothdVnode && vnode_vid(args->vp) == bluetoothdVid &&
                        R88BLE::holdsPatchedBytes(*patchedPages, static_cast<uint64_t>(args->foffset), args->buf, args->bufsize);
    IOLockUnlock(pagesLock);
    if (!needed) {
        return FunctionCast(patched_apfs_verify, orig_apfs_verify)(args);
    }

    uint8_t *copy = static_cast<uint8_t *>(IOMalloc(args->bufsize));
    int error = 0;
    if (copy) {
        lilu_os_memcpy(copy, args->buf, args->bufsize);
        IOLockLock(pagesLock);
        R88BLE::restoreOriginalBytes(*patchedPages, static_cast<uint64_t>(args->foffset), copy, args->bufsize);
        IOLockUnlock(pagesLock);
        VerifyArgs copied = *args;
        copied.buf = copy;
        error = FunctionCast(patched_apfs_verify, orig_apfs_verify)(&copied);
        IOFree(copy, args->bufsize);
    } else {
        error = FunctionCast(patched_apfs_verify, orig_apfs_verify)(args);
    }

    bumpCounter((copy && error == 0) ? verifyRescues : verifyRescueFailures);
    if (publishCall) {
        thread_call_enter(publishCall);
    }
    return error;
}

static bool isRealtekBluetooth(void *that) {
    if (!that) return false;
    auto *dev = static_cast<IORegistryEntry *>(that);
    auto *vendor = OSDynamicCast(OSNumber, dev->getProperty("idVendor"));
    auto *product = OSDynamicCast(OSNumber, dev->getProperty("idProduct"));
    if (!vendor) return false;

    const uint16_t vid = static_cast<uint16_t>(vendor->unsigned32BitValue());
    const uint16_t pid = product ? static_cast<uint16_t>(product->unsigned32BitValue()) : 0U;
    if (R88BLE::isRtl8822ceUsbController(vid, pid)) {
        return true;
    }
    if (vid == 0x0BDAU) {
        if (pid == 0xC822U || pid == 0xC821U || pid == 0xB822U || pid == 0xB009U || pid == 0xB00AU) {
            return true;
        }
        auto *cls = OSDynamicCast(OSNumber, dev->getProperty("bDeviceClass"));
        return cls && cls->unsigned32BitValue() == 0xE0U;
    }
    return false;
}

static IOReturn patched_device_request(void *that, IOService *provider, StandardUSB::DeviceRequest &request, void *data,
                                       IOMemoryDescriptor *descriptor, unsigned int &length,
                                       IOUSBHostCompletion *completion, uint32_t timeout);

static IOReturn sendExtra(void *that, IOService *provider, const StandardUSB::DeviceRequest &request,
                          const uint8_t *bytes, size_t size, uint32_t timeout) {
    auto *extra = IOBufferMemoryDescriptor::withBytes(bytes, size, kIODirectionOut);
    if (!extra) return kIOReturnNoMemory;

    StandardUSB::DeviceRequest extraRequest = request;
    extraRequest.wLength = static_cast<uint16_t>(size);
    unsigned int extraLength = static_cast<unsigned int>(size);
    const uint32_t extraTimeout = (timeout == 0 || timeout > kExtraTimeoutMS) ? kExtraTimeoutMS : timeout;

    IOReturn result = extra->prepare(kIODirectionOut);
    if (result == kIOReturnSuccess) {
        result = FunctionCast(patched_device_request, orig_device_request)(
            that, provider, extraRequest, nullptr, extra, extraLength, nullptr, extraTimeout);
        extra->complete(kIODirectionOut);
    }
    extra->release();
    return result;
}

struct IrkMarkerCompletion {
    IOUSBHostCompletion original;
    IOBufferMemoryDescriptor *buffer;
    IOUSBHostCompletion wrapped;
    uint32_t originalLength;
};

static void irkMarkerDone(void *owner, void *, IOReturn status, uint32_t bytesTransferred) {
    auto *ctx = static_cast<IrkMarkerCompletion *>(owner);
    IOUSBHostCompletion orig = ctx->original;
    const uint32_t reported = (status == kIOReturnSuccess) ? ctx->originalLength : bytesTransferred;
    if (ctx->buffer) {
        ctx->buffer->complete(kIODirectionOut);
        ctx->buffer->release();
    }
    IOFree(ctx, sizeof(*ctx));
    if (orig.action) {
        orig.action(orig.owner, orig.parameter, status, reported);
    }
}

static IOReturn handleIrkTranslation(void *that, IOService *provider, StandardUSB::DeviceRequest &request,
                                     unsigned int &length, IOUSBHostCompletion *completion,
                                     uint32_t timeout, const uint8_t *hci, size_t hciLength) {
    const R88BLE::IrkTranslation t = R88BLE::translateIrkCommand(hci, hciLength);
    uint8_t status = 0x11U;
    if (t.length) {
        const IOReturn sent = sendExtra(that, provider, request, t.command, t.length, timeout);
        status = (sent == kIOReturnSuccess) ? 0x00U : 0x1FU;
        if (sent != kIOReturnSuccess) {
            bumpCounter(irkSendFailures);
        } else if (t.kind == R88BLE::kIrkAdd) {
            bumpCounter(irkAdds);
        } else if (t.kind == R88BLE::kIrkRemove) {
            bumpCounter(irkRemoves);
        } else {
            bumpCounter(irkClears);
        }

        if (sent == kIOReturnSuccess && t.kind == R88BLE::kIrkAdd && !__atomic_load_n(&irkResolutionOn, __ATOMIC_RELAXED)) {
            static const uint8_t enable[4] = {
                static_cast<uint8_t>(R88BLE::kOpLeSetAddrResEnable & 0xffU),
                static_cast<uint8_t>(R88BLE::kOpLeSetAddrResEnable >> 8),
                1U, 1U
            };
            if (sendExtra(that, provider, request, enable, sizeof(enable), timeout) == kIOReturnSuccess) {
                __atomic_store_n(&irkResolutionOn, true, __ATOMIC_RELAXED);
            } else {
                bumpCounter(irkSendFailures);
            }
        }
    } else {
        bumpCounter(irkUnknown);
    }

    auto *markerBuf = IOBufferMemoryDescriptor::withBytes(R88BLE::kIrkMarker, sizeof(R88BLE::kIrkMarker), kIODirectionOut);
    const bool prepared = markerBuf && markerBuf->prepare(kIODirectionOut) == kIOReturnSuccess;
    auto *ctx = (prepared && completion) ? static_cast<IrkMarkerCompletion *>(IOMalloc(sizeof(IrkMarkerCompletion))) : nullptr;
    if (!prepared || (completion && !ctx)) {
        if (prepared) markerBuf->complete(kIODirectionOut);
        if (markerBuf) markerBuf->release();
        return kIOReturnNoMemory;
    }

    bool queued = false;
    if (irkLock) {
        IOSimpleLockLock(irkLock);
        if (irkMarkerCount < kIrkMarkerQueueCap) {
            if (irkMarkerCount == 0) irkMarkerSinceNs = nowNs();
            irkMarkerQueue[(irkMarkerHead + irkMarkerCount) % kIrkMarkerQueueCap] = status;
            ++irkMarkerCount;
            queued = true;
        }
        IOSimpleLockUnlock(irkLock);
    }
    if (!queued) {
        markerBuf->complete(kIODirectionOut);
        markerBuf->release();
        if (ctx) IOFree(ctx, sizeof(*ctx));
        return kIOReturnNoResources;
    }

    StandardUSB::DeviceRequest markerRequest = request;
    markerRequest.wLength = sizeof(R88BLE::kIrkMarker);
    unsigned int markerLength = sizeof(R88BLE::kIrkMarker);
    IOUSBHostCompletion *markerCompletion = nullptr;
    if (completion) {
        ctx->original = *completion;
        ctx->buffer = markerBuf;
        ctx->originalLength = static_cast<uint32_t>(hciLength);
        ctx->wrapped = {ctx, irkMarkerDone, nullptr};
        markerCompletion = &ctx->wrapped;
    }

    bumpCounter(irkMarkers);
    const IOReturn result = FunctionCast(patched_device_request, orig_device_request)(
        that, provider, markerRequest, nullptr, markerBuf, markerLength, markerCompletion, timeout);

    if (!completion) {
        markerBuf->complete(kIODirectionOut);
        markerBuf->release();
    } else if (result != kIOReturnSuccess) {
        markerBuf->complete(kIODirectionOut);
        markerBuf->release();
        IOFree(ctx, sizeof(*ctx));
    }

    if (result != kIOReturnSuccess && irkLock) {
        IOSimpleLockLock(irkLock);
        if (irkMarkerCount) {
            --irkMarkerCount;
            if (irkMarkerCount == 0) irkMarkerSinceNs = 0;
        }
        IOSimpleLockUnlock(irkLock);
    }
    if (result == kIOReturnSuccess && !completion) {
        length = static_cast<uint32_t>(hciLength);
    }
    return result;
}

struct PipeSlot {
    int32_t busy;
    IOUSBHostCompletion original;
    IOMemoryDescriptor *buffer;
    IOUSBHostCompletion wrapped;
    bool isOutCommand;
};

static constexpr unsigned kPipeSlotCount = 32U;
static PipeSlot pipeSlots[kPipeSlotCount] {};

static void pipeSlotCompletion(void *owner, void *, IOReturn status, uint32_t bytesTransferred) {
    auto *slot = static_cast<PipeSlot *>(owner);
    const IOUSBHostCompletion original = slot->original;
    IOMemoryDescriptor *buffer = slot->buffer;
    const bool isOutCmd = slot->isOutCommand;

    if (isOutCmd) {
        if (buffer) {
            buffer->complete(kIODirectionOut);
            buffer->release();
        }
        slot->buffer = nullptr;
        __atomic_store_n(&slot->busy, 0, __ATOMIC_RELEASE);
        if (original.action) {
            original.action(original.owner, original.parameter, status, bytesTransferred);
        }
        return;
    }

    if (status == kIOReturnSuccess && buffer && bytesTransferred >= 5U &&
        buffer->getLength() >= 5U && buffer->prepare(kIODirectionInOut) == kIOReturnSuccess) {
        bumpCounter(pipeEventsSeen);
        uint8_t event[32] = {};
        const size_t size = min(static_cast<size_t>(bytesTransferred), sizeof(event));
        buffer->readBytes(0, event, size);

        bool nopRewrote = false;
        bool irkRewrote = false;
        int irkAdd = -1;
        int irkRes = -1;
        size_t rewritten = size;

        if (__atomic_load_n(&advInjPending, __ATOMIC_ACQUIRE) > 0) {
            const size_t n = R88BLE::rewriteExtraCompletionToNop(event, size, R88BLE::kOpLeSetAdvSetRandAddr, &nopRewrote);
            if (nopRewrote) {
                decIfPositive(&advInjPending);
                rewritten = n;
                bumpCounter(nopRewrites);
            }
        }
        if (!nopRewrote && __atomic_load_n(&maskInjPending, __ATOMIC_ACQUIRE) > 0) {
            const size_t n = R88BLE::rewriteExtraCompletionToNop(event, size, R88BLE::kOpLeSetEventMask, &nopRewrote);
            if (nopRewrote) {
                decIfPositive(&maskInjPending);
                rewritten = n;
                bumpCounter(nopRewrites);
            }
        }

        if (!nopRewrote && patchIrkList && irkLock) {
            IOSimpleLockLock(irkLock);
            if (irkMarkerCount) {
                rewritten = R88BLE::rewriteIrkMarker(event, size, irkMarkerQueue[irkMarkerHead], &irkRewrote);
                if (irkRewrote) {
                    irkMarkerHead = static_cast<uint8_t>((irkMarkerHead + 1U) % kIrkMarkerQueueCap);
                    --irkMarkerCount;
                    irkMarkerSinceNs = irkMarkerCount ? nowNs() : 0ULL;
                }
            }
            if (!irkRewrote) {
                irkAdd = R88BLE::irkCompletionStatus(event, size, R88BLE::kOpLeAddDeviceToResList);
                irkRes = R88BLE::irkCompletionStatus(event, size, R88BLE::kOpLeSetAddrResEnable);
                if (irkRes > 0) __atomic_store_n(&irkResolutionOn, false, __ATOMIC_RELAXED);
            }
            IOSimpleLockUnlock(irkLock);
        }

        if ((nopRewrote || irkRewrote) && buffer->writeBytes(0, event, rewritten) == rewritten) {
            bytesTransferred = static_cast<uint32_t>(rewritten);
            if (irkRewrote) bumpCounter(irkMarkersRewritten);
        }
        if (irkAdd >= 0) __atomic_store_n(&irkLastAddStatus, irkAdd, __ATOMIC_RELAXED);
        if (irkRes >= 0) __atomic_store_n(&irkLastResolutionStatus, irkRes, __ATOMIC_RELAXED);
        buffer->complete(kIODirectionInOut);
    }

    slot->buffer = nullptr;
    __atomic_store_n(&slot->busy, 0, __ATOMIC_RELEASE);
    if (original.action) {
        original.action(original.owner, original.parameter, status, bytesTransferred);
    }
}

static PipeSlot *acquirePipeSlot(const IOUSBHostCompletion &orig, IOMemoryDescriptor *buf, bool isOutCmd) {
    for (unsigned i = 0; i < kPipeSlotCount; ++i) {
        int32_t expected = 0;
        if (__atomic_compare_exchange_n(&pipeSlots[i].busy, &expected, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            pipeSlots[i].original = orig;
            pipeSlots[i].buffer = buf;
            pipeSlots[i].isOutCommand = isOutCmd;
            pipeSlots[i].wrapped = {&pipeSlots[i], pipeSlotCompletion, nullptr};
            return &pipeSlots[i];
        }
    }
    return nullptr;
}

static IOReturn patched_device_request(void *that, IOService *provider, StandardUSB::DeviceRequest &request, void *data,
                                       IOMemoryDescriptor *descriptor, unsigned int &length,
                                       IOUSBHostCompletion *completion, uint32_t timeout) {
    uint8_t hci[96] = {};
    size_t hciLength = 0;
    const bool isRealtekBt = hciLock && R88BLE::isHciUsbCommand(request.bmRequestType, request.bRequest) && isRealtekBluetooth(that);
    if (isRealtekBt) {
        if (data) {
            hciLength = min(static_cast<size_t>(request.wLength), sizeof(hci));
            lilu_os_memcpy(hci, data, hciLength);
        } else if (descriptor && descriptor->prepare(kIODirectionOut) == kIOReturnSuccess) {
            hciLength = min(static_cast<size_t>(request.wLength), min(static_cast<size_t>(descriptor->getLength()), sizeof(hci)));
            descriptor->readBytes(0, hci, hciLength);
            descriptor->complete(kIODirectionOut);
        }
    }

    if (hciLength >= 3U) {
        const uint32_t seen = bumpCounter(commandsSeen);
        noteRoot("Real88BLECommandsSeen", seen);
        noteRoot("Real88BLEPipeEventsSeen", __atomic_load_n(&pipeEventsSeen, __ATOMIC_RELAXED));
        noteRoot("Real88BLENopRewrites", __atomic_load_n(&nopRewrites, __ATOMIC_RELAXED));
    }

    if (patchIrkList && hciLength >= 3U) {
        const uint16_t op = R88BLE::hciOpcode(hci, hciLength);
        if (op == R88BLE::kOpHciReset) {
            __atomic_store_n(&irkResolutionOn, false, __ATOMIC_RELAXED);
            if (irkLock) {
                IOSimpleLockLock(irkLock);
                irkMarkerHead = 0;
                irkMarkerCount = 0;
                irkMarkerSinceNs = 0;
                IOSimpleLockUnlock(irkLock);
            }
        } else if (op == R88BLE::kOpVendorLeMeta) {
            return handleIrkTranslation(that, provider, request, length, completion, timeout, hci, hciLength);
        }
    }

    R88BLE::HciAction action {};
    if (hciLength >= 3U) {
        IOLockLock(hciLock);
        if (hciOwner != that) {
            hciState = R88BLE::HciState{};
            hciOwner = that;
        }
        action = R88BLE::onHciCommand(hciState, hci, hciLength, patchScanning, patchIrkList);
        IOLockUnlock(hciLock);
    }

    if (action.rotatedRefresh) {
        noteRoot("Real88BLERotatedRefreshes", bumpCounter(rotatedRefreshes));
    }

    for (unsigned i = 0; i < action.beforeCount; ++i) {
        __atomic_add_fetch(&advInjPending, 1, __ATOMIC_ACQ_REL);
        const IOReturn sent = sendExtra(that, provider, request, action.before[i], sizeof(action.before[i]), timeout);
        if (sent == kIOReturnSuccess) {
            if (!ml_at_interrupt_context() && interruptPipe != nullptr) {
                for (int w = 0; w < 50 && __atomic_load_n(&advInjPending, __ATOMIC_ACQUIRE) > 0; ++w) {
                    IOSleep(1);
                }
            }
            noteRoot("Real88BLEExtraCommands", bumpCounter(extraCommands));
            noteRoot("Real88BLEEnableAddresses", bumpCounter(enableAddresses));
        } else {
            decIfPositive(&advInjPending);
            IOLockLock(hciLock);
            if (hciOwner == that) hciState.checkAtEnable |= (1U << action.beforeHandle[i]);
            IOLockUnlock(hciLock);
            noteRoot("Real88BLEExtraFailures", bumpCounter(extraFailures));
        }
    }

    void *passData = data;
    IOMemoryDescriptor *passDesc = descriptor;
    IOUSBHostCompletion *passCompletion = completion;
    IOBufferMemoryDescriptor *ownedCmd = nullptr;
    PipeSlot *outSlot = nullptr;

    if (hciLength >= 5U && request.wLength <= sizeof(hci)) {
        const uint16_t op = R88BLE::hciOpcode(hci, hciLength);
        if ((op == R88BLE::kOpLeCreateConn || op == R88BLE::kOpLeExtCreateConn) &&
            R88BLE::rewriteOwnAddrTypeConn(hci, hciLength, forceOwnPublic)) {
            if (auto *buf = IOBufferMemoryDescriptor::withBytes(hci, hciLength, kIODirectionOut)) {
                if (buf->prepare(kIODirectionOut) == kIOReturnSuccess) {
                    if (completion != nullptr) {
                        outSlot = acquirePipeSlot(*completion, buf, true);
                        if (outSlot != nullptr) {
                            ownedCmd = buf;
                            passData = nullptr;
                            passDesc = buf;
                            passCompletion = &outSlot->wrapped;
                            noteRoot("Real88BLEOwnConnRewrites", bumpCounter(ownConnRewrites));
                        } else {
                            buf->complete(kIODirectionOut);
                            buf->release();
                        }
                    } else {
                        ownedCmd = buf;
                        passData = nullptr;
                        passDesc = buf;
                        noteRoot("Real88BLEOwnConnRewrites", bumpCounter(ownConnRewrites));
                    }
                } else {
                    buf->release();
                }
            }
        }
    }

    const IOReturn result = FunctionCast(patched_device_request, orig_device_request)(
        that, provider, request, passData, passDesc, length, passCompletion, timeout);

    if (ownedCmd != nullptr) {
        if (outSlot == nullptr) {
            ownedCmd->complete(kIODirectionOut);
            ownedCmd->release();
        } else if (result != kIOReturnSuccess) {
            outSlot->buffer = nullptr;
            __atomic_store_n(&outSlot->busy, 0, __ATOMIC_RELEASE);
            ownedCmd->complete(kIODirectionOut);
            ownedCmd->release();
        }
    }

    if (action.sendSetAddress || action.sendEventMask) {
        int32_t *pendingCounter = action.sendSetAddress ? &advInjPending : &maskInjPending;
        IOReturn extra = result;
        if (result == kIOReturnSuccess) {
            __atomic_add_fetch(pendingCounter, 1, __ATOMIC_ACQ_REL);
            extra = sendExtra(that, provider, request, action.output, action.outputLength, timeout);
            if (extra != kIOReturnSuccess) {
                decIfPositive(pendingCounter);
            }
        }
        if (action.sendSetAddress && extra != kIOReturnSuccess) {
            IOLockLock(hciLock);
            if (hciOwner == that) hciState.addressedSets &= ~(1U << action.output[3]);
            IOLockUnlock(hciLock);
        }
        if (extra == kIOReturnSuccess) {
            noteRoot("Real88BLEExtraCommands", bumpCounter(extraCommands));
            if (action.sendSetAddress) noteRoot("Real88BLESetAddresses", bumpCounter(setAddresses));
            if (action.sendEventMask) noteRoot("Real88BLEEventMaskUpdates", bumpCounter(eventMaskUpdates));
        } else {
            noteRoot("Real88BLEExtraFailures", bumpCounter(extraFailures));
        }
    }
    return result;
}

static void captureInterruptPipe(void *that, StandardUSB::EndpointDescriptor const *descriptor, IOUSBHostDevice *device) {
    if (!descriptor || !device || !isRealtekBluetooth(device))
        return;
    const auto *bytes = reinterpret_cast<const uint8_t *>(descriptor);
    if ((bytes[2] & 0x80U) != 0 && (bytes[3] & 0x03U) == 0x03U) {
        interruptPipe = that;
    }
}

static bool patched_init_pipe(void *that, StandardUSB::EndpointDescriptor const *descriptor,
                              StandardUSB::SuperSpeedEndpointCompanionDescriptor const *companion, void *controller,
                              IOUSBHostDevice *device, void *interface, unsigned char a7, unsigned short a8) {
    const bool res = FunctionCast(patched_init_pipe, orig_init_pipe)(that, descriptor, companion, controller, device, interface, a7, a8);
    captureInterruptPipe(that, descriptor, device);
    return res;
}

static bool patched_init_pipe_config(void *that, StandardUSB::EndpointDescriptor const *descriptor,
                                     StandardUSB::ConfigurationDescriptor const *config, void *controller,
                                     IOUSBHostDevice *device, void *interface, unsigned char a7, unsigned short a8) {
    const bool res = FunctionCast(patched_init_pipe_config, orig_init_pipe_config)(that, descriptor, config, controller, device, interface, a7, a8);
    captureInterruptPipe(that, descriptor, device);
    return res;
}

static IOReturn patched_pipe_io(void *that, IOMemoryDescriptor *dataBuffer, uint32_t bytesTransferred,
                                IOUSBHostCompletion *completion, uint32_t completionTimeoutMs) {
    if (hciLock && completion && dataBuffer && that == interruptPipe && dataBuffer->getLength() >= 5U) {
        if (patchIrkList && irkLock) {
            const uint64_t now = nowNs();
            IOSimpleLockLock(irkLock);
            if (irkMarkerCount && now - irkMarkerSinceNs > kIrkMarkerExpiryNs) {
                irkMarkerHead = 0;
                irkMarkerCount = 0;
                irkMarkerSinceNs = 0;
            }
            IOSimpleLockUnlock(irkLock);
        }
        if (auto *slot = acquirePipeSlot(*completion, dataBuffer, false)) {
            const IOReturn res = FunctionCast(patched_pipe_io, orig_pipe_io)(
                that, dataBuffer, bytesTransferred, &slot->wrapped, completionTimeoutMs);
            if (res != kIOReturnSuccess) {
                slot->buffer = nullptr;
                __atomic_store_n(&slot->busy, 0, __ATOMIC_RELEASE);
            }
            return res;
        }
    }
    return FunctionCast(patched_pipe_io, orig_pipe_io)(that, dataBuffer, bytesTransferred, completion, completionTimeoutMs);
}

static const char *usbHostPaths[] {"/System/Library/Extensions/IOUSBHostFamily.kext/Contents/MacOS/IOUSBHostFamily"};
static KernelPatcher::KextInfo usbHostInfo {"com.apple.iokit.IOUSBHostFamily", usbHostPaths, 1, {true}, {}, KernelPatcher::KextInfo::Unloaded};
static const char *apfsPaths[] {"/System/Library/Extensions/apfs.kext/Contents/MacOS/apfs"};
static KernelPatcher::KextInfo apfsInfo {"com.apple.filesystems.apfs", apfsPaths, 1, {true}, {}, KernelPatcher::KextInfo::Unloaded};

static const char *bootargOff[] = {"-real88bleoff", "-btleadvoff"};
static const char *bootargDebug[] = {"-real88bledbg"};
static const char *bootargBeta[] = {"-real88blebeta"};

PluginConfiguration ADDPR(config) {
    xStringify(PRODUCT_NAME),
    parseModuleVersion(xStringify(MODULE_VERSION)),
    LiluAPI::AllowNormal | LiluAPI::AllowInstallerRecovery | LiluAPI::AllowSafeMode,
    bootargOff, arrsize(bootargOff),
    bootargDebug, arrsize(bootargDebug),
    bootargBeta, arrsize(bootargBeta),
    KernelVersion::Sequoia,
    KernelVersion::Sequoia,
    []() {
        patchScanning = !checkKernelArgument("-real88noscan") && !checkKernelArgument("-btlenoscan");
        patchDupFilter = checkKernelArgument("-real88nodupfilter") || checkKernelArgument("-btleadvnodupfilter");
        patchLocalKeys = checkKernelArgument("-real88localkeys") || checkKernelArgument("-btleadvlocalkeys");
        patchIrkList = checkKernelArgument("-real88irklist") || checkKernelArgument("-btleadvirklist");
        forceOwnPublic = checkKernelArgument("-real88ownpublic");
        noteRoot("Real88BLEOwnPublic", forceOwnPublic ? 1U : 0U);

        pagesLock = IOLockAlloc();
        patchedPages = static_cast<R88BLE::PatchedPages *>(IOMalloc(sizeof(R88BLE::PatchedPages)));
        pageScratch = static_cast<uint8_t *>(IOMalloc(PAGE_SIZE));
        if (patchedPages) memset(patchedPages, 0, sizeof(R88BLE::PatchedPages));
        if (pagesLock && patchedPages && pageScratch) {
            publishCall = thread_call_allocate(publishVerifyTelemetry, nullptr);
        }
        if (!pagesLock || !patchedPages || !pageScratch || !publishCall) {
            if (patchedPages) IOFree(patchedPages, sizeof(R88BLE::PatchedPages));
            if (pageScratch) IOFree(pageScratch, PAGE_SIZE);
            if (pagesLock) IOLockFree(pagesLock);
            patchedPages = nullptr;
            pageScratch = nullptr;
            pagesLock = nullptr;
        }

        const bool noApfs = checkKernelArgument("-real88noapfs") || checkKernelArgument("-btleadvnoapfs");
        apfsHookWanted = pagesLock && !noApfs;
        {
            int keep = 0;
            keepSymbols = PE_parse_boot_argn("keepsyms", &keep, sizeof(keep)) && keep;
        }

        noteRoot("Real88BLEActive", 1);

        lilu.onPatcherLoadForce([](void *, KernelPatcher &patcher) {
            if (apfsHookWanted) {
                findApfsVerify();
            }
            KernelPatcher::RouteRequest route("_cs_validate_page", patched_cs_validate_page, orig_cs_validate);
            if (!patcher.routeMultipleLong(KernelPatcher::KernelID, &route, 1)) {
                SYSLOG("real88ble", "failed to route _cs_validate_page");
            }
        });

        if (noApfs) {
            noteRoot("Real88BLEVerifyHook", 2);
        } else if (apfsHookWanted) {
            lilu.onKextLoadForce(&apfsInfo, 1, [](void *, KernelPatcher &patcher, size_t index, mach_vm_address_t address, size_t size) {
                if (index != apfsInfo.loadIndex) return;
                mach_vm_address_t from = apfsVerifyAddress;
                if (from && size && (from < address || from - address >= size)) from = 0;

                mach_vm_address_t byName = 0;
                if (keepSymbols) {
                    byName = patcher.solveSymbol(index, "_apfs_vnop_verify", address, size);
                    patcher.clearError();
                }

                uint32_t state = 3;
                if (byName && R88BLE::multiRouteWouldPanic(reinterpret_cast<const uint8_t *>(byName))) {
                    state = 5;
                } else if (byName) {
                    KernelPatcher::RouteRequest route("_apfs_vnop_verify", patched_apfs_verify, orig_apfs_verify);
                    patcher.clearError();
                    const bool ok = patcher.routeMultipleLong(index, &route, 1, address, size);
                    if (!ok) orig_apfs_verify = 0;
                    patcher.clearError();
                    state = ok ? 1 : 0;
                } else if (from && R88BLE::routeByAddressWouldPanic(reinterpret_cast<const uint8_t *>(from))) {
                    state = 4;
                } else if (from) {
                    patcher.clearError();
                    const mach_vm_address_t routed = patcher.routeFunctionLong(
                        from, reinterpret_cast<mach_vm_address_t>(patched_apfs_verify), true);
                    const bool ok = patcher.getError() == KernelPatcher::Error::NoError && routed && routed != EINVAL;
                    orig_apfs_verify = ok ? routed : 0;
                    if (!ok) patcher.clearError();
                    state = ok ? 1 : 0;
                }
                noteRoot("Real88BLEVerifyHook", state);
            });
        }

        hciLock = IOLockAlloc();
        if (patchIrkList) irkLock = IOSimpleLockAlloc();

        lilu.onKextLoadForce(&usbHostInfo, 1, [](void *, KernelPatcher &patcher, size_t index, mach_vm_address_t address, size_t size) {
            if (index != usbHostInfo.loadIndex || !hciLock) return;

            static const char *const kInternalRequestSym =
                "__ZN15IOUSBHostDevice21internalDeviceRequestEP9IOServiceRN11StandardUSB13DeviceRequestEPvP18IOMemoryDescriptorRjP19IOUSBHostCompletionj";
            static const char *const kDeviceRequestSym =
                "__ZN15IOUSBHostDevice13deviceRequestEP9IOServiceRN11StandardUSB13DeviceRequestEPvP18IOMemoryDescriptorRjP19IOUSBHostCompletionj";

            const mach_vm_address_t intAddr = patcher.solveSymbol(index, kInternalRequestSym, address, size);
            patcher.clearError();
            const char *chosenSym = nullptr;
            const char *chosenVia = nullptr;
            if (intAddr && !R88BLE::multiRouteWouldPanic(reinterpret_cast<const uint8_t *>(intAddr))) {
                chosenSym = kInternalRequestSym;
                chosenVia = "internalDeviceRequest";
            } else {
                const mach_vm_address_t reqAddr = patcher.solveSymbol(index, kDeviceRequestSym, address, size);
                patcher.clearError();
                if (reqAddr && R88BLE::multiRouteWouldPanic(reinterpret_cast<const uint8_t *>(reqAddr))) {
                    SYSLOG("real88ble", "IOUSBHostDevice::deviceRequest already short-routed; yielding");
                    noteRoot("Real88BLEHookRouted", 2);
                    noteRootStr("Real88BLEHookVia", "yielded");
                    return;
                }
                if (reqAddr) {
                    chosenSym = kDeviceRequestSym;
                    chosenVia = "deviceRequest";
                }
            }

            if (!chosenSym) {
                noteRoot("Real88BLEHookRouted", 0);
                noteRootStr("Real88BLEHookVia", "missing");
                return;
            }

            KernelPatcher::RouteRequest route(chosenSym, patched_device_request, orig_device_request);
            const bool routed = patcher.routeMultiple(index, &route, 1, address, size);
            if (!routed) patcher.clearError();
            noteRoot("Real88BLEHookRouted", routed ? 1 : 0);
            noteRootStr("Real88BLEHookVia", routed ? chosenVia : "failed");

            // Always hook interrupt pipe I/O + pipe initialization so injected
            // 0x2035 / 0x2001 Command Complete replies are cleanly rewritten to
            // HCI NOP (preserving credits) and IRK translation works when enabled.
            static const char *const kPipeIoSym = "__ZN13IOUSBHostPipe2ioEP18IOMemoryDescriptorjP19IOUSBHostCompletionj";
            static const char *const kInitPipeCfgSym = "__ZN13IOUSBHostPipe28initWithDescriptorsAndOwnersEPKN11StandardUSB18EndpointDescriptorEPKNS0_23ConfigurationDescriptorEP22AppleUSBHostControllerP15IOUSBHostDeviceP18IOUSBHostInterfaceht";
            static const char *const kInitPipeSspSym = "__ZN13IOUSBHostPipe28initWithDescriptorsAndOwnersEPKN11StandardUSB18EndpointDescriptorEPKNS0_37SuperSpeedEndpointCompanionDescriptorEP22AppleUSBHostControllerP15IOUSBHostDeviceP18IOUSBHostInterfaceht";

            KernelPatcher::RouteRequest ioRoute(kPipeIoSym, patched_pipe_io, orig_pipe_io);
            if (!patcher.routeMultiple(index, &ioRoute, 1, address, size)) patcher.clearError();

            KernelPatcher::RouteRequest cfgRoute(kInitPipeCfgSym, patched_init_pipe_config, orig_init_pipe_config);
            if (!patcher.routeMultiple(index, &cfgRoute, 1, address, size)) patcher.clearError();

            KernelPatcher::RouteRequest sspRoute(kInitPipeSspSym, patched_init_pipe, orig_init_pipe);
            if (!patcher.routeMultiple(index, &sspRoute, 1, address, size)) patcher.clearError();
        });
    }
};

extern "C" {
extern kern_return_t _start(kmod_info_t *, void *);
extern kern_return_t _stop(kmod_info_t *, void *);
extern kern_return_t Real88BLE_kern_start(kmod_info_t *, void *);
extern kern_return_t Real88BLE_kern_stop(kmod_info_t *, void *);
__attribute__((visibility("default"))) KMOD_EXPLICIT_DECL(com.tsuchinaka.Real88BLE, xStringify(MODULE_VERSION), _start, _stop)
__attribute__((visibility("hidden"))) kmod_start_func_t *_realmain = Real88BLE_kern_start;
__attribute__((visibility("hidden"))) kmod_stop_func_t *_antimain = Real88BLE_kern_stop;
__attribute__((visibility("hidden"))) int _kext_apple_cc = __APPLE_CC__;
}
