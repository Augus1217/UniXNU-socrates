#!/usr/bin/env python3
"""Host ASan/UBSan tests for QcomQshPb.h, QcomQshAls.h, QcomQrtr service hook, ShengAls.c and motion HID reports."""
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PACKAGE = ROOT / 'kits/sheng' if (ROOT / 'kits/sheng').is_dir() else ROOT / 'package'
SOURCES = ['tests/qsh_als_host.c', 'ShengAls.c', 'QcomQrtr.c']

with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'qsh-als-host'
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-O1', '-g', '-fsanitize=address,undefined',
                    '-I', str(PACKAGE), *[str(PACKAGE / s) for s in SOURCES], '-o', str(exe)], check=True)
    out = subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout.strip()
    for test in ('motion_hid_host.cpp', 'dual_als_host.cpp'):
        subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                        '-fsanitize=address,undefined', str(PACKAGE / 'tests' / test),
                        '-o', str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    ui = ROOT / 'development/socrates-ui'
    for name in ('rotation-test', 'proximity-test', 'lift-test'):
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', str(ui / (name + '.c')),
                        '-o', str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
print(out)
sys.exit(0 if out.startswith('PASS') else 1)
