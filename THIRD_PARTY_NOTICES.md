# Third-Party Notices & License Compliance

**`Real88`** is a distinct, independent derivative project and community fork targeting Realtek `RTL8822CE` (`10EC:C822` + `0BDA:B00C`) Wi-Fi, Bluetooth, and macOS Continuity / AirDrop research. **It is NOT an official release, continuation, or successor of `AirPort_RTW88`, `Feixiao`, `RealtekBluetoothFirmware`, or `ForbiddenItlwm`.**

In compliance with Section 5 of the *Realtek AirPort Family Project License v1.0*, `Real88` uses a distinct project name, preserves all original upstream notices and `LICENSE` / `CREDITS.md` files inside their respective directories, and clearly separates original modifications:

1. **`wifi/` (`Real88WiFi.kext`, derived from `xnoah222/Airport_RTW88` and `Feixiao` by `thegwchr`):**
   - Original work governed by [wifi/LICENSE](wifi/LICENSE) (*Realtek AirPort Family Project License v1.0*) and [wifi/CREDITS.md](wifi/CREDITS.md).
   - Built against the Linux `rtw88` wireless driver (`lwfinger/rtw88`, **GPL-2.0**), Acidanthera `MacKernelSDK` (**BSD-3-Clause**), and `OpenIntelWireless/itlwm` (`wifi/src/compat/IOKit/80211/`, **APSL-2.0 / BSD-3-Clause / GPL** headers preserved), with AWDL/OpenAWDL bridge concepts (`GPL-2.0` / `BSD-3-Clause`).

2. **`bluetooth/` (`Real88BT.kext`, forked from `RealtekBluetoothFirmware` by `zxystd`, `thegwchr`, and `Nguyen12345tt`):**
   - Governed by [bluetooth/LICENSE](bluetooth/LICENSE) (**GPL-3.0-only**).
   - Firmware binaries under `bluetooth/RealtekBluetoothFirmware/fw/` carry Realtek redistribution notices matching `linux-firmware`.

3. **`ble-adv/` (`Real88BLE.kext`, informed by `retropineaple/ForbiddenItlwm` `BTLEAdvFixup`, `FranciumOS-org/BroadTek`, and Acidanthera `BrcmPatchRAM` `BlueToolFixup`):**
   - Governed by [ble-adv/LICENSE](ble-adv/LICENSE) (**GPL-3.0-only**; `Lilu` / `MacKernelSDK` headers remain **BSD-3-Clause**).
   - macOS `bluetoothd` memory pattern methodology and LE Extended Advertising / IRK HCI translation concepts originate from `BTLEAdvFixup` (`retropineaple/ForbiddenItlwm`, GPL-3.0-only).
   - `IOUSBHostDevice::internalDeviceRequest` chokepoint routing, `0x2005 -> 0x2035` pre-enable refresh & NOP completion rewriting, and cloned outbound `IOMemoryDescriptor` handling incorporate discoveries from `FranciumOS-org/BroadTek` (**MIT**).
