# Real88

Unified macOS Realtek `RTL8822CE` (`10EC:C822` Wi-Fi + `0BDA:B00C` Bluetooth) driver research, warm-reboot recovery, and AWDL / AirDrop enablement workspace.

> **Upstream attribution & independent fork notice:** `Real88` is an independent project (**not** an official release, continuation, or successor of `AirPort_RTW88`, `Feixiao`, `RealtekBluetoothFirmware`, or `ForbiddenItlwm`). It incorporates upstream open-source work under each component's respective license; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and [wifi/LICENSE](wifi/LICENSE).

## Hardware Target & Live Baseline

Verified development system: **HP 240 G8** (`i3-1115G4`, `macOS 15.8.3` build `24H241`, OpenCore, SMBIOS `MacBookPro16,2`):
- **PCIe Wi-Fi:** `RTL8822CE` (`vendor 0x10EC`, `device 0xC822`, `subsys 0x85F7`)
- **Internal USB Bluetooth:** `0x0BDA:0xB00C` on `HS10@14a00000` (`UsbConnector = 255`)

Baseline telemetry observed prior to `Real88` fixes:
- Wi-Fi STA (`AirPort_RTW88` `2.0.0`) connects on 5 GHz `802.11ac` and instantiates `awdl0`, receiving peer AWDL Action frames (`AWDL_ACTION_RX`), while AWDL TX (`AWDL_APPLE_AF_TX = 0`, `AWDL_DATA_TX = 0`) and `AWDL_BSD_ERROR_SELECTOR = 103` remain incomplete.
- Warm reboots frequently leave `0BDA:B00C` wedged on `HS10` (`kPortStatAddressFailureCount = 8`, `kPortStatEnumerationFailureCount = 16`, controller fallback `Address: NULL / State: Off`).
- AirDrop on non-Apple controllers requires all three layers working together: persistent USB BT enumeration across warm reboots, `bluetoothd` BLE Extended Advertising + duplicate-filter/IRK handling, and bidirectional `awdl0` TX/RX + Wi-Fi/BT coexistence (`coex`).

## Repository Structure

| Path | Component | Upstream Base & Role |
| --- | --- | --- |
| [`wifi/`](wifi/) | PCIe Wi-Fi & `awdl0` (`Real88WiFi.kext`) | Independent build (`com.tsuchinaka.Real88WiFi` `0.1.0`) derived from `xnoah222/Airport_RTW88` + `lwfinger/rtw88` (GPL-2.0) + `OpenIntelWireless/itlwm` (`IOKit/80211`) + `MacKernelSDK` (BSD-3-Clause). Implements `APPLE80211_IOC_CURRENT_NETWORK` (`103`), bounded off-channel AWDL TX window, and opt-in `-real88coex` BT coexistence. |
| [`bluetooth/`](bluetooth/) | USB Firmware & Warm-Boot Recovery (`Real88BT.kext`) | Fork (`com.tsuchinaka.Real88BT` `1.0.0`) of `RealtekBluetoothFirmware` (`BtRtl`, `rtl8822cu_fw.bin`, GPL-3.0-only). Fixes warm-reboot `0xFC66` (`drop_fw`) + `0x0C03` (`HCI_RESET`) recovery, `>127` fragment wrap (`0x7f -> 0x01`), USB interrupt race, bulk buffer leak, and clean `IOUSBHostInterface` handoff. |
| [`ble-adv/`](ble-adv/) | BLE Advertising Companion (`Real88BLE.kext`) | Lilu companion (`com.tsuchinaka.Real88BLE` `0.1.0`, macOS Sequoia `15.x`, GPL-3.0-only) patching `/usr/sbin/bluetoothd` (`24H241`) in RAM for LE Extended Advertising/Scan/Random Address + APFS verify rescue, plus USB HCI hooks and host ASan/UBSan tests (`Real88BLEModel.hpp`). |
| [`tools/`](tools/) | Diagnostics | [real88_diag.py](tools/real88_diag.py) snapshots loaded kexts, `awdl0`, `AirportRTW88` AWDL counters, USB `HS10` errors, and `SPBluetoothDataType` without `sudo`. |

## Quick Checks & Build

Run live hardware diagnostics:

```sh
python3 tools/real88_diag.py
```

Build and test Bluetooth firmware kext (`Real88BT.kext`):

```sh
cd bluetooth && make
clang++ -std=c++17 -O2 -Wall -Wextra -fsanitize=address,undefined \
  bluetooth/tests/test_bt_frag_seq.cpp -o /tmp/test_bt_frag_seq && /tmp/test_bt_frag_seq
```

Build and test Sequoia BLE companion (`Real88BLE.kext`):

```sh
cd ble-adv && make test && make
```

Boot-args for `Real88BLE.kext` (Sequoia `15.x`):
- `-real88bleoff`: disable `Real88BLE` cleanly (also recommended before macOS OTA updates)
- `-real88noscan`: skip Extended Scan patching
- `-real88nodupfilter`, `-real88localkeys`, `-real88irklist`: opt-in duplicate filter, keychain BLE keys, and IRK resolving-list translation
- `-real88ownpublic`: force Public `Own_Address_Type` (`0x00`) on outgoing LE connections (`0x200D` / `0x2043`)
- `-real88noapfs`: skip `_apfs_vnop_verify` rescue hook
- `-real88coex`: opt-in for `Real88WiFi` (`AirPort_RTW88` fork) to enable hardware Wi-Fi/BT coexistence

Build `Real88WiFi.kext` and run offline ABI/contract tests (requires `lwfinger/rtw88` + `MacKernelSDK` paths configured in `wifi/Makefile`):

```sh
cd wifi && make airport
python3 wifi/tests/verify_bundle.py wifi/build/out/Real88WiFi.kext
python3 wifi/tests/audit_offline.py wifi/build/out/Real88WiFi.kext
python3 wifi/tests/compare_airport_abi.py
```

Note on warm-rebooted USB BT: if `0BDA:B00C` already dropped off `HS10` on a prior warm reboot before installing `Real88BT.kext`, perform one full shutdown (`Apagar equipo`) followed by a cold power-on so the USB hub re-enumerates `0BDA:B00C`.

## License

- Repository integration code and Bluetooth/BLE modules are licensed under **GNU GPL v3.0** ([LICENSE](LICENSE)).
- `wifi/` retains the *Realtek AirPort Family Project License v1.0* ([wifi/LICENSE](wifi/LICENSE)) and third-party notices ([THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)).
