#!/usr/bin/env python3
"""Stage dist/Real88.kext into an OpenCore EFI folder (offline, backup first).

Usage:
  sudo python3 tools/install_to_efi.py --efi /Volumes/EFI/EFI --backup-dir /path/to/backup
  python3 tools/install_to_efi.py --efi /tmp/test-efi/EFI --backup-dir /tmp/test-backup --allow-any-path

What it does:
  * backs up OC/config.plist and removes old Real88/rtw88 kexts (moved into backup)
  * copies dist/Real88.kext into OC/Kexts/
  * rewrites Kernel > Add: removes legacy rtw88/Real88BT/Real88WiFi/Real88BLE entries,
    inserts Real88 core + Real88WiFiMenu + Real88Bluetooth entries (core first, MinKernel
    25.6.0, MaxKernel 25.99.99, Arch x86_64)
  * ensures NVRAM Add/Delete for 7C436110-... has the two BlueToolFixup keys
  * strips old -real88ble* boot-arg tokens from boot-args
Does not touch files outside the given EFI folder and backup directory.
"""
import argparse
import plistlib
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUNDLE = ROOT / "dist" / "Real88.kext"
GUID = "7C436110-AB2A-4BBB-A880-FE41995C9F82"
OLD_NAMES = ["rtw88.kext", "Real88BT.kext", "Real88WiFi.kext", "Real88BLE.kext"]
NEW_ENTRIES = [
    ("Real88.kext", "Contents/MacOS/Real88"),
    ("Real88.kext/Contents/PlugIns/Real88WiFiMenu.kext", "Contents/MacOS/Real88WiFiMenu"),
    ("Real88.kext/Contents/PlugIns/Real88Bluetooth.kext", "Contents/MacOS/Real88Bluetooth"),
]


def make_entry(bundle_path, exe_path):
    return {
        "Arch": "x86_64",
        "BundlePath": bundle_path,
        "Comment": "Real88 unified kext (Tahoe 26.7+)" if bundle_path == "Real88.kext" else "Real88 plugin",
        "Enabled": True,
        "ExecutablePath": exe_path,
        "MaxKernel": "25.99.99",
        "MinKernel": "25.6.0",
        "PlistPath": "Contents/Info.plist",
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--efi", required=True, help="path to mounted EFI/EFI directory (contains OC/config.plist)")
    ap.add_argument("--backup-dir", required=True)
    ap.add_argument("--allow-any-path", action="store_true", help="for testing on a copied EFI tree")
    ap.add_argument("--bundle", default=str(BUNDLE))
    args = ap.parse_args()
    efi = Path(args.efi).resolve()
    oc = efi / "OC"
    cfg_path = oc / "config.plist"
    kexts = oc / "Kexts"
    bundle = Path(args.bundle).resolve()
    backup = Path(args.backup_dir).resolve()
    if not cfg_path.is_file():
        sys.exit(f"not an OpenCore EFI tree: {cfg_path} missing")
    if not bundle.is_dir():
        sys.exit(f"bundle missing: {bundle} (run make first)")
    if not args.allow_any_path and str(efi) != "/Volumes/EFI/EFI":
        sys.exit("refusing non-/Volumes/EFI/EFI path without --allow-any-path (safety)")
    backup.mkdir(parents=True, exist_ok=True)

    # backup config
    shutil.copy2(cfg_path, backup / "config.plist")
    cfg = plistlib.loads(cfg_path.read_bytes())

    # move old kexts to backup
    kexts.mkdir(parents=True, exist_ok=True)
    for old in OLD_NAMES:
        src = kexts / old
        if src.exists():
            dst = backup / old
            if dst.exists():
                shutil.rmtree(dst)
            shutil.move(str(src), str(dst))
            print("backed up old kext:", old)
    # replace Real88.kext
    dst = kexts / "Real88.kext"
    if dst.exists():
        oldbk = backup / "Real88.kext.previous"
        if oldbk.exists():
            shutil.rmtree(oldbk)
        shutil.move(str(dst), str(oldbk))
    shutil.copytree(bundle, dst)
    print("installed:", dst)

    # Kernel > Add rewrite
    kernel = cfg.setdefault("Kernel", {})
    adds = kernel.setdefault("Add", [])
    kept = []
    insert_at = None
    for e in adds:
        bp = e.get("BundlePath", "")
        if bp in OLD_NAMES or bp == "Real88.kext" or bp.startswith("Real88.kext/Contents/PlugIns/"):
            continue
        kept.append(e)
        if bp == "BlueToolFixup.kext":
            insert_at = len(kept)
    new = [make_entry(b, x) for b, x in NEW_ENTRIES]
    if insert_at is None:
        # put after Lilu if present, otherwise at end
        insert_at = len(kept)
        for i, e in enumerate(kept):
            if e.get("BundlePath") == "Lilu.kext":
                insert_at = i + 1
    adds[:] = kept[:insert_at] + new + kept[insert_at:]
    has_blue = any(e.get("BundlePath") == "BlueToolFixup.kext" and e.get("Enabled", True) for e in adds)
    if not has_blue:
        print("WARNING: BlueToolFixup.kext entry not found/enabled; macOS will not adopt a third-party Bluetooth controller")

    # NVRAM keys + boot-args cleanup
    nv = cfg.setdefault("NVRAM", {})
    add_nv = nv.setdefault("Add", {}).setdefault(GUID, {})
    add_nv["bluetoothExternalDongleFailed"] = b"\x00"
    add_nv["bluetoothInternalControllerInfo"] = b"\x00" * 14
    delete_nv = nv.setdefault("Delete", {}).setdefault(GUID, [])
    for k in ["bluetoothExternalDongleFailed", "bluetoothInternalControllerInfo"]:
        if k not in delete_nv:
            delete_nv.append(k)
    ba = add_nv.get("boot-args")
    if isinstance(ba, str):
        tokens = [t for t in ba.split() if not t.startswith(("-real88ble", "-real88noscan", "-real88nodupfilter",
                                                              "-real88localkeys", "-real88irklist", "-real88ownpublic",
                                                              "-real88noapfs", "-btleadv"))]
        add_nv["boot-args"] = " ".join(tokens)
        # ensure OpenCore actually applies updated boot-args
        if "boot-args" not in delete_nv:
            delete_nv.append("boot-args")
    # validate and write
    out = plistlib.dumps(cfg, fmt=plistlib.FMT_XML, sort_keys=False)
    plistlib.loads(out)
    cfg_path.write_bytes(out)
    # sanity: plutil
    import subprocess
    r = subprocess.run(["plutil", "-lint", str(cfg_path)], text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if r.returncode != 0:
        shutil.copy2(backup / "config.plist", cfg_path)
        sys.exit("plutil lint failed; restored config: " + r.stdout)
    print("config updated:", cfg_path)
    print("Kernel > Add order (Real88 area):")
    for e in adds:
        bp = e.get("BundlePath", "")
        if "Real88" in bp or bp in ("Lilu.kext", "BlueToolFixup.kext"):
            print(f"  {bp}  Enabled={e.get('Enabled')} MinKernel={e.get('MinKernel')} MaxKernel={e.get('MaxKernel')}")
    print("NVRAM bluetooth keys added/ensured under", GUID)
    print("done. Keep backup at", backup)


if __name__ == "__main__":
    main()
