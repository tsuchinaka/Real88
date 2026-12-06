// Clean-room host-testable HCI and LE Extended Advertising model for Real88.
// Target hardware: Realtek RTL8822CE Bluetooth (USB 0x0BDA:0xB00C / 0x1358:0xC123).
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <stdint.h>
#include <string.h>

namespace Real88BLE {

// Standard Bluetooth HCI & LE Extended Advertising opcodes (BT Core 5.0+).
enum : uint16_t {
    kOpHciReset             = 0x0C03U,
    kOpLeSetEventMask       = 0x2001U,
    kOpLeReadLocalFeatures  = 0x2003U,
    kOpLeSetRandomAddress   = 0x2005U,
    kOpLeCreateConn         = 0x200DU,
    kOpLeAddDeviceToResList = 0x2027U,
    kOpLeRemoveFromResList  = 0x2028U,
    kOpLeClearResList       = 0x2029U,
    kOpLeSetAddrResEnable   = 0x202DU,
    kOpLeSetAdvSetRandAddr  = 0x2035U,
    kOpLeSetExtAdvParams    = 0x2036U,
    kOpLeSetExtAdvData      = 0x2037U,
    kOpLeSetExtScanRespData = 0x2038U,
    kOpLeSetExtAdvEnable    = 0x2039U,
    kOpLeReadNumAdvSets     = 0x203BU,
    kOpLeSetExtScanParams   = 0x2041U,
    kOpLeSetExtScanEnable   = 0x2042U,
    kOpLeExtCreateConn      = 0x2043U,

    // Realtek USB vendor HCI commands (btrtl / rtkbt).
    kOpRtlReadRomVersion    = 0xFC6DU,
    kOpRtlDropFirmware      = 0xFC66U,
};

// BT Core 5.0 LE Feature bits (Page 0).
constexpr uint64_t kLeFeat2MPHY           = 1ULL << 8;
constexpr uint64_t kLeFeatExtAdvertising  = 1ULL << 12;
constexpr uint64_t kLeFeatPeriodicAdv     = 1ULL << 13;
constexpr uint64_t kLeFeatLlPrivacy       = 1ULL << 6;

enum class ExtAdvCapability : uint8_t {
    Unsupported = 0, // Must translate/emulate over Legacy Advertising
    NativeSingleSet = 1,
    NativeMultiSet  = 2,
};

struct ChipIdentity {
    uint16_t vid;
    uint16_t pid;
};

constexpr bool isRtl8822ceUsbController(uint16_t vid, uint16_t pid) {
    return (vid == 0x0BDAU && (pid == 0xB00CU || pid == 0xB00AU || pid == 0xC123U)) ||
           (vid == 0x13D3U && (pid == 0x3548U || pid == 0x3549U)) ||
           (vid == 0x1358U && pid == 0xC123U);
}

constexpr ExtAdvCapability classifyLeExtAdvSupport(uint64_t leFeatures, uint8_t numAdvSets) {
    if ((leFeatures & kLeFeatExtAdvertising) == 0ULL || numAdvSets == 0U)
        return ExtAdvCapability::Unsupported;
    return numAdvSets >= 2U ? ExtAdvCapability::NativeMultiSet : ExtAdvCapability::NativeSingleSet;
}

constexpr bool needsWarmBootDropFirmware(uint16_t lmpSubver, uint8_t errCode) {
    // RTL8822C (0x8822) often keeps RAM firmware wedged across warm reboots.
    return lmpSubver == 0x8822U && errCode != 0U;
}

// Tracks per-advertising-handle random addresses so multi-set AirDrop / Handoff
// BLE beacons never stomp on each other's RPA and always set address before enable.
class AdvSetAddressCache {
public:
    static constexpr uint8_t kMaxHandles = 8U;

    void reset() {
        for (uint8_t i = 0; i < kMaxHandles; ++i) {
            slots_[i].valid = false;
            slots_[i].sentToController = false;
            memset(slots_[i].addr, 0, sizeof(slots_[i].addr));
        }
    }

    void recordAddress(uint8_t handle, const uint8_t addr[6], bool sentNow) {
        if (handle >= kMaxHandles || !addr) return;
        const bool changed = !slots_[handle].valid || memcmp(slots_[handle].addr, addr, 6U) != 0;
        memcpy(slots_[handle].addr, addr, 6U);
        slots_[handle].valid = true;
        if (changed || sentNow) {
            slots_[handle].sentToController = sentNow;
        }
    }

    bool shouldReassertBeforeEnable(uint8_t handle, uint8_t outAddr[6]) const {
        if (handle >= kMaxHandles || !outAddr) return false;
        if (!slots_[handle].valid || slots_[handle].sentToController) return false;
        memcpy(outAddr, slots_[handle].addr, 6U);
        return true;
    }

    void markSent(uint8_t handle) {
        if (handle < kMaxHandles && slots_[handle].valid)
            slots_[handle].sentToController = true;
    }

private:
    struct Slot {
        uint8_t addr[6] {};
        bool valid {false};
        bool sentToController {false};
    };
    Slot slots_[kMaxHandles] {};
};

// Strips Filter_Duplicates bit when scanning for AirDrop/Continuity NeedsCLink updates
// on controllers whose duplicate filter only keys by MAC address rather than adv payload.
constexpr uint8_t adjustExtScanEnableFilterDuplicates(uint8_t scanEnable, uint8_t filterDuplicates, bool forceNoFilter) {
    if (scanEnable == 0U || !forceNoFilter) return filterDuplicates;
    return 0U;
}

} // namespace Real88BLE
