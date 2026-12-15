#include <cassert>
#include <cstdint>
#include <iostream>
#include "../bluetooth/RealtekBluetoothFirmware/RtlFragSeq.hpp"

int main() {
    uint8_t frag = 0;

    // Simulate a 200-fragment firmware transfer (like rtl8822cu_fw.bin + config > 32 KB).
    constexpr int kTotalFrags = 200;
    for (int i = 0; i < kTotalFrags; ++i) {
        const bool isLast = (i == kTotalFrags - 1);
        const uint8_t wire = Real88BT::makeSendFragmentIndex(frag, isLast);
        if (isLast) {
            assert((wire & 0x80U) == 0x80U);
        } else {
            // Bit 7 must never be set on non-final fragments (the upstream bug set 0x80 at chunk 128).
            assert((wire & 0x80U) == 0U);
        }

        if (i == 0) assert(wire == 0x00U);
        if (i == 127) assert(wire == 0x7fU);
        if (i == 128) assert(wire == 0x01U); // Wrapped past 0x7f -> 0x01
        if (i == 129) assert(wire == 0x02U);
        if (i == 199) assert(wire == (0x80U | 72U));

        frag = Real88BT::nextFragmentIndex(frag);
    }

    std::cout << "PASS: test_bt_frag_seq (200 chunks, wrap 0x7f -> 0x01, 0x80 final-only)\n";
    return 0;
}
