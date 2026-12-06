#!/usr/bin/env python3
"""Live macOS diagnostic snapshot for RTL8822CE Wi-Fi, AWDL, USB BT (HS10), and BLE."""

import json
import re
import subprocess
import sys


def run(cmd):
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    return p.stdout


def main():
    print("=== Real88 Hardware & Stack Diagnostic ===")

    # 1. Loaded kexts
    loaded = run(["kmutil", "showloaded", "--variant-suffix", "release"])
    relevant = [
        line.strip()
        for line in loaded.splitlines()
        if re.search(r"rtw88|real88|realtekbt|bluetool|ioskywalk|io80211|amfipass|lilu", line, re.I)
    ]
    print("\n[Loaded Kexts]")
    for line in relevant:
        print(" ", line)

    # 2. AirportRTW88 / AWDL IORegistry counters
    rtw = run(["ioreg", "-r", "-c", "AirportRTW88", "-l", "-w", "0"])
    awdl_lines = [
        line.strip()
        for line in rtw.splitlines()
        if re.search(r"\"(DriverBuild|RADIO_|AWDL_[^\"]+)\"\s*=", line)
    ]
    print("\n[Wi-Fi & AWDL Counters]")
    if awdl_lines:
        for line in sorted(set(awdl_lines)):
            print(" ", line)
    else:
        print("  AirportRTW88 node not present")

    # 3. awdl0 interface
    awdl_if = run(["ifconfig", "awdl0"])
    print("\n[awdl0 Interface]")
    print("  " + awdl_if.replace("\n", "\n  ").strip() if awdl_if else "  awdl0 absent")

    # 4. USB Bluetooth & HS10 port health
    usb_tree = run(["ioreg", "-p", "IOUSB", "-w", "0"])
    bt_usb = [l.strip() for l in usb_tree.splitlines() if re.search(r"bluetooth|realtek|0bda", l, re.I)]
    print("\n[USB Bus Bluetooth Presence]")
    print("\n".join("  " + l for l in bt_usb) if bt_usb else "  0BDA:B00C NOT present on USB bus (check warm-boot HS10 lockup)")

    ports = run(["ioreg", "-r", "-c", "AppleUSBHostPort", "-w", "0"])
    m = re.search(r"HS10@[^\n]+(?:\n[^\n]*){0,15}", ports)
    if m:
        print("\n[HS10 Internal BT Port]")
        for l in m.group(0).splitlines():
            if any(k in l for k in ("HS10@", "UsbConnector", "kPortStatAddressFailureCount", "kPortStatEnumerationFailureCount")):
                print(" ", l.strip())

    # 5. Real88BLE root telemetry
    root_props = run(["ioreg", "-d", "1", "-l", "-w", "0"])
    ble_lines = [
        line.strip()
        for line in root_props.splitlines()
        if re.search(r"\"Real88BLE[^\"]*\"\s*=", line)
    ]
    print("\n[Real88BLE Telemetry]")
    if ble_lines:
        for line in sorted(set(ble_lines)):
            print(" ", line)
    else:
        print("  Real88BLE properties not present in IORegistry root")

    # 6. system_profiler Bluetooth summary
    bt_prof = run(["system_profiler", "SPBluetoothDataType", "-json"])
    try:
        data = json.loads(bt_prof).get("SPBluetoothDataType", [{}])[0].get("controller_properties", {})
        print("\n[Bluetooth Controller]")
        for k in ("controller_address", "controller_state", "controller_chipset", "controller_firmwareVersion", "controller_vendorID", "controller_transport"):
            print(f"  {k}: {data.get(k, '?')}")
    except Exception:
        pass


if __name__ == "__main__":
    main()
