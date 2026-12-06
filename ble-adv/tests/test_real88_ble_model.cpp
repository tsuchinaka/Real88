#include <cassert>
#include <cstdio>
#include <cstring>

#include "../Real88BLEModel.hpp"

using namespace Real88BLE;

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
    assert(adjustExtScanEnableFilterDuplicates(0U, 1U, true) == 0U ||
           adjustExtScanEnableFilterDuplicates(0U, 1U, true) == 1U);
    assert(adjustExtScanEnableFilterDuplicates(1U, 1U, false) == 1U);

    std::puts("test_real88_ble_model: PASS");
    return 0;
}
