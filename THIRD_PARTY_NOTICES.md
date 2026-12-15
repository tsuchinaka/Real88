# Third-Party Notices

**Real88** is an independent project and is not an official release, continuation, or successor of AirPort_RTW88, Feixiao, RealtekBluetoothFirmware, WTLWireless, or itlmt7925Native.

## Components

1. **Linux rtw88 source (rtw88-stable/, GPL-2.0)**
   - Vendored from lwfinger/rtw88 (commit f1dd7c3), derived from the Linux kernel rtw88 driver by Realtek and contributors.
   - Used as the core Wi-Fi driver source and compiled into the Real88 core with macOS compatibility shims under wifi/src/compat/.
   - Upstream git metadata and upstream module-signing key files are not included in this repository.

2. **Real88 Wi-Fi integration (wifi/, kext/shared/)**
   - Linux rtw88 compatibility shims and macOS IOKit integration: GPL-2.0 / project terms.
   - xnoah222/Airport_RTW88 / Realtek AirPort Family integration (wifi/LICENSE, GPL-2.0 OR BSD-3-Clause for original driver wrapper files).
   - OpenIntelWireless/itlwm reference concepts (IOKit/80211 integration, GPL-2.0).
   - Acidanthera MacKernelSDK (BSD-3-Clause), fetched separately as a build dependency and not vendored here.
   - Realtek firmware blobs embedded in wifi/firmware/ and the Real88 Bluetooth firmware table, redistributed under Realtek firmware terms.

3. **Native Tahoe Wi-Fi front end (kext/native/)**
   - Adapted from watchthelight-labs/WTLWireless (src/native/WTLWirelessNative*.cpp/.hpp, abi/25G332/*.h, iface_stubs.inc, tools/kcabi generated headers), ISC License, Copyright (c) watchthelight. Original notice lines are preserved in adapted files.
   - Design and payload-layout references from ga403wm-hackintosh kexts/itlmt7925Native, BSD-3-Clause-Clear, Copyright (c) 2026 thanhnndev and contributors.
   - IO80211/Skywalk class declarations under kext/native/abi/tahoe are generated ABI facts for macOS Tahoe 26.7 (25G241 / 25G332 / 25G342 / 25G416); only declarations and sizes are included, no Apple binaries.

4. **Bluetooth firmware loader (bluetooth/, kext/bluetooth/)**
   - Fork of RealtekBluetoothFirmware (zxystd, thegwchr, GPL-3.0-only) with Real88 changes: early ACPI \_SB.BTRK radio reset (warm-reboot enumeration fix), USB open/close handoff to bluetoothd, 32-event HCI command synchronization, fragment-index wrap fix, and diagnostics.
   - Firmware data from linux-firmware rtl_bt/ (rtl8822cu_fw.bin) under Realtek firmware redistribution terms.
   - External runtime dependencies (not bundled): Acidanthera Lilu (BSD-3-Clause) and BlueToolFixup from acidanthera/BrcmPatchRAM and macOS 26-compatible downstream builds (BSD-3-Clause). BlueToolFixup must match the installed macOS 26.7.x bluetoothd; validate the loaded version.

5. **Packaging and tools**
   - kext/build.py, kext/verify_bundle.py, tests/, and tools/ are original Real88 integration code under GPL-3.0-only where applicable, unless a file states otherwise.
   - The root LICENSE is GNU GPL v3.0; wifi/LICENSE contains the Realtek AirPort Family Project License.

## Removed components

- ble-adv/ (Real88BLE.kext, BLE extended advertising / AWDL / AirDrop patches, informed by ForbiddenItlwm BTLEAdvFixup / BroadTek) and Real88Connect were removed. AirDrop, AWDL, and BLE extended-advertising companions are not supported by this project.
