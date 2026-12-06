# Real88BLE (`Real88BLE.kext`)

`Real88BLE.kext` is the Lilu companion for Realtek RTL8822CE Bluetooth (`0x0BDA:0xB00C` / `0xC822` / `0xC123` / `0x13D3:0x3548`) on macOS Sequoia `15.7.x - 15.8.3 (24H241)`.

Because third-party USB Bluetooth dongles running under `BlueToolFixup` are classified by `/usr/sbin/bluetoothd` as chip ID `0` (`THIRD_PARTY_DONGLE`), Apple's daemon skips `LE_InitMultipleAdvertising`, disables per-set random addresses (`0x2035`), and skips extended scanning (`0x2041`/`0x2042`) and extended connection creation (`0x2043`), preventing AirDrop's multi-set Continuity beacons from starting.

## What `Real88BLE.kext` Does

1. **In-memory `/usr/sbin/bluetoothd` patching (`_cs_validate_page`):** enables extended advertising sets, extended scanning, per-set random address generation (`0x2035`), and extended create connection (`0x2043`) without modifying any file on the sealed APFS volume.
2. **APFS integrity rescue (`_apfs_vnop_verify`):** preserves original bytes of every patched page (including `BlueToolFixup`'s pages when loaded after `BlueToolFixup`) and feeds them back during block re-verification / re-validation so `bluetoothd` never dies with APFS error `94` or `Code Signature Invalid`.
3. **Realtek USB HCI & Interrupt Pipe Hooks (`IOUSBHostDevice::internalDeviceRequest` + `IOUSBHostPipe::io`):**
   - Isolates per-handle random addresses across advertising sets (`0x2036` / `0x2035` / `0x2039` / `0x203C` / `0x203D`) and refreshes active sets whenever `0x2005` rotates `bluetoothd`'s general RPA.
   - Waits briefly for injected `0x2035` completion before enabling sets (`0x2039`) and rewrites injected `0x2035` / `0x2001` Command Complete events into HCI NOPs (`0x0000`) preserving credit counts (informed by `FranciumOS-org/BroadTek`).
   - Sets LE Event Mask (`0x2001`) bit 12 (`LE Extended Advertising Report`) and sanitizes LL-Privacy-only `Own_Address_Type` (`0x02`/`0x03`) on `0x200D` / `0x2043` using cloned outbound `IOBufferMemoryDescriptor` buffers.

## Boot Arguments

- `-real88bleoff` / `-btleadvoff`: disable `Real88BLE` completely (recommended before macOS system updates).
- `-real88noscan`: skip extended scan patching and extended scan event mask bit.
- `-real88nodupfilter`: strip `Filter_Duplicates` on extended scans for faster Continuity payload updates.
- `-real88localkeys`: read paired LE keys from `System.keychain` instead of iCloud keychain fallback.
- `-real88irklist`: translate Broadcom `0xFCE9` IRK commands into standard BT 5.0 resolving-list commands (`0x2027`-`0x202D`).
- `-real88ownpublic`: force Public `Own_Address_Type` (`0x00`) on outgoing LE connections (`0x200D` / `0x2043`) via cloned outbound descriptors.
- `-real88noapfs`: skip `_apfs_vnop_verify` hook.

## Build & Host Tests

```sh
make test
make
```

## License

GPL-3.0-only (see [LICENSE](LICENSE)). Pattern engineering, APFS page verification, and USB/HCI transport hardening incorporate findings from `retropineaple/ForbiddenItlwm` (`BTLEAdvFixup`, GPL-3.0-only), `acidanthera/BrcmPatchRAM` (`BlueToolFixup`, BSD-3-Clause), and `FranciumOS-org/BroadTek` (MIT).
