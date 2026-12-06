# Real88 BLE / Continuity Module (`ble-adv/`)

This directory holds the host-testable Bluetooth Low Energy (BLE) Extended Advertising and Realtek HCI decision model (`Real88BLEModel.hpp`) and ASan/UBSan tests (`tests/test_real88_ble_model.cpp`), alongside the planned Lilu companion targeting `RTL8822CE` (`0BDA:B00C`) on macOS Sequoia `15.8.3 (24H241)`.

## Design goals

1. Track per-handle Random Addresses cleanly across AirDrop / Handoff advertising sets (`AdvSetAddressCache`).
2. Classify hardware LE Extended Advertising support (`0x2003` / `0x203B`) vs legacy translation requirements on Realtek USB controllers.
3. Detect RTL8822C (`0x8822`) warm-boot firmware lockups requiring `0xFC66` (`drop_fw`) + `0x0C03` (`HCI_RESET`).
4. Prepare safe runtime `bluetoothd` integration modeled after `ForbiddenItlwm/BTLEAdvFixup` (`GPL-3.0-only`) without colliding with `BlueToolFixup`.

## Host unit tests

```sh
clang++ -std=c++17 -O2 -Wall -Wextra -fsanitize=address,undefined tests/test_real88_ble_model.cpp -o /tmp/test_real88_ble_model
/tmp/test_real88_ble_model
```
