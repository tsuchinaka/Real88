#!/usr/bin/env python3
"""Host check: Real88CoreApi.h has identical layout in C and C++ translation units.

The core is C++ and the plugin is C++, but the shared API header must stay plain C.
Prints the layout and exits non-zero on any mismatch.
"""
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HDR = ROOT / "kext" / "shared" / "Real88CoreApi.h"
STRUCTS = [
    "real88_fe_callbacks", "real88_bss_info", "real88_join_params",
    "real88_status", "real88_link_info", "real88_rate_info", "real88_chan",
    "real88_core_ops",
]
FIELDS = {
    "real88_fe_callbacks": ["version", "size", "ctx", "rx", "link", "tx_space", "scan_done", "join_result"],
    "real88_bss_info": ["ssid", "ssid_len", "bssid", "rssi", "freq", "channel", "band",
                        "capability", "beacon_interval", "probe_resp", "age_ms", "ie_len", "ie"],
    "real88_join_params": ["version", "ssid", "ssid_len", "bssid", "key_type", "pmk"],
    "real88_status": ["state", "link_up", "port_open", "enabled", "bssid", "ssid", "ssid_len",
                      "rssi", "channel", "bw", "nss", "speed"],
    "real88_link_info": ["up", "enabled", "bssid", "channel", "bw", "center", "nss", "ht",
                         "vht", "aid", "ssid", "speed"],
    "real88_rate_info": ["size", "tx_kbps", "phy", "mcs", "nss", "bw_mhz", "short_gi"],
    "real88_chan": ["band", "bw", "chan", "center", "flags"],
    "real88_core_ops": ["version", "size", "set_callbacks", "tx_frame", "set_enabled", "get_mac",
                        "get_link_info", "scan", "get_bss", "join", "disconnect", "get_status",
                        "get_link_chan", "get_rate_info", "get_channels", "set_country", "set_mac"],
}
ENUMS = ["REAL88_TX_OK", "REAL88_TX_DROPPED", "REAL88_TX_STALL",
         "REAL88_KEY_NONE", "REAL88_KEY_PMK", "REAL88_ST_IDLE", "REAL88_ST_CONNECTED",
         "REAL88_BAND_2G", "REAL88_BAND_5G", "REAL88_PHY_VHT", "REAL88_CHAN_F_DFS",
         "REAL88_BSS_IE_MAX", "REAL88_CORE_API_V1"]


def probe(compiler, lang, tmp):
    lines = ['#include <stdio.h>', '#include <stddef.h>', f'#include "{HDR}"', 'int main(void) {']
    for s in STRUCTS:
        lines.append(f'printf("sizeof {s} %zu\\n", sizeof(struct {s}));')
        for f in FIELDS[s]:
            lines.append(f'printf("offset {s}.{f} %zu\\n", offsetof(struct {s}, {f}));')
    for e in ENUMS:
        lines.append(f'printf("enum {e} %d\\n", (int){e});')
    lines.append('return 0; }')
    src = tmp / f"probe.{lang}"
    src.write_text("\n".join(lines) + "\n")
    exe = tmp / f"probe_{lang}"
    cmd = [compiler, "-std=c11" if lang == "c" else "-std=c++17", "-Wall", "-Wextra",
           "-Werror", str(src), "-o", str(exe)]
    subprocess.run(cmd, check=True)
    return subprocess.check_output([str(exe)], text=True).splitlines()


def main():
    with tempfile.TemporaryDirectory(prefix="real88-layout-") as td:
        tmp = Path(td)
        c = probe("clang", "c", tmp)
        cpp = probe("clang++", "cpp", tmp)
    if c != cpp:
        for a, b in zip(c, cpp):
            if a != b:
                print(f"MISMATCH C: {a} | C++: {b}")
        print(f"line counts C={len(c)} C++={len(cpp)}")
        sys.exit(1)
    # sanity on a few critical values
    d = dict(line.rsplit(" ", 1) for line in c)
    for key in ["sizeof real88_core_ops", "sizeof real88_fe_callbacks", "sizeof real88_bss_info"]:
        if int(d[key]) <= 0:
            sys.exit(f"bad layout for {key}")
    if d["enum REAL88_ST_CONNECTED"] != "5" or d["enum REAL88_CHAN_F_DFS"] != "1":
        sys.exit("enum value drift")
    print(f"PASS: Real88CoreApi.h C/C++ layout identical ({len(c)} sizes/offsets/enums)")
    print(f"  sizeof(real88_core_ops)={d['sizeof real88_core_ops']} sizeof(real88_fe_callbacks)={d['sizeof real88_fe_callbacks']} sizeof(real88_bss_info)={d['sizeof real88_bss_info']}")


if __name__ == "__main__":
    main()
