//
//  RtlBluetoothOps.cpp
//  RtlBluetoothFirmware
//
//  Created by GitHub Copilot on 2025/09/16.
//

#include "RtlBluetoothOps.hpp"
#include "Log.h"

OSDefineMetaClassAndStructors(RtlBluetoothOps, BtRtl)

bool RtlBluetoothOps::setup() {
    XYLog("Real88BT: setup firmware start\n");
    if (setupFirmware()) {
        return true;
    }
    XYLog("Real88BT: setupFirmware failed; issuing 0xFC66 drop_fw + 0x0C03 HCI_RESET and retrying\n");
    dropFirmwareAndReset();
    return setupFirmware();
}

bool RtlBluetoothOps::shutdown() {
    XYLog("Real88BT: shutdown -> dropFirmwareAndReset\n");
    return dropFirmwareAndReset();
}

bool RtlBluetoothOps::getFirmwareName(char *fwname, size_t len) {
    uint16_t lmp_subversion = 0;
    uint8_t hci_ver = 0;
    uint16_t hci_rev = 0;
    if (!readLocalVersion(&lmp_subversion, &hci_ver, &hci_rev)) {
        XYLog("RtlBluetoothOps: failed to read local version for firmware name\n");
        return false;
    }

    const char *name = NULL;
    bool requires_epatch_parse = true;
    if (!firmwareNameFromLmpSubversion(lmp_subversion, hci_ver, hci_rev, name, requires_epatch_parse)) {
        XYLog("RtlBluetoothOps: unsupported lmp_subversion 0x%04x\n", lmp_subversion);
        return false;
    }

    strlcpy(fwname, name, len);
    XYLog("RtlBluetoothOps: selected firmware %s for chip 0x%04x\n", fwname, lmp_subversion);
    return true;
}
