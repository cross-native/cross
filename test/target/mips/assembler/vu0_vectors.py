# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compile ordinary VU0 expressions and run them on headless Play!."""
from pathlib import Path
import os
import re
import shutil
import subprocess

from units import assembler, cc, run, words

# GNU ld links the objects of o32 alone.
profile = '-mprofile=ps2-o32'
flags = [profile, '-mnon-ieee-float', '-ffast-math', '-fno-eval-calls', '-fcheck-machine-writes']
start = """
.set noreorder
.text
.globl _start
_start:
    lui $sp,0x1f0
    jal run
    nop
    bnez $2,error
    nop
    li $3,4
    syscall
error:
    b error
    nop
"""
Path('start.s').write_text(start)
run(assembler, profile, 'start.s', '-o', 'start.o')
source = Path(__file__).with_name('vu0_vectors.x')
for extra in [['-mnon-ieee-float'], ['-ffast-math'], flags[1:3] + ['-mno-vu0-vectors']]:
    run(cc, profile, *extra, '-O2', '-S', source, '-o', 'off.s')
    assert '# vadd ' not in Path('off.s').read_text()


def check_vectors(text):
    code = text.split('math:\n')[1].split('.end')[0]
    for op in ('vadd', 'vsub', 'vmul', 'vmadd', 'vabs', 'vmini', 'vmax', 'vmuly', 'vmr32',
               'vdiv', 'vsqrt', 'vwaitq', 'vmulq', 'vmove'):
        assert re.search(r'# ' + op + r'\b', code), op
    for op in ('vftoi0', 'vitof0', 'qmtc2', 'qmfc2', 'vaddq'):
        assert op in text, op
    chain = text.split('chain:\n')[1].split('.end')[0]
    assert '# vmul 12,' in chain and '# vmul 14,' in chain
    assert 'qmtc2' not in text.split('short_add:\n')[1].split('.end')[0]
    assert '# vadd ' not in text.split('manual:\n')[1].split('.end')[0]
    assert 'qc2' not in text.split('unaligned:\n')[1].split('.end')[0]


def check_kernels(text):
    # ps2sdk ee/math3d/src/math3d.c for the first four. vector_apply
    # assumes W=1. Use a W broadcast here at the same cost. For lerp,
    # count three loads, VSUB, VMULAW, VMADDX and a store. Bounds
    # needs two loads, VMINI, VMAX and two stores.
    costs = {'transform': 10, 'product': 28, 'normalize': 10,
             'cross3': 6, 'lerp': 7, 'bounds': 6}
    for name, limit in costs.items():
        body = text.split('\n' + name + ':\n')[1].split('.end')[0]
        ops = re.findall(r'^\t(\.word|[a-z][a-z0-9.]*)\s', body, re.M)
        assert ops.count('jr') == 1
        # Exclude only the common return and its empty delay slot.
        count = len(ops) - 1 - (ops[ops.index('jr') + 1:] == ['nop'])
        assert count <= limit, (name, count, ops)
        if name in ('transform', 'product'):
            chain = re.findall(r'# (vmulax|vmadday|vmaddaz|vmaddw) ', body)
            assert chain == ['vmulax', 'vmadday', 'vmaddaz', 'vmaddw'] * (1 if name == 'transform' else 4)


folder = Path('vector-images')
folder.mkdir(exist_ok=True)
link = shutil.which('mips64-elf-ld')
for program, check in [('vu0_vectors', check_vectors), ('vu0_kernels', check_kernels)]:
    source = Path(__file__).with_name(program + '.x')
    for level in ('O2', 'Os'):
        name = program + '_' + level
        opts = [*flags, '-' + level, source]
        # Compare complete standalone kernels. Otherwise -Os can share
        # the final instructions of unrelated functions in this file.
        if program == 'vu0_kernels':
            opts.append('-ffunction-sections')
        run(cc, *opts, '-S', '-o', name + '.s')
        check(Path(name + '.s').read_text())
        run(cc, '-mprofile=ps2-ee', *opts[1:], '-S', '-o', 'n32.s')
        check(Path('n32.s').read_text())
        run(cc, *opts, '-c', '-o', name + '.o')
        run(cc, *opts, '-g', '-c', '-o', 'debug.o')
        assert words('debug.o') == words(name + '.o')
        if link:
            run(link, '-EL', '-Ttext=0x00100000', '-e', '_start', '-o', folder / (name + '.elf'),
                'start.o', name + '.o')
            (folder / (name + '.expected')).write_text('')
if not link or not (play := os.environ.get('CROSS_PLAY_AUTOTEST')):
    raise SystemExit(77)
os.environ['HOME'] = str(Path.cwd())
result = subprocess.run([play, folder], capture_output=True, text=True, timeout=45)
assert result.returncode == 0 and result.stdout.count('SUCCEEDED') == 4, (result.stdout, result.stderr)
