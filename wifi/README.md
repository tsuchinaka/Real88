# Real88 Wi-Fi core

Shared rtw88-based Wi-Fi driver sources used by the unified `Real88.kext` build (`kext/build.py`).

- `src/kext/RTW88PCIDevice.*` — PCIe IOKit driver; native front-end bridge (`Real88CoreApi.h`) plus Ethernet fallback (`IONetworkInterface` / `rtw88ctl`).
- `src/kext/RTW88IEEE80211.*` — 802.11 state machine, scan/join/WPA2/data path, firmware/PHY integration.
- `src/kext/RTW88UserClient.*` — `rtw88ctl` user client for the Ethernet fallback.
- `src/compat/` — Linux rtw88 compatibility shims (no Ventura `IOKit/80211` legacy headers; the native front end lives in `kext/native/`).
- `firmware/` — embedded Realtek firmware blobs (generated to `fw_blobs.c`).
- `ctl/` — `rtw88ctl` user-space tool for the Ethernet fallback path.

The old Ventura/AWDL `AirportRTW88` front end, `Real88WiFi.kext` target, and AWDL tests were removed when the unified Tahoe-native `Real88.kext` replaced them. Build/test from the repository root (`make`, `make test`).
