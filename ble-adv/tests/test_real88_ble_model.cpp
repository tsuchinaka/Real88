#include <cassert>
#include <cstdio>
#include <cstring>

#include "../Real88BLEModel.hpp"
#include "../Real88BLEHci.hpp"
#include "../Real88BLEDaemonPatches.hpp"
#include "../Real88BLEVerify.hpp"

using namespace R88BLE;

int main() {
    // 1. Supported RTL8822CE USB IDs
    assert(isRtl8822ceUsbController(0x0BDAU, 0xB00CU));
    assert(isRtl8822ceUsbController(0x13D3U, 0x3548U));
    assert(isRtl8822ceUsbController(0x1358U, 0xC123U));
    assert(!isRtl8822ceUsbController(0x8087U, 0x0029U));

    // 2. Extended advertising classification
    assert(classifyLeExtAdvSupport(0ULL, 4U) == ExtAdvCapability::Unsupported);
    assert(classifyLeExtAdvSupport(kLeFeatExtAdvertising, 0U) == ExtAdvCapability::Unsupported);
    assert(classifyLeExtAdvSupport(kLeFeatExtAdvertising, 1U) == ExtAdvCapability::NativeSingleSet);
    assert(classifyLeExtAdvSupport(kLeFeatExtAdvertising | kLeFeat2MPHY, 4U) == ExtAdvCapability::NativeMultiSet);

    // 3. Warm-boot drop_fw trigger
    assert(needsWarmBootDropFirmware(0x8822U, 1U));
    assert(!needsWarmBootDropFirmware(0x8822U, 0U));
    assert(!needsWarmBootDropFirmware(0x8852U, 1U));

    // 4. Per-handle Random Address isolation and pre-enable reassertion
    AdvSetAddressCache cache;
    const uint8_t a0[6] {0x42, 0x11, 0x22, 0x33, 0x44, 0x55};
    const uint8_t a1[6] {0x76, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE};
    uint8_t out[6] {};

    cache.recordAddress(0U, a0, false);
    cache.recordAddress(1U, a1, true);
    assert(cache.shouldReassertBeforeEnable(0U, out));
    assert(std::memcmp(out, a0, 6U) == 0);
    assert(!cache.shouldReassertBeforeEnable(1U, out));
    cache.markSent(0U);
    assert(!cache.shouldReassertBeforeEnable(0U, out));
    cache.reset();
    assert(!cache.shouldReassertBeforeEnable(0U, out));

    // 5. Duplicate filter override
    assert(adjustExtScanEnableFilterDuplicates(1U, 1U, true) == 0U);
    assert(adjustExtScanEnableFilterDuplicates(1U, 1U, false) == 1U);

    // 6. Full HCI state machine: 0x2005 general RPA + 0x2036 ext params -> 0x2035 -> 0x2039 pre-enable
    HciState hci {};
    const uint8_t cmdRand[9] {0x05, 0x20, 0x06, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    HciAction act = onHciCommand(hci, cmdRand, sizeof(cmdRand), true, false);
    assert(!act.sendSetAddress && !act.sendEventMask && act.beforeCount == 0U);

    uint8_t cmdExtParams[28] {};
    cmdExtParams[0] = 0x36; cmdExtParams[1] = 0x20; cmdExtParams[2] = 25;
    cmdExtParams[3] = 2U;  // advertising handle 2
    cmdExtParams[13] = 1U; // Own_Address_Type = Random
    act = onHciCommand(hci, cmdExtParams, sizeof(cmdExtParams), true, false);
    assert(act.sendSetAddress && act.outputLength == 10U && act.output[3] == 2U);
    assert(std::memcmp(act.output + 4, cmdRand + 3, 6U) == 0);

    // Pre-enable reassertion when 0x2039 enables handle 2 before bluetoothd sends 0x2035
    uint8_t cmdEnable[9] {0x39, 0x20, 0x06, 0x01, 0x01, 0x02, 0x00, 0x00, 0x00};
    act = onHciCommand(hci, cmdEnable, sizeof(cmdEnable), true, false);
    assert(act.beforeCount == 1U && act.beforeHandle[0] == 2U);
    assert(std::memcmp(act.before[0] + 4, cmdRand + 3, 6U) == 0);

    // Enabling handle 2 a second time does not spam duplicate 0x2035
    act = onHciCommand(hci, cmdEnable, sizeof(cmdEnable), true, false);
    assert(act.beforeCount == 0U);

    // Rotating the general RPA via 0x2005 re-arms handle 2 so next 0x2039 pushes new 0x2035
    const uint8_t cmdRand2[9] {0x05, 0x20, 0x06, 0x77, 0x88, 0x99, 0xAA, 0xBB, 0xCC};
    act = onHciCommand(hci, cmdRand2, sizeof(cmdRand2), true, false);
    assert(act.rotatedRefresh && !act.sendSetAddress && act.beforeCount == 0U);
    act = onHciCommand(hci, cmdEnable, sizeof(cmdEnable), true, false);
    assert(act.beforeCount == 1U && act.beforeHandle[0] == 2U);
    assert(std::memcmp(act.before[0] + 4, cmdRand2 + 3, 6U) == 0);

    // Repeating 0x2005 with identical address must not churn re-arming
    act = onHciCommand(hci, cmdRand2, sizeof(cmdRand2), true, false);
    assert(!act.rotatedRefresh);

    // HCI USB bmRequestType / bRequest matching (both 0x20 device and 0x21 interface)
    assert(isHciUsbCommand(0x20U, 0x00U));
    assert(isHciUsbCommand(0x21U, 0x00U));
    assert(!isHciUsbCommand(0xA1U, 0x81U));
    assert(!isHciUsbCommand(0x20U, 0x01U));

    // Injected 0x2035 completion rewriting to HCI NOP preserves Num_HCI_Command_Packets
    uint8_t injEvt[6] {kEvtCommandComplete, 4, 2, 0x35, 0x20, 0x00};
    bool nopMatched = false;
    const size_t nopLen = rewriteExtraCompletionToNop(injEvt, sizeof(injEvt), kOpLeSetAdvSetRandAddr, &nopMatched);
    assert(nopMatched && nopLen == 5U && injEvt[1] == 3U && injEvt[2] == 2U && injEvt[3] == 0x00U && injEvt[4] == 0x00U);

    // LE Create Connection / Extended Create Connection Own_Address_Type sanitization
    uint8_t createConn[28] {};
    createConn[0] = 0x0D; createConn[1] = 0x20; createConn[2] = 25U;
    createConn[15] = 0x02U; // Own_Address_Type = RPA or Public
    assert(rewriteOwnAddrTypeConn(createConn, sizeof(createConn), false) && createConn[15] == 0x00U);
    createConn[15] = 0x01U;
    assert(!rewriteOwnAddrTypeConn(createConn, sizeof(createConn), false));
    assert(rewriteOwnAddrTypeConn(createConn, sizeof(createConn), true) && createConn[15] == 0x00U);

    uint8_t extConn[13] {};
    extConn[0] = 0x43; extConn[1] = 0x20; extConn[2] = 10U;
    extConn[4] = 0x03U; // Own_Address_Type = RPA or Random
    assert(rewriteOwnAddrTypeConn(extConn, sizeof(extConn), false) && extConn[4] == 0x01U);
    assert(rewriteOwnAddrTypeConn(extConn, sizeof(extConn), true) && extConn[4] == 0x00U);

    // LE Event Mask sets bit 12 (0x10) + bit 9 (0x02 when irkList=true)
    uint8_t cmdMask[11] {0x01, 0x20, 0x08, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    act = onHciCommand(hci, cmdMask, sizeof(cmdMask), true, true);
    assert(act.sendEventMask && act.outputLength == 11U && (act.output[4] & 0x12U) == 0x12U);

    // 7. IRK 0xFCE9 -> 0x2027 translation + 0x1001 marker completion rewrite
    uint8_t bcmAdd[27] {};
    bcmAdd[0] = 0xE9; bcmAdd[1] = 0xFC; bcmAdd[2] = 24U;
    bcmAdd[3] = kIrkSubAdd;
    std::memset(bcmAdd + 4, 0xAB, 16U);
    bcmAdd[20] = 0x01; // random identity type
    std::memset(bcmAdd + 21, 0xCD, 6U);
    IrkTranslation tr = translateIrkCommand(bcmAdd, sizeof(bcmAdd));
    assert(tr.kind == kIrkAdd && tr.length == 42U);
    assert(tr.command[0] == 0x27 && tr.command[1] == 0x20 && tr.command[3] == 0x01);

    uint8_t markerEvt[14] {kEvtCommandComplete, 12, 1, 0x01, 0x10, 0x00};
    bool matched = false;
    const size_t newLen = rewriteIrkMarker(markerEvt, sizeof(markerEvt), 0x00, &matched);
    assert(matched && newLen == 6U && markerEvt[3] == 0xE9 && markerEvt[4] == 0xFC && markerEvt[5] == 0x00);

    // 8. Sequoia daemon patch table invariants & APFS page verification rescue
    for (const auto &p : kSequoiaPatches) {
        assert(p.find != nullptr && p.replace != nullptr && p.size > 0U);
        assert(std::memcmp(p.find, p.replace, p.size) != 0);
    }

    PatchedPages pages {};
    uint8_t origPage[kVerifyPage];
    uint8_t modPage[kVerifyPage];
    std::memset(origPage, 0x90, sizeof(origPage));
    std::memcpy(modPage, origPage, sizeof(origPage));
    modPage[128] = 0xB8;
    modPage[129] = 0x01;
    assert(recordPatchedPage(pages, 0x4000ULL, origPage, modPage));
    assert(holdsPatchedBytes(pages, 0x4000ULL, modPage, sizeof(modPage)));
    assert(patchedPageAt(pages, 0x4000ULL, modPage) != nullptr);

    uint8_t verifyCopy[kVerifyPage];
    std::memcpy(verifyCopy, modPage, sizeof(modPage));
    assert(restoreOriginalBytes(pages, 0x4000ULL, verifyCopy, sizeof(verifyCopy)) == 1U);
    assert(std::memcmp(verifyCopy, origPage, sizeof(origPage)) == 0);

    const uint8_t jmpShort[6] {0xE9, 0x10, 0x00, 0x00, 0x00, 0x00};
    const uint8_t jmpLong[6]  {0xFF, 0x25, 0x00, 0x00, 0x00, 0x00};
    assert(multiRouteWouldPanic(jmpShort));
    assert(!multiRouteWouldPanic(jmpLong));
    assert(routeByAddressWouldPanic(jmpShort));
    assert(!routeByAddressWouldPanic(jmpLong));

    std::puts("test_real88_ble_model: PASS");
    return 0;
}
