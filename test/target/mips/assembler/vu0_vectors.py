# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compile ordinary VU0 expressions and run them on headless Play!."""
from pathlib import Path
import os
import re
import shutil
import subprocess

from units import assembler, cc, run, words

profile = '-mprofile=ps2-ee'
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
folder = Path('images')
folder.mkdir(exist_ok=True)
link = shutil.which('mips64-elf-ld')
for level in ('O2', 'Os'):
    opts = [*flags, '-' + level, source]
    run(cc, *opts, '-S', '-o', level + '.s')
    text = Path(level + '.s').read_text()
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
    run(cc, *opts, '-c', '-o', level + '.o')
    run(cc, *opts, '-g', '-c', '-o', 'debug.o')
    assert words('debug.o') == words(level + '.o')
    if link:
        run(link, '-EL', '-Ttext=0x00100000', '-e', '_start', '-o', folder / (level + '.elf'),
            'start.o', level + '.o')
        (folder / (level + '.expected')).write_text('')
if not link or not (play := os.environ.get('CROSS_PLAY_AUTOTEST')):
    raise SystemExit(77)
os.environ['HOME'] = str(Path.cwd())
result = subprocess.run([play, folder], capture_output=True, text=True, timeout=45)
assert result.returncode == 0 and result.stdout.count('SUCCEEDED') == 2, (result.stdout, result.stderr)
