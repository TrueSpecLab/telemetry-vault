#!/usr/bin/env python3
"""Compile both modes for Cortex-M7 using mock declarations (not a core build)."""
from pathlib import Path
import shutil, subprocess, tempfile

root = Path(__file__).resolve().parents[1]
sketch = root / 'TrueSpecLab_Teensy40_v6_4_1'
compiler = shutil.which('clang++')
if not compiler:
    raise SystemExit('clang++ required for this optional compile-only check')
with tempfile.TemporaryDirectory() as tmp:
    for gate in (0, 1):
        for name in ('TrueSpecLab_Teensy40_v6_4_1.ino', 'LowPowerController.cpp', 'RetentionStop.cpp'):
            out = Path(tmp) / (name + f'.{gate}.o')
            args = [compiler, '--target=arm-none-eabi', '-mcpu=cortex-m7', '-mthumb',
                    '-std=c++11', '-ffreestanding', '-Os', '-Wall', '-Wextra', '-Werror',
                    '-D__IMXRT1062__', '-DARDUINO_TEENSY40', f'-DTSL_GATE_UNUSED={gate}',
                    '-I'+str(root/'tests'/'mock_core'), '-I'+str(sketch),
                    '-x', 'c++', '-c', str(sketch/name), '-o', str(out)]
            subprocess.run(args, check=True)
            print(f'PASS Cortex-M7 mock object compile: gate={gate}, {name}')
print('No actual Teensyduino linking or hardware validation performed.')
