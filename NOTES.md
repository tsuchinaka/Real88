# Real88 technical notes

## Tested configuration

- Machine: HP 240 G8, Intel Core i3-1115G4.
- OS: macOS Tahoe 26.7.3, build 25G342, x86_64.
- Wireless card: Realtek RTL8822CE combo, PCI Wi-Fi 10EC:C822, USB Bluetooth 0BDA:B00C.
- OpenCore dependencies: Lilu 1.7.2, BlueToolFixup 2.8.1 (macOS 26-compatible build; kept external, not bundled).
- Verified live:
  - Native Wi-Fi front end (Real88FrontEnd=native) with macOS Wi-Fi menu; WPA2 join, DHCP lease, default route, and internet access.
  - Warm reboot without a full power-off: boot-time radio reset completes before USB enumeration; Real88BT loader reports Real88BTState=ready, Real88BTFwName=rtl8822cu_fw.bin, Real88BTLmpSubver=34850, Real88BTProjectId=13, Real88BTDownloadLastIndex=20, Real88BTBootResetPinBefore=1, Real88BTBootResetPinLow=0, Real88BTBootResetPinAfter=1.
  - Patched Bluetooth firmware v55650 c11110 running (not ROM fallback v34850 c12); controller State On, chipset THIRD_PARTY_DONGLE.
  - Bluetooth Classic discovery and pairing with a JBL Grip speaker; A2DP streaming active and speaker selected as default audio output.
  - Wi-Fi remained connected and active while Bluetooth Classic audio was streaming (Wi-Fi/Bluetooth coexistence active).

## Design notes

### Unified bundle

Real88 is one OpenCore kext bundle with two nested plugins:

    Real88.kext                                   com.tsuchinaka.Real88
    Real88.kext/Contents/PlugIns/Real88WiFiMenu.kext   com.tsuchinaka.Real88.WiFiMenu
    Real88.kext/Contents/PlugIns/Real88Bluetooth.kext  com.tsuchinaka.Real88.Bluetooth

OpenCore requires one Kernel > Add entry per bundle and plugin, with the core loaded before its plugins.

### Bluetooth firmware loader

- Real88Bluetooth matches Realtek USB Bluetooth devices including 0BDA:B00C (RTL8822CE/RTL8822CU USB).
- It opens IOUSBHostDevice before setConfiguration and closes its device/interface sessions after firmware download so bluetoothd and Apple USB HCI transport can claim the controller.
- HCI command synchronization filters up to 32 interrupt-IN events and matches Command Complete by opcode, skipping unrelated/command-status events.
- Firmware is parsed from an embedded rtl8822cu_fw.bin table (project ID 13, ROM version 3) and downloaded in 252-byte HCI fragments with the Realtek index wrap (0x7f -> 0x01) and 0x80 final flag.
- The BLE companion was removed. Real88 does not patch bluetoothd for AirDrop/AWDL.

### Warm-reboot USB recovery

After a warm reboot where Bluetooth had been active, the RTL8822CE USB Bluetooth function can fail xHCI enumeration until a full power-off. The always-matched Real88BluetoothBoot service (IOResources) runs the HP DSDT radio reset early on every boot:

    \_SB.BTRK(0)  -> wait 200 ms -> \_SB.BTRK(1)

It runs once before xHCI enumerates HS10 (around 1.5-5 s after boot on the tested machine), holding BT reset/disable low for 500 ms before releasing BT_EN and waiting 400 ms. It does not issue a late retry after USB enumeration starts, because resetting during firmware download aborts it and leaves the controller in ROM fallback. In addition, Real88BluetoothBoot registers a priority sleep/wake interest and performs the same BTRK(0)->BTRK(1) reset on system restart/power-off, so a controller with active Bluetooth links is quiesced and reset before a warm reboot. Diagnostics are published on the IORegistry root: Real88BTBootReset, Real88BTBootResetBTRK0/1, Real88BTBootResetPinBefore/Low/After (GBTR pin readback), Real88BTBootResetReady, Real88BTBootResetStartMs/EndMs.

Observed failure mode fixed by this: after a boot where the JBL speaker was actively connected/streaming, one warm reboot still left HS10 in enumeration failure (kernel log: HS10 createDevice failed 0xe00002bc x8; port stats ConnectCount=8, AddressFailureCount=8, EnumerationFailureCount=8) even though the early BTRK pulse reported success. Resetting the radio at shutdown/restart and lengthening the low pulse prevents the wedge on the next boot.

### Wi-Fi/Bluetooth coexistence

The RTL8822CE shares radio/antenna hardware between Wi-Fi and Bluetooth. Real88 keeps hardware coexistence active by default so the combo firmware and hardware PTA arbitrate Wi-Fi and Bluetooth traffic.

The previous default forced rtw88 wifi_only mode (clearing efuse.btcoex), which calls the WLAN-only antenna path (GNT_BT forced low, antenna path WLG). BLE scanning could still see very close advertisers, but Bluetooth Classic inquiry returned zero devices and pairing was impossible. The -real88coex boot argument fixed this live; the source now enables coexistence by default. -real88coex is retained as a legacy no-op, and -real88wifionly restores the old debug workaround (which breaks Classic Bluetooth).

### Reconnect and connection-failure handling

- Authentication/association failures (AP rejection, timeout, TX failure, scan busy, deauth during setup) notify the native front end immediately as a failed join instead of waiting for the 30 s join timeout, so macOS can retry promptly. Auth timeouts are limited to three attempts.
- AP deauth/disassoc and local disconnects perform full teardown (keys/BlockAck/STA release, bss and vif assoc/aid cleared, link-down callback). Silent AP loss without a deauth frame has no separate watchdog.
- Successful and failed joins are counted in the native `Real88NativeJoin` property (`requests ok failed ... linkdowns ...`).

### Native Wi-Fi front end and ABI safety

- Real88WiFiMenu.kext subclasses private IO80211Family/IOSkywalkFamily classes. The ABI headers under kext/native/abi/tahoe are generated for the Tahoe 26.7 layout shared by builds 25G241, 25G332, 25G342, and 25G416.
- At probe time the plugin checks the kernel xnu tag and every guarded class size. On an unknown build it declines cleanly and the core falls back to an Ethernet interface controlled by rtw88ctl.
- Legacy Ventura/AirportRTW88, Real88Connect, and AWDL code were removed.

### External OpenCore requirements

- Lilu.kext and BlueToolFixup.kext are required and are not bundled. Use a BlueToolFixup build validated for the installed macOS bluetoothd; 2.8.1 was verified on 26.7.3 (25G342).
- NVRAM keys under 7C436110-AB2A-4BBB-A880-FE41995C9F82 must be added and deleted each boot by OpenCore:
  - bluetoothExternalDongleFailed = 00
  - bluetoothInternalControllerInfo = 0000000000000000000000000000 (14 zero bytes)

## Boot arguments

| Argument | Meaning |
| --- | --- |
| -real88coex | Legacy no-op; coexistence is active by default. |
| -real88wifionly | Force Wi-Fi-only coexistence (old workaround; breaks Classic Bluetooth). |
| -real88eth | Force Ethernet fallback front end. |
| -real88wifimenu=0 | Disable native Wi-Fi plugin; core uses Ethernet fallback. |
| -real88wifimenuif=0 | Native controller-only bring-up without a Wi-Fi interface. |
| real88wificand=0, real88wifilqm=0, real88wclready=1 | Native front-end debug toggles. |
| -real88btoff | Disable Bluetooth loader and boot radio reset. |
| -real88btresetoff | Keep Bluetooth loader but skip the boot ACPI radio reset (debug). |
| keepsyms=1 debug=0x100 | Recommended keep for symbolication if a panic occurs. |

## Known limitations

- macOS Tahoe 26.7+ only (MinKernel 25.6.0, MaxKernel 25.99.99). The native Wi-Fi plugin is ABI-gated to the tested Tahoe 26.7 layout; other builds fall back to Ethernet.
- Only the HP 240 G8 with RTL8822CE (10EC:C822 + 0BDA:B00C) has been tested. Other Realtek PCI/USB IDs present in the source/tables are untested.
- x86_64 only; ad-hoc signed for OpenCore injection. No Developer ID signature.
- BlueToolFixup.kext is an external dependency; compatibility depends on the installed macOS bluetoothd build.
- Bluetooth firmware download is volatile and repeats each boot. Real88 does not write to card flash or NVRAM by itself.
- AirDrop/AWDL and BLE extended-advertising helper functionality are intentionally unsupported.
- Wi-Fi/BT coexistence relies on the controller and bluetoothd being functional at boot. If Bluetooth is disabled or its firmware fails to load, use -real88wifionly only as a Wi-Fi debugging fallback.

## Diagnostics

    kmutil showloaded | grep -iE 'Real88|BlueToolFixup|Lilu'
    ioreg -r -c RTW88PCIDevice -l -w0 | grep Real88FrontEnd
    ioreg -d 1 -l -w0 | grep Real88BT
    python3 tools/real88_diag.py
    system_profiler SPAirPortDataType
    system_profiler SPBluetoothDataType

Expected Bluetooth loader values on a healthy boot: Real88BTState=ready, Real88BTReady=Yes, Real88BTInitStage=ok, Real88BTSetupError=none, Real88BTBootReset=done, Real88BTFwName=rtl8822cu_fw.bin, Real88BTDownloadLastIndex=20, Real88BTBootResetPinBefore=1, Real88BTBootResetPinLow=0, Real88BTBootResetPinAfter=1.
