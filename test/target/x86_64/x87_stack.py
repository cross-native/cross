# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Loop-carried, shared and ABI-visible extended values."""
from pathlib import Path
import subprocess
import sys

cc, cxx, path = sys.argv[1:]
out = Path(path)
out.mkdir(parents=True, exist_ok=True)
source = Path(__file__).with_suffix('.x')
args = [cc, '-target', 'x86_64-unknown-linux-gnu', '-mabi=sysv_abi', '-fcheck-machine-writes']
for mode, flags in [('speed', ['-O2']), ('size', ['-Os']), ('strict', ['-O3', '-ffp-exception-behavior=strict']),
                    ('homes', ['-O2', '-fno-register-allocation'])]:
    code = subprocess.check_output([*args, *flags, '-S', source, '-o', '-'], text=True)
    obj = out / (mode + '.o')
    exe = out / mode
    subprocess.run([*args, *flags, '-g', '-c', source, '-o', obj], check=True)
    subprocess.run([cxx, '-no-pie', source.with_suffix('.cpp'), obj, '-o', exe], check=True)
    subprocess.run([exe], check=True)
    for name in ('poly', 'norm'):
        body = code.split(f'\n{name}:\n', 1)[1].split(f'\n.size {name},', 1)[0]
        assert ('fstpt' in body) == (mode == 'homes'), (mode, name)
    if mode == 'speed':
        mixed = code.split('\nscaled:\n', 1)[1].split('\n.size scaled,', 1)[0]
        for op in ('fadds', 'fimull', 'faddl'):
            assert op in mixed, op
        after_call = code.split('\nadjusted:\n', 1)[1].split('\n.size adjusted,', 1)[0].split('call\t')[-1]
        assert 'fstpt' not in after_call and 'fldt' not in after_call

# An extended array has a sixteen-byte stride. Keep the actual loops
# rolled so that a per-element shift cannot hide in a fixed offset.
rolled = subprocess.check_output([*args, '-O2', '-fno-unroll-loops', '-fno-peel-loops',
                                  '-S', source, '-o', '-'], text=True)
for name in ('poly', 'norm'):
    body = rolled.split(f'\n{name}:\n', 1)[1].split(f'\n.size {name},', 1)[0]
    latch = body[body.index('fmul'):body.index('faddp') + 5]
    assert 'shl' not in latch and 'fstpt' not in body, name
    assert 'addq\t$16,' in body, name
