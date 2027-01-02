# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Cross a call with both scalar and multimedia values live."""
from itertools import product
from pathlib import Path
import os
import random
import shutil
import subprocess

from units import assembler, cc, run

# GNU ld links the objects of o32 alone.
profile = '-mprofile=ps2-o32'
source = """
typedef u8 V [[vector_size(16)]];
global void destroy();
[[noinline]] global u32 mix(in V *a, in V *b, in V *dst, in u32 x) {
    V p, q, r, f;
    $::_paddub(p, *a, *b);
    $::_pxor(q, *a, *b);
    $::_mtsab((u32)0, 5);
    $::_qfsrv(f, q, p);
    $::_pmthi(q);
    x += a[0][1];
    destroy();
    $::_pmfhi(r);
    dst[0] = p;
    dst[1] = r;
    dst[2] = f;
    return x + p[12];
}
"""
rng = random.Random(1580000)
a, b = ([rng.randrange(256) for _ in range(16)] for _ in range(2))
p = [min(255, x + y) for x, y in zip(a, b)]
q = [x ^ y for x, y in zip(a, b)]
expected = p + q + p[5:] + q[:5]
for name, values in [('a', a), ('b', b)]:
    source += 'static V ' + name + ' = {' + ','.join(map(str, values)) + '};\n'
# Add several independent quadword and scalar intervals at the same
# call, with the entry stack deliberately aligned to only eight bytes.
data = [[rng.randrange(256) for _ in range(16)] for _ in range(9)]
source += 'static V input[9] = {\n' + ''.join(
    '    {' + ','.join(map(str, row)) + '},\n' for row in data) + '};\n'
expected_sums = [[(x + y) & 255 for x, y in zip(a, b)] for a, b in zip(data, data[1:])]
source += 'static V sums[8] = {\n' + ''.join(
    '    {' + ','.join(map(str, row)) + '},\n' for row in expected_sums) + '};\n'
source += """
static V values[8];
[[noinline]] global u32 check(in u32 count) {
    for (u32 i = 0; i < 8; ++i) {
        for (u32 j = 0; j < 16; ++j) {
            if (values[i][j] != (i < count ? sums[i][j] : 0)) return 1;
            values[i][j] = 0;
        }
    }
    return 0;
}
"""
# Vectors can also outlive a loop with such a call, for one path behind it.
source += """
[[noinline]] global void around(in V *src, in V *res, in u32 n) {
    V x = src[0], y = src[1], z = src[2];
    res[0] = x + y;
    for (u32 i = 0; i < n; ++i) destroy();
    if (n & 1) res[1] = y + z;
}
"""
tests = '    around(input, values, 3);\n    if (check(2)) return 3;\n'
for n, scalars in product(range(9), range(7)):
    name = f'pressure_{n}_{scalars}'
    source += f'[[noinline]] global u64 {name}(in V *src, in V *res) {{\n'
    for i in range(n):
        source += f'    V v{i}; $::_paddb(v{i}, src[{i}], src[{i+1}]);\n'
    for i in range(scalars):
        source += f'    u64 x{i} = (u64)src[{i}][1] << {i*8};\n'
    source += '    destroy();\n'
    for i in range(n):
        source += f'    res[{i}] = v{i};\n'
    source += '    return 0u64' + ''.join(f' + x{i}' for i in range(scalars)) + ';\n}\n'
    want = sum(data[i][1] << (8*i) for i in range(scalars))
    tests += f'    if ({name}(input, values) != {want}u64) return 1;\n'
    tests += f'    if (check({n})) return 2;\n'
source += 'static V output[3];\nglobal u32 run() {\n'
source += tests
source += f'    if (mix(&a, &b, output, 71) != {71 + a[1] + p[12]}) return 1;\n'
for i, x in enumerate(expected):
    source += f'    if (output[{i // 16}][{i % 16}] != {x}) return {2+i};\n'
source += '    return 0;\n}\n'
Path('check.x').write_text(source)
# A callee that keeps all low doublewords, including its return PC.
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
.globl destroy
destroy:
    pmthi $zero
    pmtlo $zero
    mtsab $zero,0
"""
for i in list(range(2, 26)) + [30]:
    start += f'    pcpyld ${i},$zero,${i}\n'
start += '    jr $ra\n    nop\n'
Path('start.s').write_text(start)
run(assembler, profile, 'start.s', '-o', 'start.o')
folder = Path('images')
folder.mkdir(exist_ok=True)
fixed = ['-ffixed-' + r for r in 't4 t5 t6 t7 s2 s3 s4 s5 s6 s7'.split()]
link = shutil.which('mips64-elf-ld')
for name, options in [('plain', ['-O0']), ('fast', ['-O2']), ('few', ['-Os', *fixed])]:
    flags = [profile, '-fcheck-machine-writes', *options, 'check.x']
    run(cc, *flags, '-c', '-o', name + '.o')
    run(cc, *flags, "-S", "-o", name + ".s")
    code = Path(name + ".s").read_text()
    assert 'sq' in code and 'lq' in code and 'paddub' in code, name
    if link:
        run(link, '-EL', '-Ttext=0x00100000', '-e', '_start', '-o', folder / (name + '.elf'),
            'start.o', name + '.o')
        (folder / (name + '.expected')).write_text('')

if not link or not (play := os.environ.get('CROSS_PLAY_AUTOTEST')):
    raise SystemExit(77)
os.environ['HOME'] = str(Path.cwd())
result = subprocess.run([play, folder], capture_output=True, text=True, timeout=45)
assert result.returncode == 0 and result.stdout.count('SUCCEEDED') == 3, (result.stdout, result.stderr)
