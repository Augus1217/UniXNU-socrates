#!/usr/bin/env python3
"""Exercise the panel, sensor transport, brightness controller and both UI bridges on macOS."""
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
UI = HERE.parent / 'socrates-ui'
PKG = HERE.parents[1] / 'package'

with tempfile.TemporaryDirectory() as td:
    exe = Path(td) / 'check'
    s = (UI / 'SocratesUI.m').read_text()
    (Path(td) / 'mock-glue.inc').write_text(
        s[s.index('static BOOL hookClassMethodSafe'):s.index('static inline CGRect getBounds')] +
        s[s.index('static inline id getObj'):s.index('static void applyPortraitShiftToView')])
    for name in ['brightness.cpp', 'als-check.cpp', 'panel.cpp', 'router.c', 'bridge-check.m', 'ui-check.m']:
        cpp = name.endswith('.cpp')
        args = ['xcrun', '--sdk', 'macosx', 'clang++' if cpp else 'clang',
                '-Wall', '-Wextra', '-Werror', '-O1', '-I', td, '-I', UI, '-I', PKG, '-I', PKG / 'brightness']
        if name.endswith('.m'):
            args += ['-fobjc-arc', '-framework', 'Foundation', '-framework', 'CoreFoundation']
        else:
            args += ['-fsanitize=address,undefined', '-std=c++17' if cpp else '-std=c11']
        if name == 'router.c':
            args += [PKG / 'ShengTftp.c', PKG / 'QcomQrtr.c']
        subprocess.run([*args, HERE / name, '-o', exe], check=True)
        subprocess.run([exe], check=True, stdin=subprocess.DEVNULL)
