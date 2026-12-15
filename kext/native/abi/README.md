# Tahoe 26.7 native IO80211 ABI headers

Files in `abi/tahoe/` are slot-exact class declarations generated from the macOS 26.7
kernel collection (same layout across 25G241 / 25G332 / 25G342 / 25G416). They are
adapted from `watchthelight-labs/WTLWireless` `abi/25G332` (ISC, Copyright (c)
watchthelight); `iface_stubs.inc` was renamed for `Real88WiFiMenuIf` and the
generated trace helper names.

- Class sizes are checked with `static_assert` at compile time (for example
  `sizeof(IO80211Controller) == 0x128`, `sizeof(IO80211InfraProtocol) == 0x130`).
- Runtime `Real88WiFiMenu::probe()` checks `version` for an allowlisted xnu tag and
  verifies every guarded class size via `OSMetaClass::getClassSize()`; on any mismatch
  the plugin declines and the core keeps its Ethernet fallback.
- The allowlist lives in `kext/native/Info.plist` under `Real88NativeAbi.Builds`.
- If a future macOS update changes these classes, update the allowlist (and headers)
  only from the new build's own kernel collection; never force-load on an unverified
  build.
