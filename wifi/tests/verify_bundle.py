#!/usr/bin/env python3
"""Verify bundle metadata and forbidden imports without loading a kext."""
import pathlib, plistlib, subprocess, sys
r=pathlib.Path(__file__).resolve().parents[1]
b=pathlib.Path(sys.argv[1]).resolve() if len(sys.argv)>1 else r/'build/out/Real88WiFi.kext'
p=plistlib.loads((b/'Contents/Info.plist').read_bytes())
template=plistlib.loads((r/'Real88WiFi.plist').read_bytes())
assert p==template, 'Packaged plist differs from source'
assert p['CFBundleIdentifier']=='com.tsuchinaka.Real88WiFi'
assert p['CFBundleVersion']==p['CFBundleShortVersionString']=='0.1.0'
assert p['CFBundlePackageType']=='KEXT'
assert 'com.apple.kpi.private' not in p['OSBundleLibraries']
exe=b/'Contents/MacOS'/p['CFBundleExecutable'];assert exe.is_file()
assert b'com.tsuchinaka.Real88WiFi\x00' in exe.read_bytes() and b'0.1.0\x00' in exe.read_bytes()
for personality in p['IOKitPersonalities'].values():
    assert personality['CFBundleIdentifier']==p['CFBundleIdentifier']
    assert personality['IOProviderClass']=='IOPCIDevice'
    assert personality['IOClass']=='AirportRTW88'
undefined=subprocess.check_output(['xcrun','nm','-uj',str(exe)],text=True).splitlines()
for symbol in ['_thread_call_cancel_wait','_OSRuntimeInitializeCPP','_OSRuntimeFinalizeCPP']:
    assert symbol not in undefined, symbol
unresolved_rtw=[s for s in undefined if s.startswith(('_rtw','_rtw88'))]
assert not unresolved_rtw, f'Unresolved rtw symbols: {unresolved_rtw}'
subprocess.run(['codesign','--verify','--strict',str(b)],check=True)
print('PASS: bundle/template versions, executable, PCI personality, ad hoc signature and forbidden imports')
