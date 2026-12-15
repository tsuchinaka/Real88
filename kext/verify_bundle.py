#!/usr/bin/env python3
"""Offline verification of dist/Real88.kext (no loading, no root required).

Checks:
  * single Real88.kext bundle with core + nested Real88WiFiMenu/Real88Bluetooth plugins
  * Info.plist identities, versions, personalities, ABI allowlist, no legacy/ble-adv deps
  * Mach-O kext bundles, _kmod_info, no C++ runtime imports
  * every undefined symbol in each binary exists in the running kernel collection
    (or in the core kext for plugins), except Apple's non-exported reserved
    IONetworkController placeholder slots (same baseline as WTLWireless)
  * ad-hoc signature verifies
  * old ble-adv / Ventura IO80211 legacy sources are gone
"""
import argparse
import os
import plistlib
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
VERSION = "1.0.0"
IDS = {
    "core": "com.tsuchinaka.Real88",
    "native": "com.tsuchinaka.Real88.WiFiMenu",
    "bt": "com.tsuchinaka.Real88.Bluetooth",
}
BINS = [
    ("core", "Contents/MacOS/Real88", "Real88"),
    ("native", "Contents/PlugIns/Real88WiFiMenu.kext/Contents/MacOS/Real88WiFiMenu", "Real88WiFiMenu"),
    ("bt", "Contents/PlugIns/Real88Bluetooth.kext/Contents/MacOS/Real88Bluetooth", "Real88Bluetooth"),
]
PLISTS = [
    ("core", "Contents/Info.plist"),
    ("native", "Contents/PlugIns/Real88WiFiMenu.kext/Contents/Info.plist"),
    ("bt", "Contents/PlugIns/Real88Bluetooth.kext/Contents/Info.plist"),
]
ALLOWED_MISSING = re.compile(r"^__ZN19IONetworkController\d+_RESERVEDIONetworkController\d+Ev$")


def fail(msg):
    print("FAIL:", msg)
    sys.exit(1)


def run(args, check=True):
    r = subprocess.run([str(a) for a in args], text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if check and r.returncode != 0:
        raise RuntimeError(f"{' '.join(map(str, args))}\n{r.stdout}")
    return r.stdout


def nm_symbols(path, args):
    out = run(["nm", *args, str(path)])
    return out


def kc_defined_symbols():
    defs = set()
    for kc in [Path("/System/Library/KernelCollections/BootKernelExtensions.kc"),
               Path("/System/Library/KernelCollections/SystemKernelExtensions.kc")]:
        if not kc.exists():
            continue
        # nm lists every kext in the collection; take defined symbols (not U)
        for line in run(["nm", "-arch", "x86_64", str(kc)]).splitlines():
            p = line.split()
            if len(p) >= 3 and len(p[1]) == 1 and p[1] not in "Uu" and p[2] not in defs:
                defs.add(p[2])
    return defs


def defined_core_symbols(core_bin):
    syms = set()
    for line in nm_symbols(core_bin, ["-g"]).splitlines():
        p = line.split()
        if len(p) >= 3 and p[1] in "TtDdBbSsRr":
            syms.add(p[2])
    return syms


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("bundle", nargs="?", default=str(ROOT / "dist" / "Real88.kext"))
    ap.add_argument("--no-kc", action="store_true", help="skip kernel-collection symbol check")
    ap.add_argument("--no-codesign", action="store_true")
    args = ap.parse_args()
    bundle = Path(args.bundle).resolve()
    if not bundle.is_dir():
        fail(f"bundle not found: {bundle}")
    if bundle.name != "Real88.kext":
        fail(f"wrong bundle name {bundle.name}")

    # ---- layout / plists
    installed = sorted(p.relative_to(bundle).as_posix() for p in bundle.rglob("*.kext"))
    for required in ["Contents/PlugIns/Real88WiFiMenu.kext", "Contents/PlugIns/Real88Bluetooth.kext"]:
        if required not in installed:
            fail(f"missing nested kext {required}")
    if any("Real88BLE" in p or "Real88BT.kext" in p or "Real88WiFi.kext" in p for p in installed):
        fail(f"legacy kext present: {installed}")

    plists = {}
    for part, rel in PLISTS:
        p = bundle / rel
        if not p.is_file():
            fail(f"missing plist {rel}")
        plists[part] = plistlib.loads(p.read_bytes())
        pl = plists[part]
        if pl.get("CFBundleIdentifier") != IDS[part]:
            fail(f"{part}: wrong CFBundleIdentifier {pl.get('CFBundleIdentifier')}")
        if pl.get("CFBundleVersion") != VERSION or pl.get("CFBundleShortVersionString") != VERSION:
            fail(f"{part}: version mismatch")
        if pl.get("CFBundlePackageType") != "KEXT":
            fail(f"{part}: not KEXT package")
        if pl.get("LSMinimumSystemVersion") != "26.7":
            fail(f"{part}: LSMinimumSystemVersion is not 26.7 (Tahoe 26.7+ only)")

    core_pl = plists["core"]
    pers = core_pl["IOKitPersonalities"]
    if len(pers) != 1:
        fail("core must have exactly one personality")
    core_p = next(iter(pers.values()))
    if core_p["IOClass"] != "RTW88PCIDevice" or core_p["IOProviderClass"] != "IOPCIDevice":
        fail("core personality class/provider wrong")
    if "C82210EC" not in core_p["IOPCIMatch"]:
        fail("core does not match RTL8822CE 10EC:C822")
    if core_pl["OSBundleLibraries"].get("com.apple.iokit.IO80211FamilyLegacy"):
        fail("core still depends on IO80211FamilyLegacy")

    nat_pl = plists["native"]
    nat_p = next(iter(nat_pl["IOKitPersonalities"].values()))
    if nat_p["IOClass"] != "Real88WiFiMenu" or nat_p["IOProviderClass"] != "RTW88PCIDevice":
        fail("native personality must match RTW88PCIDevice as Real88WiFiMenu")
    if nat_p["IOMatchCategory"] == "IODefaultMatchCategory":
        fail("native personality must use its own match category")
    if nat_pl["OSBundleLibraries"].get("com.tsuchinaka.Real88") != VERSION:
        fail("native plugin does not depend on core version")
    libs = nat_pl["OSBundleLibraries"]
    if libs.get("com.apple.iokit.IO80211Family") != "12.0" or "com.apple.iokit.IO80211FamilyLegacy" in libs:
        fail("native plugin must link Tahoe IO80211Family 12.0, not Legacy")
    if libs.get("com.apple.iokit.IOSkywalkFamily") != "1.0" or libs.get("com.apple.driver.corecapture") != "1.0.4":
        fail("native plugin missing Skywalk/CoreCapture dependencies")
    if nat_p.get("Real88WiFiMenuEnabled") is not True or nat_p.get("Real88WiFiMenuInterface") is not True:
        fail("native plugin should be enabled with interface by default")
    abi = nat_p.get("Real88NativeAbi", {}).get("Builds", [])
    builds = {b.get("Build"): b for b in abi}
    required_builds = {"25G241": "xnu-12377.161.15.700.19~2",
                       "25G332/25G342": "xnu-12377.161.15.701.48~2",
                       "25G416": "xnu-12377.161.15.702.13~1"}
    for bname, xnu in required_builds.items():
        if bname not in builds or builds[bname].get("Xnu") != xnu:
            fail(f"ABI allowlist missing {bname} / {xnu}")
        sizes = builds[bname].get("Sizes", {})
        if sizes.get("IO80211Controller") != 296 or sizes.get("IO80211InfraProtocol") != 304 or sizes.get("IOSkywalkNetworkInterface") != 224:
            fail(f"ABI allowlist sizes wrong for {bname}")
    local = run(["uname", "-v"])
    m = re.search(r"xnu-[0-9.~]+", local)
    if m and not any(x[1] in local for x in [(b["Build"], b["Xnu"]) for b in abi]) and "~" in m.group(0):
        # This catches a build whose xnu tag is not allowlisted (the plugin would decline by design).
        fail(f"running kernel {m.group(0)} is not in the native ABI allowlist")
    local_build = run(["sw_vers", "-buildVersion"]).strip()
    if local_build == "25G342" and "25G332/25G342" not in builds:
        fail("local 25G342 not allowed")

    bt_pl = plists["bt"]
    bt_pers = bt_pl["IOKitPersonalities"]
    usb_pers = [p for p in bt_pers.values() if p.get("IOProviderClass") == "IOUSBHostDevice"]
    if len(usb_pers) != 1:
        fail(f"expected one USB bluetooth personality, got {len(usb_pers)}")
    bt_p = usb_pers[0]
    if bt_p["IOClass"] != "RealtekBluetoothFirmware":
        fail("bluetooth personality class wrong")
    if bt_p.get("idVendor") != 0x0BDA or 0xB00C not in bt_p.get("idProductArray", []):
        fail("bluetooth personality must match 0BDA:B00C")
    boot_p = bt_pers.get("Real88BluetoothBoot")
    if not boot_p:
        fail("missing Real88BluetoothBoot personality (boot-time BT radio reset)")
    if boot_p.get("IOClass") != "Real88BluetoothBoot" or boot_p.get("IOProviderClass") != "IOResources":
        fail("Real88BluetoothBoot personality class/provider wrong")
    if bt_pl["OSBundleLibraries"].get("com.apple.iokit.IOACPIFamily") != "1.4":
        fail("bluetooth plugin must link IOACPIFamily 1.4 for BTRK boot reset")
    if "Real88BLE" in str(bt_pl) or "com.tsuchinaka.Real88BT" in str(bt_pl):
        fail("legacy BT/BLE identity in bluetooth plist")

    # ---- binaries
    for part, rel, exe in BINS:
        p = bundle / rel
        if not p.is_file():
            fail(f"missing binary {rel}")
        hv = run(["otool", "-hv", str(p)])
        if "KEXTBUNDLE" not in hv:
            fail(f"{rel}: not MH_KEXT_BUNDLE")
        if "_kmod_info" not in nm_symbols(p, []):
            fail(f"{rel}: missing _kmod_info")
        raw = p.read_bytes()
        if IDS[part].encode() + b"\x00" not in raw or VERSION.encode() + b"\x00" not in raw:
            fail(f"{rel}: missing bundle id/version string")
        undef = run(["nm", "-u", str(p)])
        bad = [l.split()[-1] for l in undef.splitlines()
               if re.search(r"^__{2,3}(cxa_(?!pure_virtual)|Unwind|gxx_)|^__ZTV.*__cxxabiv|^__Znw|^__Zdl", l.split()[-1])]
        if bad:
            fail(f"{rel}: C++ runtime symbols not in kernel: {bad[:5]}")

    if not args.no_kc:
        kc_defs = kc_defined_symbols()
        core_defs = defined_core_symbols(bundle / "Contents/MacOS/Real88")
        for part, rel, exe in BINS:
            p = bundle / rel
            allowed = kc_defs | (core_defs if part != "core" else set())
            undef = sorted({l.split()[-1] for l in run(["nm", "-u", str(p)]).splitlines() if l.split()})
            missing = [s for s in undef if s not in allowed and not ALLOWED_MISSING.match(s)]
            if missing:
                fail(f"{rel}: {len(missing)} imports not in kernel collection/core: {missing[:8]}")
            print(f"PASS: {rel} imports resolved ({len(undef)} undefined, baseline reserved placeholders allowed)")

    # ---- signature
    if not args.no_codesign:
        r = subprocess.run(["codesign", "--verify", "--deep", "--strict", str(bundle)], text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if r.returncode != 0:
            fail(f"codesign verify failed: {r.stdout.strip()}")
        print("PASS: codesign --verify --deep --strict")

    # ---- removed legacy/AirDrop surface
    for gone in ["ble-adv", "wifi/src/compat/IOKit", "wifi/src/kext/AirportRTW88.cpp",
                 "wifi/src/kext/AirportRTW88AWDL.cpp", "wifi/src/kext/RTW88AWDLManager.cpp",
                 "wifi/Real88WiFi.plist"]:
        if (ROOT / gone).exists():
            fail(f"legacy path still present: {gone}")
    stubs = (ROOT / "kext/native/abi/tahoe/iface_stubs.inc").read_text()
    decls = len(re.findall(r"override;\s*// slot", stubs))
    defs = len(re.findall(r"^IOReturn Real88WiFiMenuIf::", stubs, re.M))
    if decls < 190 or defs < 150:
        fail(f"generated stub table incomplete (decls={decls}, defs={defs})")

    print("PASS: bundle structure, plists, ABI allowlist, binaries, legacy removal")
    print(f"OK: {bundle}")


if __name__ == "__main__":
    main()
