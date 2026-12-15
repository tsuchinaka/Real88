#!/usr/bin/env python3
"""Live diagnostic snapshot for the unified Real88.kext (Tahoe 26.7+).

Reports loaded kexts, core front-end selection, native Wi-Fi menu state,
Bluetooth loader state / NVRAM, USB presence, and macOS Wi-Fi/Bluetooth panels.
No sudo required, no AirDrop/AWDL/BLE companion checks (those were removed).
"""
import json
import re
import subprocess


def run(cmd):
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    return p.stdout


def main():
    print("=== Real88 Unified Kext Diagnostic ===")

    print("\n[Loaded Kexts]")
    loaded = run(["kmutil", "showloaded", "--variant-suffix", "release"])
    for line in loaded.splitlines():
        if re.search(r"real88|rtw88|bluetool|lilu|io80211|ioskywalk", line, re.I):
            print(" ", line.strip())

    print("\n[Real88 Core / Front End]")
    core = run(["ioreg", "-r", "-c", "RTW88PCIDevice", "-l", "-w0"])
    keys = ("Real88FrontEnd", "Real88NativeAbiBuild", "Real88NativeDeclined",
            "Real88Version", "Real88RadioOn")
    found = False
    for line in core.splitlines():
        if any(f'"{k}"' in line for k in keys):
            print(" ", line.strip())
            found = True
    if not found:
        print("  RTW88PCIDevice node not present (Real88 core not loaded)")

    print("\n[Native Wi-Fi Menu Front End]")
    nat = run(["ioreg", "-r", "-c", "Real88WiFiMenu", "-l", "-w0"])
    shown = False
    for line in nat.splitlines():
        if re.search(r'"Real88Native(Last|Rejected|Version|AbiBuild|Chip|Calls|Declined)"', line):
            print(" ", line.strip()[:300])
            shown = True
    if not shown:
        print("  Real88WiFiMenu not active (declined by ABI guard, disabled, or Ethernet fallback)")
    nif = run(["ioreg", "-r", "-c", "Real88WiFiMenuIf", "-l", "-w0"])
    for line in nif.splitlines():
        if re.search(r'"Real88Native(Rx|Tx|Scan|Join|RadioLink|Datapath)"', line):
            print(" ", line.strip()[:300])

    print("\n[Bluetooth Loader]")
    bt = run(["ioreg", "-r", "-c", "RealtekBluetoothFirmware", "-l", "-w0"])
    btlines = [l.strip() for l in bt.splitlines() if re.search(r'"Real88BT', l)]
    root = run(["ioreg", "-d", "1", "-l", "-w0"])
    rootlines = [l.strip() for l in root.splitlines() if re.search(r'"Real88BT', l)]
    if btlines or rootlines:
        for l in (rootlines or btlines):
            print(" ", l[:300])
    else:
        print("  Real88Bluetooth not loaded / no Real88BT properties")

    print("\n[Bluetooth NVRAM]")
    nv = run(["nvram", "-p"])
    seen = False
    for line in nv.splitlines():
        if "bluetooth" in line.lower():
            print(" ", line.strip())
            seen = True
    if not seen:
        print("  no bluetooth NVRAM keys (OpenCore Delete+Add not applied?)")

    print("\n[USB Bluetooth Presence]")
    usb = run(["ioreg", "-p", "IOUSB", "-w0", "-l"])
    usb_lines = [l.strip() for l in usb.splitlines()
                 if re.search(r"Bluetooth Radio|0bda|Realtek", l, re.I)]
    print("\n".join("  " + l[:220] for l in usb_lines[:8]) if usb_lines else "  0BDA:B00C not present on USB bus")

    print("\n[Bluetooth Controller]")
    bt_prof = run(["system_profiler", "SPBluetoothDataType", "-json"])
    try:
        data = json.loads(bt_prof).get("SPBluetoothDataType", [{}])[0].get("controller_properties", {})
        for k in ("controller_address", "controller_state", "controller_chipset",
                  "controller_firmwareVersion", "controller_vendorID", "controller_transport"):
            print(f"  {k}: {data.get(k, '?')}")
    except Exception:
        print("  system_profiler SPBluetoothDataType unavailable")

    print("\n[Wi-Fi Panel Interfaces]")
    ap = run(["system_profiler", "SPAirPortDataType", "-json"])
    try:
        apdata = json.loads(ap).get("SPAirPortDataType", [])
        interfaces = apdata[0].get("spairport_airport_interfaces", []) if apdata else []
        if not interfaces:
            print("  no AirPort interfaces reported")
        for itf in interfaces:
            name = itf.get("_name", "?")
            cards = itf.get("spairport_airport_interfaces_airport_card", {})
            print(f"  {name}: {json.dumps(cards, sort_keys=True)[:220]}")
    except Exception:
        print("  system_profiler SPAirPortDataType unavailable")


if __name__ == "__main__":
    main()
