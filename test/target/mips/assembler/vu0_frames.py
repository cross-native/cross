# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Caller-saved VU0, multimedia and scalar registers sharing one frame."""
from pathlib import Path
import os
import shutil
import subprocess

from units import assembler, cc, run

# GNU ld links the objects of o32 alone.
profile = '-mprofile=ps2-o32'
flags = [profile, '-mnon-ieee-float', '-ffast-math', '-fcheck-machine-writes']
source = """
typedef f32 V [[ext_vector_type(4)]];
typedef u32 W [[ext_vector_type(4)]];
global void clear();
"""
checks = ''
for n, m, k in [(1, 0, 0), (2, 4, 6), (7, 5, 8), (12, 6, 5), (33, 1, 1)]:
    source += f"""
[[noinline]] global u32 live{n}(in V *p, in W *q, in V *a, in W *b) {{
"""
    for i in range(n):
        source += f'    V x{i} = p[{i}];\n'
    for i in range(m):
        source += f'    W y{i} = q[{i}] + q[{i+1}];\n'
    for i in range(k):
        source += f'    u32 z{i} = q[{i}][1] << {i};\n'
    source += '    clear();\n'
    for i in reversed(range(n)):
        source += f'    a[{i}] = x{i};\n'
    for i in reversed(range(m)):
        source += f'    b[{i}] = y{i};\n'
    source += '    return 0' + ''.join(f' + z{i}' for i in range(k)) + ';\n}\n'
    total = sum((4*i + 2) << i for i in range(k))
    checks += f"""
    if (live{n}(p, q, a, b) != {total}) return 1;
    for (u32 i = 0; i < {n}; ++i) {{
        for (u32 j = 0; j < 4; ++j) {{
            if (a[i][j] != p[i][j]) return 2;
            a[i][j] = 0.0f32;
        }}
    }}
    for (u32 i = 0; i < {m}; ++i) {{
        for (u32 j = 0; j < 4; ++j) {{
            if (b[i][j] != q[i][j] + q[i+1][j]) return 3;
            b[i][j] = 0;
        }}
    }}
"""
for t, name, n in [('V', 'p', 33), ('W', 'q', 8)]:
    source += f'static {t} {name}[{n}] = {{\n'
    for i in range(n):
        source += '    {' + ','.join(str(i*4+j+1) for j in range(4)) + '},\n'
    source += '};\n'
source += """
static V a[33];
static W b[8];
global u32 run() {
""" + checks + '    return 0;\n}\n'
Path('frames.x').write_text(source)
start = """
.set noreorder
.text
.globl _start
_start:
    lui $sp,0x1f0
    addiu $sp,$sp,-24
    jal run
    nop
    bnez $2,error
    nop
    li $3,4
    syscall
error:
    b error
    nop
.globl clear
clear:
"""
for r in range(1, 32):
    start += f'    vmove $vf{r},$vf0\n'
for r in [*range(2, 26), 30]:
    start += f'    pcpyld ${r},$zero,${r}\n'
Path('start.s').write_text(start + '    jr $ra\n    nop\n')
run(assembler, *flags[:2], 'start.s', '-o', 'start.o')
few = [f'-ffixed-vf{i}' for i in range(1, 28)]
few += [f'-ffixed-{r}' for r in 't4 t5 t6 t7 s2 s3 s4 s5'.split()]
folder = Path('images')
folder.mkdir(exist_ok=True)
link = shutil.which('mips64-elf-ld')
for name, opts in [('fast', ['-O2']), ('small', ['-Os', *few]), ('plain', ['-O0'])]:
    run(cc, *flags, *opts, '-S', 'frames.x', '-o', name + '.s')
    text = Path(name + '.s').read_text()
    assert 'lqc2' in text and 'sqc2' in text and 'paddw' in text
    if name == 'small':
        assert '$vf28' in text and '$vf1,' not in text
    run(cc, *flags, *opts, '-c', 'frames.x', '-o', name + '.o')
    if link:
        run(link, '-EL', '-Ttext=0x00100000', '-e', '_start', '-o', folder / (name + '.elf'),
            'start.o', name + '.o')
        (folder / (name + '.expected')).write_text('')
if not link or not (play := os.environ.get('CROSS_PLAY_AUTOTEST')):
    raise SystemExit(77)
os.environ['HOME'] = str(Path.cwd())
result = subprocess.run([play, folder], capture_output=True, text=True, timeout=45)
assert result.returncode == 0 and result.stdout.count('SUCCEEDED') == 3, (result.stdout, result.stderr)
