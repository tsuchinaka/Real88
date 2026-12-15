#pragma once

#include <stdint.h>

namespace Real88BT {

/// Encode the Realtek HCI download fragment index byte.
/// Bit 7 (0x80) is reserved strictly for the final fragment.
inline uint8_t makeSendFragmentIndex(uint8_t fragIndex, bool lastFragment)
{
    uint8_t index = static_cast<uint8_t>(fragIndex & 0x7fU);
    if (lastFragment) {
        index |= 0x80U;
    }
    return index;
}

/// Advance the Realtek firmware download fragment index cleanly past 0x7f.
/// Realtek's ROM bootloader rejects bit 7 on non-final chunks and expects
/// sequences > 127 fragments to wrap to 0x01 rather than 0x80.
inline uint8_t nextFragmentIndex(uint8_t fragIndex)
{
    uint8_t next = static_cast<uint8_t>((fragIndex & 0x7fU) + 1U);
    if (next > 0x7fU) {
        next = 0x01U;
    }
    return next;
}

} // namespace Real88BT
