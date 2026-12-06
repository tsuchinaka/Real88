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
| [`wifi/`](wifi/) | PCIe Wi-Fi & `awdl0` | Fork of `xnoah222/Airport_RTW88` (`rtw88` Linux backend + `IO80211FamilyLegacy`/`IOSkywalkFamily` bridge + AWDL manager). Built with Linux `rtw88` (`thegwchr/rtw88-stable`, GPL-2.0) and `MacKernelSDK` (BSD-3-Clause). |
| [`bluetooth/`](bluetooth/) | USB Firmware & Warm-Boot Unstick | Fork of `RealtekBluetoothFirmware` (`BtRtl`, `rtl8822cu_fw.bin`, GPL-3.0). Compiles cleanly with Xcode CLT `-mkernel`; roadmap merges deterministic `0xFC66` (`drop_fw`) + `0x0C03` (`HCI_RESET`) recovery directly into driver lifecycle. |
| [`ble-adv/`](ble-adv/) | BLE Advertising Model & Lilu Companion | Host-testable C++17 model ([Real88BLEModel.hpp](ble-adv/Real88BLEModel.hpp)) and ASan/UBSan tests for LE Extended Advertising opcodes, per-handle Random Address tracking, and RTL8822C warm-boot heuristics (informed by `ForbiddenItlwm/BTLEAdvFixup`, GPL-3.0). |
| [`tools/`](tools/) | Diagnostics | [real88_diag.py](tools/real88_diag.py) snapshots loaded kexts, `awdl0`, `AirportRTW88` AWDL counters, USB `HS10` errors, and `SPBluetoothDataType` without `sudo`. |

## Quick Checks & Build

Run live hardware diagnostics:

```sh
python3 tools/real88_diag.py
```

Run `ble-adv` host unit tests (ASan + UBSan):

```sh
clang++ -std=c++17 -O2 -Wall -Wextra -fsanitize=address,undefined \
  ble-adv/tests/test_real88_ble_model.cpp -o /tmp/test_real88_ble_model && /tmp/test_real88_ble_model
```

Build the Bluetooth firmware loader kext (clean macOS Xcode CLT build):

```sh
cd bluetooth && make
```

See [wifi/README.md](wifi/README.md) and [wifi/.github/workflows/build.yml](wifi/.github/workflows/build.yml) for `rtw88-stable` + `MacKernelSDK` prerequisites when building `wifi/`.

## License

- Repository integration code and Bluetooth/BLE modules are licensed under **GNU GPL v3.0** ([LICENSE](LICENSE)).
- `wifi/` retains the *Realtek AirPort Family Project License v1.0* ([wifi/LICENSE](wifi/LICENSE)) and third-party notices ([THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)).
