# Real88.kext installation (OpenCore, macOS Tahoe 26.7+ / Darwin 25.6+)

> Target: HP 240 G8-class machine with RTL8822CE (`10EC:C822`) and USB Bluetooth `0BDA:B00C`.
> Applies only to macOS **26.7 or newer** (OpenCore `MinKernel 25.6.0`, `MaxKernel 25.99.99`).
> Keep a known-good EFI backup and another way online (Ethernet/USB tethering) before rebooting.

## 1. Build (optional; prebuilt bundle included)

A ready-to-use ad-hoc signed bundle is included at `dist/Real88.kext`. To rebuild from source:

```sh
cd Real88
git clone https://github.com/acidanthera/MacKernelSDK.git wifi/MacKernelSDK
make            # produces dist/Real88.kext (ad-hoc signed)
make test       # offline bundle/ABI/import verification + host tests
```

## 2. OpenCore `Kernel > Add` entries

Copy the whole `dist/Real88.kext` folder to `EFI/OC/Kexts/Real88.kext`. OpenCore loads nested plugins only when each has its own entry; order matters (core before plugins):

| Order | BundlePath | ExecutablePath | PlistPath | MinKernel | MaxKernel | Arch | Enabled |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | `Lilu.kext` | `Contents/MacOS/Lilu` | `Contents/Info.plist` | | | `x86_64` | true |
| 2 | `BlueToolFixup.kext` | `Contents/MacOS/BlueToolFixup` | `Contents/Info.plist` | `21.0.0` | | `x86_64` | true |
| 3 | `Real88.kext` | `Contents/MacOS/Real88` | `Contents/Info.plist` | `25.6.0` | `25.99.99` | `x86_64` | true |
| 4 | `Real88.kext/Contents/PlugIns/Real88WiFiMenu.kext` | `Contents/MacOS/Real88WiFiMenu` | `Contents/Info.plist` | `25.6.0` | `25.99.99` | `x86_64` | true |
| 5 | `Real88.kext/Contents/PlugIns/Real88Bluetooth.kext` | `Contents/MacOS/Real88Bluetooth` | `Contents/Info.plist` | `25.6.0` | `25.99.99` | `x86_64` | true |

Remove or disable old entries/kexts: `rtw88.kext`, `Real88BT.kext`, `Real88WiFi.kext`, `Real88BLE.kext`, `AirportItlwm.kext`, `itlwm.kext`, `AirportBrcmFixup.kext` and any Broadcom/Intel Bluetooth injectors that could claim the same devices. Do **not** load `IO80211FamilyLegacy.kext` or a replacement `IOSkywalkFamily.kext`: the native plugin targets Tahoe's stock `IO80211Family 12.0` + `IOSkywalkFamily 1.0`.

### BlueToolFixup note

Use a `BlueToolFixup.kext` build validated for macOS 26.7.x `bluetoothd` (tested on 26.7.3 = `25G342` with Lilu 1.7.2 and BlueToolFixup 2.8.1). Acidanthera 2.7.2 added macOS 26 support; macOS 26.7.x-compatible hotfix builds (2.7.6/2.8.1) are recommended. Do **not** enable BLE extended-advertising/AWDL patches; Real88 does not support AirDrop. Keep BlueToolFixup external (not bundled). Check what loaded after reboot:

```sh
kmutil showloaded | grep -iE 'Real88|BlueToolFixup|Lilu'
```

## 3. NVRAM keys (Bluetooth adoption)

Under `NVRAM > Add > 7C436110-AB2A-4BBB-A880-FE41995C9F82` **and** listed in `NVRAM > Delete` for the same GUID (OpenCore will not overwrite an existing value unless it is deleted first each boot):

- `bluetoothExternalDongleFailed` = Data `00`
- `bluetoothInternalControllerInfo` = Data `0000000000000000000000000000` (exactly 14 bytes, 28 hex chars)
- Recommended delete also: `bluetoothHostControllerSwitchBehavior`

Verify after reboot: `nvram -p | grep -i bluetooth` should show `bluetoothExternalDongleFailed` `%00` (if it is `%01`, `bluetoothd` has marked the dongle failed and fallen back to the UART placeholder).

## 4. Boot arguments

- Keep existing required boot-args (e.g. `keepsyms=1 debug=0x100`, XePlus args).
- Remove old `-real88ble*`, `-real88noscan`, `-real88nodupfilter`, `-real88localkeys`, `-real88irklist`, `-real88ownpublic`, `-real88noapfs`.
- Optional Real88 switches:
  - `-real88eth` — force Ethernet fallback front end (uses `rtw88ctl`, no system Wi-Fi panel)
  - `-real88wifimenu=0` — disable native Wi-Fi plugin (also triggers Ethernet fallback)
  - `-real88wifimenuif=0` — controller-only native bring-up (no Wi-Fi interface)
  - `real88wificand=0`, `real88wifilqm=0`, `real88wclready=1` — native front-end debugging toggles
  - `-real88btoff` — disable Bluetooth firmware loader (also skips boot radio reset)
  - `-real88btresetoff` — keep the Bluetooth firmware loader but skip the boot-time `\_SB.BTRK` radio power-reset pulse (debug only; not recommended)
  - `-real88coex` — legacy no-op; hardware Wi-Fi/BT coexistence is now active by default (required for Bluetooth Classic discovery/pairing)
  - `-real88wifionly` — force the old Wi-Fi-only coexistence workaround (debug/BT-disabled setups only; Classic BT will not find devices)

## 5. Reboot checks

```sh
# Loaded: expect Real88, Real88.WiFiMenu, Real88.Bluetooth lines and BlueToolFixup
kmutil showloaded | grep -iE 'Real88|BlueToolFixup|Lilu'

# Core front end selection: native (system Wi-Fi panel) or ethernet (fallback)
ioreg -r -c RTW88PCIDevice -l -w0 | grep -E 'Real88FrontEnd|Real88NativeAbiBuild|Real88NativeDeclined|Real88NativeVersion'

# Native front-end trace/state
ioreg -r -c Real88WiFiMenu -l -w0 | grep -E 'Real88Native'
ioreg -r -c Real88WiFiMenuIf -l -w0 | grep -E 'Real88Native|IO80211'

# Bluetooth boot reset + loader / root properties
ioreg -d 1 -l -w0 | grep -E 'Real88BT'
# Expect Real88BTBootReset=done, Real88BTBootResetBTRK0=0, Real88BTBootResetBTRK1=0, Real88BTBootResetPinBefore=1, Real88BTBootResetPinLow=0, Real88BTBootResetPinAfter=1, Real88BTBootResetReady=true, Real88BTState=ready

# System panels / CLIs
system_profiler SPAirPortDataType | head -40
networksetup -listallhardwareports
wdutil info
system_profiler SPBluetoothDataType | head -30
python3 tools/real88_diag.py
```

Bluetooth warm-reboot behavior: the `Real88BluetoothBoot` personality always loads with the plugin and power-cycles the RTL8822CE Bluetooth radio through HP DSDT `\_SB.BTRK` before USB enumeration each boot, so a warm reboot does not require a full power-off to bring Bluetooth back. The pulse is done once early (with an immediate single retry only if the ACPI call itself fails); no late reset is issued after enumeration starts, since that would abort firmware download and leave the controller in ROM fallback. If `Real88BTBootReset` reports `no-acpi-sb`/`partial`, the ACPI method failed and the machine may still need a full shutdown after Bluetooth has been active.

Expected once verified on hardware:

- `Real88FrontEnd = native`; no Ethernet port from Real88; a Wi-Fi interface (for example `en2`) appears in System Settings > Wi-Fi; scanning and joining WPA2 from the macOS Wi-Fi menu works; DHCP passes traffic; no `Wi-Fi 2` ghost service (factory MAC kept).
- `Real88BTState = ready`, `Real88BTReady = true`, firmware `v55650 c11110` (not ROM `v34850 c12`); System Settings > Bluetooth shows controller On with chipset `THIRD_PARTY_DONGLE` and a real address; Classic discovery/pairing and A2DP audio work while Wi-Fi stays connected (coexistence active by default).
- If the plugin declines (unsupported build / ABI mismatch), `Real88NativeDeclined` explains why and the core attaches Ethernet after ~5 s; Wi-Fi still works through `rtw88ctl`.

## 6. Bring-up ladder if native Wi-Fi misbehaves

1. Boot with `real88wifimenuif=0` (controller-only). Check `ioreg -r -c Real88WiFiMenu -l -w0 | grep Real88Native` for `ctl:base start ok`, `ctl:logger ok`, `ctl:fault reporter ok` and no panic.
2. Boot normally; verify scan results in the Wi-Fi menu / `Real88NativeScan`, then join.
3. Always keep `keepsyms=1 debug=0x100` and a backup EFI; capture `/Library/Logs/DiagnosticReports/*.panic` if anything crashes and symbolicate with the matching build.

## 7. Rollback

1. Mount EFI (`sudo diskutil mount disk0s1`), restore the backed-up `EFI/OC/Kexts` contents and `config.plist`, `sync`, unmount.
2. Or simply disable the three Real88 entries (and plugin entries) in `config.plist` and re-enable your previous kexts.
3. Nothing is written to the card's flash/NVRAM by Real88; Bluetooth firmware is volatile and reloaded by the loader each boot.
