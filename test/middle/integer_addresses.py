# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Accesses through an integer address plus a constant use displacements."""
from pathlib import Path
import re
import subprocess
import sys

cc, arch = sys.argv[1:3]
# The addition that a displacement replaces.
targets = {
    'x86_64': [('x86_64-unknown-linux-gnu', [], r'\t(?:add|sub)q\t\$|\tlea')],
    'aarch64': [('aarch64-unknown-linux-gnu', [], r'\t(?:add|sub) x\d+, x\d+, #')],
    'arm': [('armv7-none-eabi', [], r'\t(?:add|sub)s? r\d+,r\d+,#')],
    'powerpc': [('powerpc-unknown-eabi', [], r'\taddi ')],
    'riscv': [(f'riscv{bits}-unknown-elf', [], r'\taddi ') for bits in (32, 64)],
    'mips': [('mips-unknown-elf', ['-march=mips32'], r'\taddiu\t'), ('mips64-unknown-elf', ['-mabi=n64'], r'\tdaddiu\t')],
}
Path('unit.x').write_text('''
global u32 loads(uptr at) { return *(u32 *)(at + 8) + *(u16 *)(at - 12); }
global void stores(uptr at, u32 x) { *(volatile u32 *)(at + 4) = x; *(volatile u32 *)(at + 64) = x; }
global u32 indexed(uptr at, uptr i) { return *(u32 *)(at + i * 4 + 8) + ((u32 *)(at + i * 4 + 20))[1]; }
''')


def compile_unit(triple, *flags):
    result = subprocess.run([cc, '-target', triple, '-O2', '-S', *flags, 'unit.x', '-o', 'unit.s'],
                            capture_output=True, text=True, timeout=60)
    assert result.returncode == 0, result.stderr
    return Path('unit.s').read_text()


for triple, flags, addition in targets[arch]:
    asm = compile_unit(triple, *flags)
    assert not re.search(addition, asm), asm
# An integer sum wraps at 32 bits, and the address adder of a 64-bit CPU
# at 64.
if arch == 'mips':
    assert '\taddiu\t' in compile_unit('mips-unknown-elf', '-march=vr4300')
