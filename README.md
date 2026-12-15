# Real88

Unified macOS **Tahoe 26.7+** driver for the Realtek **RTL8822CE** combo card (PCIe Wi-Fi 10EC:C822 + USB Bluetooth 0BDA:B00C), shipped as a single kernel extension bundle: **Real88.kext**.

Real88 provides native macOS Wi-Fi and Bluetooth support with no helper app or custom popup:

- **Wi-Fi:** native IO80211Controller / IO80211InfraProtocol over Skywalk/WCL. Use the built-in **macOS Wi-Fi menu and System Settings**. The core also keeps a legacy Ethernet fallback (rtw88ctl) for unsupported ABI builds or debugging.
- **Bluetooth:** USB firmware loader plus early boot and shutdown/restart ACPI radio resets for deterministic warm reboots. After firmware loading, macOS own Bluetooth stack handles pairing, audio, and HID through **System Settings > Bluetooth**. Lilu.kext and BlueToolFixup.kext stay external OpenCore kexts.
- **Wi-Fi/Bluetooth coexistence:** enabled by default. This is required for Bluetooth Classic discovery and pairing on the combo radio.
- **Scope:** Wi-Fi STA and ordinary Bluetooth only. AirDrop, AWDL, and the old BLE extended-advertising companion are removed and unsupported.

> **Tested configuration:** HP 240 G8 (Intel Core i3-1115G4) with RTL8822CE, running macOS Tahoe 26.7.3 (25G342), OpenCore with Lilu 1.7.2 and BlueToolFixup 2.8.1. Other hardware, firmware revisions, and macOS builds are untested.

## Prebuilt kext

A ready-to-use ad-hoc signed bundle is included in the repository at dist/Real88.kext.

| Component | Binary | Size | SHA-256 |
| --- | --- | ---: | --- |
| Core | Contents/MacOS/Real88 | 1,942,624 B | 4f2be92334bc010a68934d6aec7ad6508cc270f1070d294bb35805038e0be9c6 |
| Wi-Fi front end | Contents/PlugIns/Real88WiFiMenu.kext/Contents/MacOS/Real88WiFiMenu | 175,728 B | 7367ad0c96f26fdc0bf63e63c1cfad7d2b80ac764877f2cdc948caf3cab4cae4 |
| Bluetooth | Contents/PlugIns/Real88Bluetooth.kext/Contents/MacOS/Real88Bluetooth | 1,053,120 B | 5509df300ef38d1d2b4714b82099a663a1730e4791e34fd8984e8da0f57c5fef |

The bundle targets x86_64 and macOS Tahoe 26.7+ (OpenCore kernel range 25.6.0-25.99.99). It is ad-hoc signed for OpenCore kext injection; it is not Developer ID signed for installation into /System/Library/Extensions.

## Installation

1. Copy dist/Real88.kext to EFI/OC/Kexts/Real88.kext.
2. Add a Kernel > Add entry for the core and one for each nested plugin, in order:
   - Real88.kext
   - Real88.kext/Contents/PlugIns/Real88WiFiMenu.kext
   - Real88.kext/Contents/PlugIns/Real88Bluetooth.kext

   Keep Lilu.kext and a macOS 26-compatible BlueToolFixup.kext enabled before Real88. Use MinKernel 25.6.0, MaxKernel 25.99.99, Arch x86_64.
3. Add these NVRAM keys under 7C436110-AB2A-4BBB-A880-FE41995C9F82 (and list them in NVRAM > Delete so OpenCore overwrites them every boot):
   - bluetoothExternalDongleFailed = Data 00
   - bluetoothInternalControllerInfo = Data 0000000000000000000000000000 (14 zero bytes)
4. Disable old Real88/rtw88/Real88BT/Real88WiFi/Real88BLE entries and any other Wi-Fi/Bluetooth injectors for the same devices.
5. Reboot. No Real88 coexistence boot argument is required.

Full OpenCore setup, boot-argument reference, verification commands, troubleshooting, and rollback are in [kext/INSTALL.md](kext/INSTALL.md). Technical design notes, tested behavior, and known limitations are in [NOTES.md](NOTES.md).

## Repository layout

| Path | Purpose |
| --- | --- |
| dist/Real88.kext/ | Prebuilt unified bundle ready for EFI/OC/Kexts |
| kext/ | Unified build script, Info.plists, shared core API, native Tahoe Wi-Fi front end, ABI headers, bundle verifier, installation guide |
| kext/native/ | Native IO80211/Skywalk Wi-Fi menu front end and ABI-gated headers |
| wifi/ | Shared rtw88-based macOS Wi-Fi core, compatibility shims, embedded firmware blobs, rtw88ctl |
| rtw88-stable/ | Vendored Linux rtw88 driver source used by the build |
| bluetooth/ | Realtek USB Bluetooth firmware loader, boot reset service, firmware table |
| tests/ | Host tests for core API layout and Bluetooth firmware fragment sequencing |
| tools/ | real88_diag.py live diagnostics and install_to_efi.py OpenCore staging helper |

## Build from source

Requirements: macOS with Xcode Command Line Tools, plus Acidanthera MacKernelSDK:

    git clone https://github.com/acidanthera/MacKernelSDK.git wifi/MacKernelSDK
    make            # builds and ad-hoc signs dist/Real88.kext
    make test       # build + bundle/import/ABI verification + host tests
    make clean

rtw88-stable/ and the Realtek firmware blobs are vendored in the repository.

## Boot arguments

All defaults are automatic; no coexistence flag is needed.

| Boot argument | Effect |
| --- | --- |
| -real88coex | Legacy no-op. Hardware Wi-Fi/BT coexistence is active by default. |
| -real88wifionly | Force the old Wi-Fi-only coexistence workaround (debug/BT-disabled setups only; breaks Bluetooth Classic discovery). |
| -real88eth | Force the legacy Ethernet fallback front end instead of the native Wi-Fi panel. |
| -real88wifimenu=0 | Disable the native Wi-Fi plugin; core falls back to Ethernet. |
| -real88btoff | Disable the Bluetooth firmware loader and boot radio reset. |
| -real88btresetoff | Keep the Bluetooth loader but skip the early boot ACPI radio reset (debug only). |

Additional native front-end debug switches are documented in [kext/INSTALL.md](kext/INSTALL.md).

## Current status

- Native Wi-Fi panel, scan/join, DHCP, and internet access verified live on macOS Tahoe 26.7.3.
- Warm reboot verified with Real88BT boot radio reset + firmware v55650 c11110 loaded, controller On (THIRD_PARTY_DONGLE), and Bluetooth Classic pairing with a JBL Grip speaker (A2DP streaming active) while Wi-Fi stays connected.
- Bluetooth firmware is loaded on every boot and is volatile; nothing is written to card flash or NVRAM by Real88.

## Diagnostics

    kmutil showloaded | grep -iE 'Real88|BlueToolFixup|Lilu'
    ioreg -d 1 -l -w0 | grep Real88BT
    python3 tools/real88_diag.py
    system_profiler SPAirPortDataType
    system_profiler SPBluetoothDataType

## Credits and licensing

Real88 is an independent project, not an official release or continuation of AirPort_RTW88, Feixiao, RealtekBluetoothFirmware, WTLWireless, or itlmt7925Native. Root integration code, Bluetooth, and the native front end are provided under the GNU GPL v3.0 where applicable; native front-end files also adapt ISC-licensed WTLWireless and BSD-3-Clause-Clear itlmt7925Native code with notices preserved. Linux rtw88 is GPL-2.0. See [LICENSE](LICENSE), [wifi/LICENSE](wifi/LICENSE), and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
