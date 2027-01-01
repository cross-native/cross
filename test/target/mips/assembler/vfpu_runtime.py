# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run raw and managed VFPU operations in the manual's PSP module."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

from units import assembler, cc, run

ld, root = sys.argv[3], Path(sys.argv[4])
psp = sys.argv[5] if len(sys.argv) > 6 else ''
if not Path(psp).is_file():
    psp = shutil.which('PPSSPPHeadless')
if not psp:
    sys.exit(77)

manual = (root / 'doc/consoles.md').read_text().split('## PlayStation Portable')[1]
Path('start.s').write_text(manual.split('```text\n')[1].split('```')[0])
exports = manual.split('### Using the VFPU')[1].split('```text\n')[1].split('```')[0]
flags = ('-mprofile=psp-allegrex', '-mvfpu')
run(assembler, *flags, 'start.s', '-o', 'start.o')

source = """
typedef f32 pair [[ext_vector_type(2)]];
typedef f32 triple [[ext_vector_type(3)]];
typedef f32 quad [[ext_vector_type(4)]];

[[noinline]] global u32 raw(in quad *a, in quad *b) {
    $::_lv_q(0, *a);
    $::_lv_q(4, *b);
    $::_vcmp_q(2, 0, 4);
    u32 flags;
    $::_mfvc(flags, 3);
    $::_vdot_q(8, 0, 4);
    u32 product;
    $::_mfv(product, 8);
    $::_vmzero_q(0);
    return (flags & 63) != 21 || product != 0x428c0000;
}

[[noinline]] global u32 check(in quad *a, in quad *b, in pair *x, in pair *y, in triple *t, in f32 k) {
    pair diff = *x - *y;
    triple scaled = *t * k;
    quad sum = *a + *b;
    if (raw(a, b)) return 1;
    if (diff[0] != -3.0f32 || diff[1] != 3.0f32) return 2;
    if (scaled[0] != 3.0f32 || scaled[1] != 6.0f32 || scaled[2] != 9.0f32) return 3;
    if (sum[0] != 6.0f32 || sum[1] != 8.0f32 || sum[2] != 10.0f32 || sum[3] != 12.0f32) return 4;
    quad high = *a > *b ? *a : *b;
    if (high[0] != 5.0f32 || high[1] != 6.0f32 || high[2] != 7.0f32 || high[3] != 8.0f32) return 5;
    quad change = *a - *b;
    quad gain = change > 0.0f32 ? change : 0.0f32;
    if (gain[0] != 0.0f32 || gain[1] != 4.0f32 || gain[2] != 0.0f32 || gain[3] != 4.0f32) return 6;
    quad p = *a * *b;
    return p[0] + p[1] + p[2] + p[3] != 70.0f32;
}

global u32 run() {
    quad a = {1.0f32, 6.0f32, 3.0f32, 8.0f32};
    quad b = {5.0f32, 2.0f32, 7.0f32, 4.0f32};
    pair x = {5.0f32, 7.0f32};
    pair y = {8.0f32, 4.0f32};
    triple t = {1.0f32, 2.0f32, 3.0f32};
    return check(&a, &b, &x, &y, &t, 3.0f32);
}
"""
Path('vectors.x').write_text(source)
run(cc, *flags, '-ffast-math', '-O2', '-fno-eval-calls', '-fcheck-machine-writes', '-c', 'vectors.x', '-o', 'vectors.o')
for ext in ('prx', 'pbp'):
    layout = (root / f'model/{ext}.ld').read_text().replace('u8(4); u8(1);', 'u8(4); u8(2);')
    layout = re.sub(r' names \{[^}]*\}', ' names {\n' + exports + '}', layout)
    Path('layout.ld').write_text(layout)
    program = Path('vectors.' + ext).resolve()
    run(ld, '-T', 'layout.ld', 'start.o', 'vectors.o', '-o', program)
    # Only a zero result reaches the exit stub. A failing check loops.
    result = subprocess.run([psp, '-i', '-l', '--timeout=8', '--root', Path.cwd(), program],
                            capture_output=True, timeout=20)
    log = (result.stdout + result.stderr).decode(errors='replace')
    Path(ext + '.log').write_text(log)
    # PPSSPPHeadless may print only the severity and message.
    exit_call = r'(?:^I |sceKernel\]?: (?:[^ \n]+ )?)sceKernelExitGame\b'
    assert result.returncode == 0 and re.search(exit_call, log, re.M), log[-1500:]
