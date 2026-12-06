// Kernel-free HCI command and IRK translation state machine for Real88BLE.
// Handles per-advertising-set random addresses, LE Event Mask Extended Adv /
// Enhanced Connection bits, and optional Broadcom 0xFCE9 IRK translation.
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "Real88BLEModel.hpp"

namespace R88BLE {

enum : uint16_t {
    kOpLeRemoveAdvSet   = 0x203CU,
    kOpLeClearAdvSets   = 0x203DU,
    kOpReadLocalVersion = 0x1001U,
    kOpVendorLeMeta     = 0xFCE9U,
};

enum : uint8_t {
    kIrkSubAdd          = 0x02U,
    kIrkSubRemove       = 0x03U,
    kIrkSubClear        = 0x04U,
    kEvtCommandComplete = 0x0EU,
};

enum : uint8_t {
    kIrkNone    = 0,
    kIrkAdd     = 1,
    kIrkRemove  = 2,
    kIrkClear   = 3,
    kIrkUnknown = 4,
};

inline uint16_t hciOpcode(const uint8_t *cmd, size_t len) {
    return (cmd && len >= 2U) ? static_cast<uint16_t>(cmd[0] | (static_cast<uint16_t>(cmd[1]) << 8)) : 0U;
}

constexpr bool isHciUsbCommand(uint8_t bmRequestType, uint8_t bRequest) {
    return (bmRequestType & 0x80U) == 0x00U &&
           (bmRequestType & 0x60U) == 0x20U &&
           bRequest == 0x00U;
}

inline void formatSetAdvRandomAddrCmd(uint8_t *out, uint8_t handle, const uint8_t addr[6]) {
    out[0] = static_cast<uint8_t>(kOpLeSetAdvSetRandAddr & 0xffU);
    out[1] = static_cast<uint8_t>(kOpLeSetAdvSetRandAddr >> 8);
    out[2] = 7U;
    out[3] = handle;
    for (unsigned i = 0; i < 6U; ++i)
        out[4 + i] = addr[i];
}

struct HciState {
    uint8_t generalAddress[6];
    bool haveGeneralAddress;
    uint8_t setAddress[32][6];
    uint32_t knownSetAddresses;
    uint32_t addressedSets;
    uint32_t existingSets;
    uint32_t randomOwnSets;
    uint32_t checkAtEnable;
};

enum : unsigned { kMaxPreEnableCmds = 4U };

struct HciAction {
    bool sendSetAddress;
    bool sendEventMask;
    bool rotatedRefresh;
    uint8_t output[11];
    size_t outputLength;
    uint8_t before[kMaxPreEnableCmds][10];
    uint8_t beforeHandle[kMaxPreEnableCmds];
    unsigned beforeCount;
};

// Track outgoing HCI commands for Realtek BT controllers and determine whether
// follow-up or pre-enable random-address / LE-event-mask commands must be issued.
inline HciAction onHciCommand(HciState &s, const uint8_t *hci, size_t len,
                              bool extendedScanning, bool irkList) {
    HciAction a {};
    if (!hci || len < 3U)
        return a;

    const uint16_t op = hciOpcode(hci, len);
    switch (op) {
    case kOpHciReset:
        s = HciState{};
        break;

    case kOpLeSetRandomAddress:
        if (len >= 9U) {
            const bool changed = !s.haveGeneralAddress || memcmp(s.generalAddress, hci + 3U, 6U) != 0;
            for (unsigned i = 0; i < 6U; ++i)
                s.generalAddress[i] = hci[3U + i];
            s.haveGeneralAddress = true;
            // When bluetoothd rotates its general RPA via 0x2005, re-arm any active
            // random-address advertising sets that were not given a handle-specific 0x2035
            // so the next 0x2039 enable pushes the fresh RPA down via 0x2035.
            if (changed && s.randomOwnSets != 0U) {
                s.addressedSets &= s.knownSetAddresses;
                s.checkAtEnable |= (s.randomOwnSets & ~s.knownSetAddresses);
                if ((s.randomOwnSets & ~s.knownSetAddresses) != 0U) {
                    a.rotatedRefresh = true;
                }
            }
        }
        break;

    case kOpLeSetAdvSetRandAddr:
        if (len >= 10U && hci[3] < 32U) {
            const uint8_t h = hci[3];
            for (unsigned i = 0; i < 6U; ++i)
                s.setAddress[h][i] = hci[4U + i];
            s.knownSetAddresses |= (1U << h);
            if ((s.existingSets & (1U << h)) != 0U)
                s.checkAtEnable &= ~(1U << h);
        }
        break;

    case kOpLeSetExtAdvParams:
        if (len >= 4U && hci[3] < 32U)
            s.existingSets |= (1U << hci[3]);
        if (len >= 14U && hci[3] < 32U) {
            const uint8_t h = hci[3];
            if (hci[13] == 1U) {
                s.randomOwnSets |= (1U << h);
                const bool haveOwn = (s.knownSetAddresses & (1U << h)) != 0U;
                if ((s.addressedSets & (1U << h)) == 0U && (s.haveGeneralAddress || haveOwn)) {
                    const uint8_t *chosen = haveOwn ? s.setAddress[h] : s.generalAddress;
                    s.addressedSets |= (1U << h);
                    s.checkAtEnable |= (1U << h);
                    a.sendSetAddress = true;
                    formatSetAdvRandomAddrCmd(a.output, h, chosen);
                    a.outputLength = 10U;
                }
            } else {
                s.randomOwnSets &= ~(1U << h);
                s.checkAtEnable &= ~(1U << h);
            }
        }
        break;

    case kOpLeSetExtAdvEnable:
        if (len >= 5U && hci[3] == 1U) {
            const unsigned numSets = hci[4];
            for (unsigned i = 0; i < numSets && (5U + 4U * i) < len && a.beforeCount < kMaxPreEnableCmds; ++i) {
                const uint8_t h = hci[5U + 4U * i];
                if (h >= 32U || (s.checkAtEnable & (1U << h)) == 0U)
                    continue;
                const bool haveOwn = (s.knownSetAddresses & (1U << h)) != 0U;
                if (!haveOwn && !s.haveGeneralAddress)
                    continue;
                s.checkAtEnable &= ~(1U << h);
                formatSetAdvRandomAddrCmd(a.before[a.beforeCount], h, haveOwn ? s.setAddress[h] : s.generalAddress);
                a.beforeHandle[a.beforeCount++] = h;
            }
        }
        break;

    case kOpLeRemoveAdvSet:
        if (len >= 4U && hci[3] < 32U) {
            const uint32_t mask = ~(1U << hci[3]);
            s.addressedSets &= mask;
            s.knownSetAddresses &= mask;
            s.existingSets &= mask;
            s.randomOwnSets &= mask;
            s.checkAtEnable &= mask;
            memset(s.setAddress[hci[3]], 0, 6U);
        }
        break;

    case kOpLeClearAdvSets:
        s.addressedSets = 0U;
        s.knownSetAddresses = 0U;
        s.existingSets = 0U;
        s.randomOwnSets = 0U;
        s.checkAtEnable = 0U;
        memset(s.setAddress, 0, sizeof(s.setAddress));
        break;

    case kOpLeSetEventMask: {
        // Byte 4 = EventMask bits 8..15:
        //  bit 1 (0x02): Event bit 9  = LE Enhanced Connection Complete
        //  bit 4 (0x10): Event bit 12 = LE Extended Advertising Report
        const uint8_t want = static_cast<uint8_t>((extendedScanning ? 0x10U : 0U) | (irkList ? 0x02U : 0U));
        if (want != 0U && len >= 11U && (hci[4] & want) != want) {
            a.sendEventMask = true;
            for (unsigned i = 0; i < 11U; ++i)
                a.output[i] = hci[i];
            a.output[4] |= want;
            a.outputLength = 11U;
        }
        break;
    }

    default:
        break;
    }
    return a;
}

struct IrkTranslation {
    uint8_t kind;
    uint8_t command[3U + 39U];
    size_t length;
};

inline IrkTranslation translateIrkCommand(const uint8_t *cmd, size_t len) {
    IrkTranslation t {};
    if (!cmd || len < 3U || hciOpcode(cmd, len) != kOpVendorLeMeta)
        return t;
    const size_t plen = cmd[2];
    t.kind = kIrkUnknown;
    if (plen < 1U || len < 3U + plen)
        return t;
    const uint8_t *p = cmd + 3U;
    switch (p[0]) {
    case kIrkSubAdd:
        if (plen != 24U)
            return t;
        t.command[0] = static_cast<uint8_t>(kOpLeAddDeviceToResList & 0xffU);
        t.command[1] = static_cast<uint8_t>(kOpLeAddDeviceToResList >> 8);
        t.command[2] = 39U;
        t.command[3] = p[17] ? 1U : 0U;
        memcpy(t.command + 4, p + 18, 6U);
        memcpy(t.command + 10, p + 1, 16U);
        memset(t.command + 26, 0, 16U);
        t.length = 42U;
        t.kind = kIrkAdd;
        return t;
    case kIrkSubRemove:
        if (plen != 8U)
            return t;
        t.command[0] = static_cast<uint8_t>(kOpLeRemoveFromResList & 0xffU);
        t.command[1] = static_cast<uint8_t>(kOpLeRemoveFromResList >> 8);
        t.command[2] = 7U;
        t.command[3] = p[1] ? 1U : 0U;
        memcpy(t.command + 4, p + 2, 6U);
        t.length = 10U;
        t.kind = kIrkRemove;
        return t;
    case kIrkSubClear:
        if (plen != 1U)
            return t;
        t.command[0] = static_cast<uint8_t>(kOpLeClearResList & 0xffU);
        t.command[1] = static_cast<uint8_t>(kOpLeClearResList >> 8);
        t.command[2] = 0U;
        t.length = 3U;
        t.kind = kIrkClear;
        return t;
    default:
        return t;
    }
}

static const uint8_t kIrkMarker[3] = {
    static_cast<uint8_t>(kOpReadLocalVersion & 0xffU),
    static_cast<uint8_t>(kOpReadLocalVersion >> 8),
    0U,
};

inline size_t rewriteIrkMarker(uint8_t *event, size_t length, uint8_t status, bool *matched = nullptr) {
    if (matched)
        *matched = false;
    if (!event || length < 6U || event[0] != kEvtCommandComplete || event[1] < 4U)
        return length;
    if (static_cast<uint16_t>(event[3] | (static_cast<uint16_t>(event[4]) << 8)) != kOpReadLocalVersion)
        return length;
    event[1] = 4U;
    event[3] = static_cast<uint8_t>(kOpVendorLeMeta & 0xffU);
    event[4] = static_cast<uint8_t>(kOpVendorLeMeta >> 8);
    event[5] = status;
    if (matched)
        *matched = true;
    return 6U;
}

inline int irkCompletionStatus(const uint8_t *event, size_t length, uint16_t opcode) {
    if (!event || length < 6U || event[0] != kEvtCommandComplete || event[1] < 4U)
        return -1;
    const uint16_t evOp = static_cast<uint16_t>(event[3] | (static_cast<uint16_t>(event[4]) << 8));
    return evOp == opcode ? event[5] : -1;
}

// Convert Command Complete of an injected HCI command (0x2035 / 0x2001) into an
// HCI NOP completion (opcode 0x0000) while preserving Num_HCI_Command_Packets.
inline size_t rewriteExtraCompletionToNop(uint8_t *event, size_t length, uint16_t expectedOpcode,
                                          bool *matched = nullptr) {
    if (matched)
        *matched = false;
    if (!event || length < 6U || event[0] != kEvtCommandComplete || event[1] < 4U)
        return length;
    const uint16_t evOp = static_cast<uint16_t>(event[3] | (static_cast<uint16_t>(event[4]) << 8));
    if (evOp != expectedOpcode)
        return length;
    event[1] = 3U;
    event[3] = 0x00U;
    event[4] = 0x00U;
    if (matched)
        *matched = true;
    return 5U;
}

// Rewrite Own_Address_Type in LE Create Connection (0x200D) / LE Extended Create
// Connection (0x2043) so LL-Privacy-only types (0x02/0x03) or all types when
// forcePublic is enabled cleanly fall back on controllers without hardware RL.
inline bool rewriteOwnAddrTypeConn(uint8_t *hci, size_t len, bool forcePublic) {
    if (!hci || len < 3U)
        return false;
    const uint16_t op = hciOpcode(hci, len);
    const uint8_t plen = hci[2];
    if (len < static_cast<size_t>(3U + plen))
        return false;

    size_t idx = 0;
    if (op == kOpLeCreateConn) {
        if (plen < 13U)
            return false;
        idx = 15U;
    } else if (op == kOpLeExtCreateConn) {
        if (plen < 2U)
            return false;
        idx = 4U;
    } else {
        return false;
    }

    const uint8_t cur = hci[idx];
    uint8_t next = cur;
    if (forcePublic && cur >= 0x01U) {
        next = 0x00U;
    } else if (cur >= 0x02U) {
        next = static_cast<uint8_t>(cur & 1U);
    }
    if (next == cur)
        return false;
    hci[idx] = next;
    return true;
}

} // namespace R88BLE
