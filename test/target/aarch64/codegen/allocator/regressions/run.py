#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Execute allocator regressions against a separately compiled host reference."""
import argparse
import re
import shutil
import subprocess
from pathlib import Path

p = argparse.ArgumentParser(description=__doc__)
for name in ('cc', 'assembler', 'linker', 'host-cxx', 'source', 'output'):
    p.add_argument('--' + name, required=True)
p.add_argument('--level', default='O2')
p.add_argument('--few', action='store_true')
a = p.parse_args()
here = Path(__file__).resolve().parent
out = Path(a.output)
out.mkdir(parents=True, exist_ok=True)
qemu = shutil.which('qemu-system-aarch64')
if not qemu:
    raise SystemExit('qemu-system-aarch64 is required')

def run(args, **kwargs):
    result = subprocess.run([str(x) for x in args], capture_output=True, text=True, timeout=120, **kwargs)
    if result.returncode:
        raise RuntimeError(f'{args}: {result.returncode}\n{result.stdout}{result.stderr}')
    return result.stdout.split()

source = here / a.source
host = re.sub(r'abi\("fz-[a-z0-9]+"\)', 'abi("x")', source.read_text())
host = host.replace('abi("aapcs64")', 'abi("sysv_abi")').replace('[[musttail]] ', '')
if a.source == 'preserved_x16_frame_scratch.x':
    host += '\n[[abi("sysv_abi")]] global u64 frame_canary() { return keep_far(17u64, 23u64, 1u64, 2u64, 5u8, 7u8); }\n'
(out / 'host.x').write_text(host)
run([a.cc, '-target', 'x86_64-unknown-linux-gnu', '-O1', '-c', out / 'host.x', '-o', out / 'host.o'])
run([a.host_cxx, '-no-pie', here / 'driver.cpp', out / 'host.o', '-o', out / 'host'])
expected = run([out / 'host'])
flags = ['-mprofile=fz-few'] if a.few else []
target = [a.cc, '-target', 'aarch64-none-elf', '-fcheck-machine-writes',
          '--model=' + str(here / 'models.xm'), '-' + a.level, *flags, source]
if a.source == 'small_frame_x16.x':
    assembly = out / 'target.s'
    run([*target, '-S', '-o', assembly])
    body = assembly.read_text().split('update:', 1)[1].split('.size update,', 1)[0]
    if not re.search(r'\b[wx]16\b', body):
        raise RuntimeError('the small-frame function did not allocate x16')
    run([a.assembler, '-target', 'aarch64-none-elf', assembly, '-o', out / 'target.o'])
else:
    run([*target, '-c', '-o', out / 'target.o'])
run([a.assembler, '-target', 'aarch64-none-elf', here / 'start.s', '-o', out / 'start.o'])
objects = [out / 'start.o', out / 'target.o']
if a.source == 'preserved_x16_frame_scratch.x':
    run([a.assembler, '-target', 'aarch64-none-elf', here / 'frame_canary.s', '-o', out / 'canary.o'])
    objects.append(out / 'canary.o')
run([a.linker, '-T', here / '../../bare.ld', *objects, '-o', out / 'program.elf'])
actual = run([qemu, '-M', 'virt', '-cpu', 'cortex-a57', '-nographic', '-semihosting', '-kernel', out / 'program.elf'])
if not expected or actual != expected:
    raise RuntimeError(f'{a.source}: expected {expected}, got {actual}')
print(f'{a.source} {a.level}: {len(expected)} results match')
