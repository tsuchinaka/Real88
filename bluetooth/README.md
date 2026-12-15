# Real88 Bluetooth firmware loader

USB firmware loader for Realtek Bluetooth controllers (RTL8822CE 0BDA:B00C and the other PIDs listed in kext/bluetooth/Info.plist). Built as the nested plugin Real88.kext/Contents/PlugIns/Real88Bluetooth.kext by kext/build.py.

Role: boot-time radio reset for warm reboots, parse and download the embedded Realtek firmware (FwRtl.cpp firmware table, rtl8822cu_fw.bin), probe LE capabilities, and release the USB device/interface to macOS native Bluetooth stack (bluetoothd + Apple USB HCI transport). Pairing, audio, and HID are handled by macOS; Lilu.kext and BlueToolFixup.kext remain required external OpenCore dependencies.

### Boot-time radio reset (warm-reboot fix)

After a warm reboot once Bluetooth has been active, the RTL8822CE BT USB function can fail enumeration at the xHCI port (SET_ADDRESS/enumeration failures; bluetoothd then falls back to the BCM UART placeholder and crash-loops) until a full power-off. The plugin therefore includes an always-matched Real88BluetoothBoot service (IOResources) that runs \_SB.BTRK(0) / \_SB.BTRK(1) (HP DSDT HS10 Bluetooth power-reset GPIO sequence) early on every boot, before XHCI enumerates HS10. If the ACPI evaluation itself fails it retries immediately once, still seconds before HS10 powers on; it never re-pulses after USB enumeration begins, because a late reset during firmware download leaves the controller in ROM fallback. The boot reset holds BTRK(0) low for 500 ms, releases BTRK(1), waits 400 ms, and records GBTR pin readback values. Real88BluetoothBoot also registers a priority sleep/wake interest and runs the same BTRK(0)->BTRK(1) pulse on system restart/power-off so an active Bluetooth controller is reset before a warm reboot. Diagnostics on the IORegistry root: Real88BTBootReset (started/done/partial/disabled/no-acpi-sb), Real88BTBootResetBTRK0/1, Real88BTBootResetPinBefore/Low/After, Real88BTBootResetReady (observed for 25 s), and boot timing properties. Disable the boot reset with -real88btresetoff (or disable the whole loader with -real88btoff).

### Firmware loading and handoff

- RealtekBluetoothFirmware opens the IOUSBHostDevice session before setConfiguration (required for control requests in IOUSBHostFamily), downloads the firmware patch, then closes the device session so bluetoothd/Apple USB HCI transport can claim the controller.
- BtRtl's HCI synchronization loops through up to 32 interrupt-IN events and returns only the Command Complete matching the sent opcode, tolerating stray/command-status/vendor events.
- Firmware download uses 252-byte fragments, index wrap 0x7f -> 0x01, and sets bit 7 only on the final fragment.
- Diagnostic properties on the IORegistry root and device include Real88BTInitStage, Real88BTSetupError, Real88BTFwName, Real88BTLmpSubver, Real88BTHciVer, Real88BTHciRev, Real88BTRomVer, Real88BTProjectId, Real88BTFwRawLen, Real88BTFwPatchLen, Real88BTDownloadLastIndex, Real88BTLEFeatures, Real88BTMaxAdvSets, and Real88BTExtAdvSupported.

### Coexistence

Wi-Fi/Bluetooth hardware coexistence is enabled by default in the Real88 Wi-Fi core. Do not force Wi-Fi-only mode (-real88wifionly) on a normal boot: that path starves Bluetooth Classic inquiry/pairing even with firmware loaded.

### Layout

- RealtekBluetoothFirmware/ - BtRtl, USBDeviceController, RtlBluetoothOps, Real88BluetoothBoot, FwRtl sources.
- scripts/generate_fw_data.py - regenerates FwRtl.cpp from fw/.
- tests/test_bt_frag_seq.cpp - fragment sequence host test (under repository root tests/).

The BLE extended-advertising companion (ble-adv/, Real88BLE.kext) was removed; AirDrop is not supported. The old standalone Real88BT.kext build and Makefile were replaced by the unified Real88.kext plugin.
