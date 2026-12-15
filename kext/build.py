#!/usr/bin/env python3
"""Build the unified Real88.kext (core Wi-Fi + native Tahoe Wi-Fi menu + Bluetooth).

Output:
  dist/Real88.kext                                  core (com.tsuchinaka.Real88)
    Contents/PlugIns/Real88WiFiMenu.kext            Tahoe 26.7 native IO80211 front end
    Contents/PlugIns/Real88Bluetooth.kext           USB firmware loader

Nothing is loaded or installed. Run from the Real88 repository root:
  python3 kext/build.py            # build + ad-hoc sign
  python3 kext/build.py --unsigned # build without codesign
"""
import argparse
import concurrent.futures
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
KEXT = ROOT / "kext"
BUILD = ROOT / "build" / "unified"
DIST = ROOT / "dist"
VERSION = "1.0.0"
KEXT_NAME = "Real88.kext"

CORE_ID = "com.tsuchinaka.Real88"
NATIVE_ID = "com.tsuchinaka.Real88.WiFiMenu"
BT_ID = "com.tsuchinaka.Real88.Bluetooth"


def run(args, cwd=None, capture=False):
    if capture:
        return subprocess.run([str(a) for a in args], cwd=cwd, text=True,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    print("+", " ".join(str(a) for a in args), flush=True)
    subprocess.run([str(a) for a in args], cwd=cwd, check=True)


def xcrun(*args):
    return subprocess.check_output(["xcrun", *args], text=True).strip()


VERBOSE = False


def compile_many(jobs, workers):
    """jobs: list of (name, argv). Runs in parallel, fails loudly."""
    failures = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as ex:
        futs = {ex.submit(subprocess.run, [str(a) for a in argv], text=True,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT): (name, argv)
                for name, argv in jobs}
        for fut in concurrent.futures.as_completed(futs):
            name, argv = futs[fut]
            res = fut.result()
            if res.returncode != 0:
                failures.append((name, argv, res.stdout))
            elif VERBOSE and res.stdout.strip():
                print(f"[{name}] {res.stdout.strip()}", flush=True)
    if failures:
        for name, argv, out in failures:
            print(f"\n!!! FAILED {name}: {' '.join(str(a) for a in argv)}\n{out}", file=sys.stderr)
        sys.exit(1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--unsigned", action="store_true")
    ap.add_argument("--keep", action="store_true", help="keep previous build objects")
    ap.add_argument("--verbose", action="store_true", help="show compiler warnings/output")
    args = ap.parse_args()
    global VERBOSE
    VERBOSE = args.verbose

    sdk = xcrun("--show-sdk-path")
    cc = xcrun("--find", "clang")
    cxx = xcrun("--find", "clang++")
    res_dir = Path(subprocess.check_output([cc, "-print-resource-dir"], text=True).strip())
    sdk_kernel = Path(sdk) / "System/Library/Frameworks/Kernel.framework/Headers"
    mksdk = ROOT / "wifi" / "MacKernelSDK"
    if not mksdk.exists():
        sys.exit("missing wifi/MacKernelSDK; run: git clone https://github.com/acidanthera/MacKernelSDK.git wifi/MacKernelSDK")
    linux_src = ROOT / "rtw88-stable" / "drivers" / "net" / "wireless" / "realtek" / "rtw88"
    if not linux_src.exists():
        sys.exit("missing rtw88-stable/drivers/net/wireless/realtek/rtw88")
    fw_blobs = ROOT / "wifi" / "src" / "compat" / "fw_blobs.c"
    if not fw_blobs.exists():
        run(["python3", ROOT / "wifi" / "scripts" / "gen_fw_blobs.py",
             ROOT / "wifi" / "firmware", fw_blobs])

    if BUILD.exists() and not args.keep:
        shutil.rmtree(BUILD)
    for d in ["core/driver", "core/compat", "core/kext", "native", "bt", "kmod"]:
        (BUILD / d).mkdir(parents=True, exist_ok=True)
    workers = min(8, os.cpu_count() or 4)

    # ---------------------------------------------------------------- core
    print("=== core (Real88)", flush=True)
    kgext_flags = [
        "-fno-exceptions", "-fno-rtti", "-fno-stack-protector", "-fno-builtin",
        "-D_FORTIFY_SOURCE=0", "-fno-asynchronous-unwind-tables", "-mno-red-zone",
        "-mkernel", "-MMD", "-MP", "-arch", "x86_64", "-mmacosx-version-min=10.14",
        "-isysroot", sdk, "-I", mksdk / "Headers", "-I", sdk_kernel,
    ]
    compat = ROOT / "wifi" / "src" / "compat"
    kext_src = ROOT / "wifi" / "src" / "kext"
    compat_flags = ["-I", compat, "-I", compat / "linux", "-I", kext_src, "-I", KEXT / "shared"]
    driver_uses = ["main.c", "mac.c", "phy.c", "fw.c", "tx.c", "rx.c", "sec.c", "efuse.c",
                   "coex.c", "ps.c", "regd.c", "bf.c", "sar.c", "util.c", "pci.c", "mac80211.c",
                   "rtw8822b.c", "rtw8822b_table.c", "rtw8822be.c", "rtw8822c.c",
                   "rtw8822c_table.c", "rtw8822ce.c", "rtw8821c.c", "rtw8821c_table.c",
                   "rtw8821ce.c", "rtw8812a.c", "rtw8812a_table.c", "rtw8814a.c",
                   "rtw8814a_table.c", "rtw8814ae.c", "rtw8821a.c", "rtw8821a_table.c",
                   "rtw88xxa.c"]
    driver_cflags = kgext_flags + compat_flags + [
        "-include", compat / "rtw88_compat.h", "-I", linux_src, "-I", linux_src.parent,
        "-DRTW88_MACOS=1", "-D__KERNEL__", "-DCONFIG_RTW88_PCI=1",
        "-DCONFIG_RTW88_8822B=1", "-DCONFIG_RTW88_8822BE=1",
        "-DCONFIG_RTW88_8822C=1", "-DCONFIG_RTW88_8822CE=1",
        "-DCONFIG_RTW88_8821C=1", "-DCONFIG_RTW88_8821CE=1",
        "-DCONFIG_RTW88_8821A=1", "-DCONFIG_RTW88_8812A=1",
        "-DCONFIG_RTW88_8814A=1", "-DCONFIG_RTW88_8814AE=1",
        "-Werror=implicit-function-declaration", "-Werror=int-conversion",
        "-Werror=incompatible-pointer-types", "-Wno-unused-variable", "-Wno-unused-function",
    ]
    core_cxxflags = ["-I", compat] + kgext_flags + [
        "-fapple-kext", "-std=c++17", "-DKERNEL", "-Wno-deprecated-declarations",
        "-Wno-nullability-completeness",
    ] + compat_flags
    core_objs = []
    jobs = []

    def cjob(src, obj, flags, compiler=cc):
        obj.parent.mkdir(parents=True, exist_ok=True)
        core_objs.append(obj)
        jobs.append((obj.stem, [compiler, *flags, "-c", src, "-o", obj]))

    for f in driver_uses:
        cjob(linux_src / f, BUILD / "core/driver" / (Path(f).stem + ".o"), driver_cflags)
    for f in ["rtw88_thread_call.c", "rtw88_pci_helpers.c", "rtw88_compat.c"]:
        cjob(compat / f, BUILD / "core/compat" / (Path(f).stem + ".o"), driver_cflags)
    for f in ["rtw88_firmware.c", "fw_blobs.c"]:
        flags = kgext_flags + ["-I", mksdk / "Headers", "-I", sdk_kernel, "-I", compat, "-Wno-unused-function"]
        cjob(compat / f, BUILD / "core/compat" / (Path(f).stem + ".o"), flags)
    for f in ["rtw88_thread_call.c", "rtw88_pci_helpers.c"]:
        pass
    for f in ["RTW88PCIDevice.cpp", "RTW88UserClient.cpp", "RTW88IEEE80211.cpp"]:
        cjob(kext_src / f, BUILD / "core/kext" / (Path(f).stem + ".o"), core_cxxflags, cxx)
    compile_many(jobs, workers)

    # kmod templates for the three parts
    kmod_objs = {}
    for part, ident in [("core", CORE_ID), ("native", NATIVE_ID), ("bt", BT_ID)]:
        obj = BUILD / "kmod" / f"kmod_{part}.o"
        kmod_objs[part] = obj
        run([cc, *kgext_flags, "-std=gnu11", f"-DKEXT_ID={ident}",
             f'-DKEXT_VERSION="{VERSION}"', "-c", KEXT / "kmod_info.c", "-o", obj])

    parts = BUILD / "parts"
    for name in ["Real88", "Real88WiFiMenu", "Real88Bluetooth"]:
        d = parts / f"{name}.kext" / "Contents" / "MacOS"
        d.mkdir(parents=True, exist_ok=True)

    # core link (same recipe as wifi/Makefile rtw88.kext)
    core_bin = parts / "Real88.kext/Contents/MacOS/Real88"
    run([cxx, "-arch", "x86_64", "-static", "-nostdlib", "-Xlinker", "-kext",
         mksdk / "Library/x86_64/libkmod.a", "-F", Path(sdk) / "System/Library/Frameworks",
         "-o", core_bin, *core_objs, kmod_objs["core"]])
    shutil.copy2(KEXT / "Info.plist", parts / "Real88.kext/Contents/Info.plist")

    # ---------------------------------------------------------------- native plugin
    print("=== native (Real88WiFiMenu)", flush=True)
    native_cxxflags = [
        "-arch", "x86_64", "-mmacosx-version-min=10.15", "-mkernel", "-nostdinc", "-nostdinc++",
        "-fno-builtin", "-fno-common", "-fno-stack-protector", "-fno-exceptions", "-fno-rtti",
        "-fno-use-cxa-atexit", "-fno-register-global-dtors-with-atexit", "-fapple-kext",
        "-std=gnu++17", "-DKERNEL", "-DKERNEL_PRIVATE", "-DDRIVER_PRIVATE", "-DAPPLE", "-DNeXT",
        "-isystem", res_dir / "include", "-I", sdk_kernel,
        "-I", KEXT / "shared", "-I", KEXT / "native", "-I", KEXT / "native/abi/tahoe",
        "-O2", "-g0", "-Wall", "-Wno-unused-parameter", "-Wno-deprecated-declarations",
        "-Wno-inconsistent-missing-override",
    ]
    native_srcs = ["Real88NativeTrace.cpp", "Real88WiFiMenu.cpp", "Real88WiFiMenuIf.cpp", "Real88WiFiMenuReq.cpp"]
    native_objs = []
    njobs = []
    for f in native_srcs:
        obj = BUILD / "native" / (Path(f).stem + ".o")
        native_objs.append(obj)
        njobs.append((Path(f).stem, [cxx, *native_cxxflags, "-c", KEXT / "native" / f, "-o", obj]))
    compile_many(njobs, workers)
    native_bin = parts / "Real88WiFiMenu.kext/Contents/MacOS/Real88WiFiMenu"
    run([cxx, "-arch", "x86_64", "-mmacosx-version-min=10.15", "-nostdlib", "-Xlinker", "-kext",
         "-Xlinker", "-export_dynamic", *native_objs, kmod_objs["native"],
         "-L", Path(sdk) / "usr/lib", "-lkmodc++", "-lkmod",
         res_dir / "lib/darwin/libclang_rt.cc_kext.a", "-o", native_bin])
    shutil.copy2(KEXT / "native/Info.plist", parts / "Real88WiFiMenu.kext/Contents/Info.plist")

    # ---------------------------------------------------------------- bluetooth plugin
    print("=== bluetooth (Real88Bluetooth)", flush=True)
    bt_src = ROOT / "bluetooth" / "RealtekBluetoothFirmware"
    bt_cxxflags = [
        "-arch", "x86_64", "-isysroot", sdk, "-mmacosx-version-min=12.0", "-mkernel",
        "-DKERNEL", "-DKERNEL_PRIVATE", "-DDRIVER_PRIVATE", "-DAPPLE", "-DNeXT",
        "-I", Path(sdk) / "System/Library/Frameworks/Kernel.framework/Headers",
        "-I", bt_src, "-I", KEXT / "shared",
        "-O2", "-Wall", "-Wno-unused-parameter", "-Wno-unused-variable",
        "-std=gnu++14", "-fno-exceptions", "-fno-rtti", "-fapple-kext",
    ]
    bt_srcs = ["RealtekBluetoothFirmware.cpp", "Real88BluetoothBoot.cpp", "BtRtl.cpp",
               "RtlBluetoothOps.cpp", "USBDeviceController.cpp", "FwRtl.cpp"]
    bt_objs = []
    bjobs = []
    for f in bt_srcs:
        obj = BUILD / "bt" / (Path(f).stem + ".o")
        bt_objs.append(obj)
        bjobs.append((Path(f).stem, [cxx, *bt_cxxflags, "-c", bt_src / f, "-o", obj]))
    compile_many(bjobs, workers)
    bt_bin = parts / "Real88Bluetooth.kext/Contents/MacOS/Real88Bluetooth"
    run([cxx, "-arch", "x86_64", "-isysroot", sdk, "-mmacosx-version-min=12.0", "-fapple-kext",
         "-Xlinker", "-kext", "-nostdlib", "-o", bt_bin, *bt_objs, kmod_objs["bt"],
         "-lkmodc++", "-lkmod", "-lcc_kext"])
    shutil.copy2(KEXT / "bluetooth/Info.plist", parts / "Real88Bluetooth.kext/Contents/Info.plist")

    # ---------------------------------------------------------------- bundle assembly
    print("=== bundle", flush=True)
    out = DIST / KEXT_NAME
    if out.exists():
        shutil.rmtree(out)
    (out / "Contents/PlugIns").mkdir(parents=True)
    (out / "Contents/MacOS").mkdir(parents=True, exist_ok=True)
    shutil.copy2(KEXT / "Info.plist", out / "Contents/Info.plist")
    shutil.copy2(core_bin, out / "Contents/MacOS/Real88")
    shutil.copytree(parts / "Real88WiFiMenu.kext", out / "Contents/PlugIns/Real88WiFiMenu.kext")
    shutil.copytree(parts / "Real88Bluetooth.kext", out / "Contents/PlugIns/Real88Bluetooth.kext")

    if not args.unsigned:
        for k in [out / "Contents/PlugIns/Real88Bluetooth.kext",
                  out / "Contents/PlugIns/Real88WiFiMenu.kext",
                  out]:
            r = subprocess.run(["codesign", "--force", "--sign", "-", str(k)],
                               text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            if r.returncode != 0:
                print(f"codesign warning ({k.name}): {r.stdout.strip()}", file=sys.stderr)

    print(f"\nOK {out}")
    for rel in ["Contents/MacOS/Real88",
                "Contents/PlugIns/Real88WiFiMenu.kext/Contents/MacOS/Real88WiFiMenu",
                "Contents/PlugIns/Real88Bluetooth.kext/Contents/MacOS/Real88Bluetooth"]:
        p = out / rel
        sha = subprocess.check_output(["shasum", "-a", "256", str(p)], text=True).split()[0]
        print(f"  {rel}: {p.stat().st_size} bytes sha256 {sha}")


if __name__ == "__main__":
    main()
