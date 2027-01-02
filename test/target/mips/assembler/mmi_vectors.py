# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Integer vector expressions with host results, including unaligned transfers."""
from pathlib import Path
import os
import random
import re
import shutil
import subprocess

from units import assembler, cc, run, words

# GNU ld links the objects of o32 alone.
profile = '-mprofile=ps2-o32'
rng = random.Random(1580003)
source = ''
checks = ''
expect = set()
for bits in (8, 16, 32):
    mask = (1 << bits) - 1
    count = 128 // bits
    name = f'V{bits}'
    signed = f'S{bits}'
    a = [0, mask, mask // 2, mask // 2 + 1] + [rng.getrandbits(bits) for _ in range(count - 4)]
    b = [rng.getrandbits(bits) for _ in a]
    source += f'typedef u{bits} {name} [[vector_size(16)]];\n'
    source += f'typedef i{bits} {signed} [[vector_size(16)]];\n'
    for var, values in [('a', a), ('b', b)]:
        source += f'static {name} {var}{bits} = {{' + ','.join(f'{i}u32' for i in values) + '};\n'
    source += f'static {name} dst{bits};\n'
    lane = {8: 'b', 16: 'h', 32: 'w'}[bits]

    def sign(x):
        return x - mask - 1 if x > mask // 2 else x

    def case(op, expr, evaluate, *instructions):
        global source, checks
        expect.update(instructions)
        fn = op + str(bits)
        source += f"""
[[noinline]] global void {fn}(in {name} *p, in {name} *q, in {name} *r) {{
    {name} x = *p, y = *q;
    *r = ({name})({expr});
}}
"""
        checks += f'    {fn}(&a{bits}, &b{bits}, &dst{bits});\n'
        for j, (x, y) in enumerate(zip(a, b)):
            result = evaluate(x, y) & mask
            checks += f'    if (dst{bits}[{j}] != {result}u32) return {bits+j};\n'

    case('arith', '(x + y) ^ (x - y)', lambda x, y: (x + y) ^ (x - y),
         'padd' + lane, 'psub' + lane, 'pxor')
    case('compare', 'x > y', lambda x, y: -(x > y), 'pcgt' + lane)
    case('shift', f'(({signed})x >> 3) | (y << 5)', lambda x, y: (sign(x) >> 3) | (y << 5), 'por')
    if bits >= 16:
        case('product', 'x * y', lambda x, y: x * y, 'pmult' + lane)
        case('minimum', f'({signed})x < ({signed})y ? ({signed})x : ({signed})y',
             lambda x, y: min(sign(x), sign(y)), 'pmin' + lane)
    if bits == 32:
        case('variable', 'x << (y & 31)', lambda x, y: x << (y & 31), 'psllvw')

for name, bits, lanes, instruction in [
        ('reversed', 16, [3, 2, 1, 0, 7, 6, 5, 4], 'prevh'),
        ('exchange', 16, [0, 2, 1, 3, 4, 6, 5, 7], 'pexch'),
        ('words', 32, [0, 2, 1, 3], 'pexcw'),
        ('low', 32, [0, 1, 4, 5], 'pcpyld'),
        ('high', 32, [2, 3, 6, 7], 'pcpyud'),
        ('slide', 32, [1, 2, 3, 4], 'qfsrv')]:
    n = len(lanes)
    items = ', '.join(f'x[{i}]' if i < n else f'y[{i-n}]' for i in lanes)
    source += f"""
[[noinline]] global void {name}(in V{bits} *p, in V{bits} *q, in V{bits} *r) {{
    V{bits} x = *p, y = *q;
    V{bits} z = {{{items}}};
    *r = z;
}}
"""
    expect.add(instruction)
    checks += f'    {name}(&a{bits}, &b{bits}, &dst{bits});\n'
    for j, i in enumerate(lanes):
        value = ('a' if i < n else 'b') + f'{bits}[{i % n}]'
        checks += f'    if (dst{bits}[{j}] != {value}) return {j+1};\n'
source += """
typedef u8 bytes8 [[vector_size(8)]];
[[noinline]] global void widen(in bytes8 *a, in V16 *dst) { *dst = (V16)*a; }
[[noinline]] global void narrow(in V16 *a, in bytes8 *dst) { *dst = (bytes8)*a; }
static bytes8 small = {0, 128, 255, 99, 4, 198, 53, 100};
"""
checks += '    widen(&small, &dst16);\n'
for i in range(8):
    checks += f'    if (dst16[{i}] != small[{i}]) return {i+1};\n'
checks += '    narrow(&a16, &small);\n'
for i in range(8):
    checks += f'    if (small[{i}] != (u8)a16[{i}]) return {i+1};\n'
expect.update(['ppacb', 'pextlb', 'prot3w', 'ldl', 'ldr', 'sdl', 'sdr'])

# A quadword that two arms join in another register is copied whole.
source += """
typedef u32 two32 [[vector_size(8)]];
typedef i64 S64 [[vector_size(16)]];
typedef struct Part { S32 m0; two32 m1; u16 m2; S64 m3, m4; } Part;
typedef struct Whole { V8 m0[2]; S64 m1; Part m2[2]; } Whole;
static Whole whole;
[[noinline]] global u32 kept(in u32 x) {
    Whole a = whole, b = whole;
    if (x > 0x40000000u32) b.m2[1].m0 = (a.m2[1].m0 ^ b.m2[1].m0) - (b.m2[0].m0 * a.m2[1].m0);
    a.m1 = (b.m2[1].m3 ^ b.m2[1].m3) * (3 * a.m2[0].m3);
    b.m2[0].m0 = b.m2[0].m0 & (a.m2[1].m0 * a.m2[0].m0);
    for (u32 j = 0; j < 4; j++) x = x * 31 + (u32)a.m2[1].m0[j];
    for (u32 j = 0; j < 2; j++) x = x * 31 + b.m2[1].m1[j];
    return x;
}
"""
held = [rng.getrandbits(32) for _ in range(6)]
for j, value in enumerate(held):
    checks += f'    whole.m2[1].m{j // 4}[{j % 4}] = {"(i32)" if j < 4 else ""}{value}u32;\n'
for x in (5, 0x50000000):
    result = x
    for value in held:
        result = result * 31 + value & 0xffffffff
    checks += f'    if (kept({x}u32) != {result}u32) return 1;\n'

# Quadword loads and unpacking must survive the separate expansion
# of doubleword division and the ABI of vectors with 128-bit lanes.
source += """
typedef u64 pair [[vector_size(16)]];
typedef u128 wide [[vector_size(32)]];
[[noinline]] global void divpair(in pair *a, in pair *b, in pair *dst) {
    *dst = *a / *b;
}
[[noinline]] global wide large(in wide x, in wide y) {
    return x + y;
}
static pair a = {0x8000000000000000u64, 34};
static pair b = {2, 17};
static wide c = {0xffffffffffffffffu64, 60};
"""
checks += """
    pair dst;
    divpair(&a, &b, &dst);
    if (dst[0] != 0x4000000000000000u64 || dst[1] != 2) return 1;
    wide result = large(c, c);
    if (result[0] != ((u128)0xffffffffffffffffu64 << 1) || result[1] != 120) return 2;
"""

# A vector that both arms and the join read, and one that is made behind the
# loop of a large copy, in a block that follows its readers.
source += """
typedef struct Rows { V16 row[64]; } Rows;
static Rows rows;
[[noinline]] global void arms(in V16 *p, in V16 *r, in u32 x) {
    V16 v = *p;
    if (x & 2) r[0] = v * (v >> 8);
    else r[0] = v ^ (v - 3);
    r[1] = v;
}
[[noinline]] global u32 behind(in V16 *p, in u32 i) {
    Rows copy = rows;
    V16 v = *p + *p;
    if (i & 1) return v[0] + v[5] + copy.row[i][i];
    return v[7] + copy.row[i][1];
}
static V16 pairs[2];
"""
half = [0, 0xffff, 0x7fff, 0x8000] + [rng.getrandbits(16) for _ in range(4)]
source += 'static V16 h = {' + ','.join(f'{x}u32' for x in half) + '};\n'
for i, results in enumerate([[x ^ (x - 3) for x in half], [x * (x >> 8) for x in half]]):
    checks += f'    arms(&h, pairs, {2 * i});\n'
    for j, x in enumerate(results):
        checks += f'    if (pairs[0][{j}] != {x & 0xffff}u32 || pairs[1][{j}] != {half[j]}u32) return {j+1};\n'
checks += '    rows.row[3][3] = 7;\n    rows.row[4][1] = 9;\n'
checks += f'    if (behind(&h, 3) != {(half[0] * 2 & 0xffff) + (half[5] * 2 & 0xffff) + 7}) return 1;\n'
checks += f'    if (behind(&h, 4) != {(half[7] * 2 & 0xffff) + 9}) return 2;\n'

source += """
typedef V32 any32 [[aligned(1)]];
[[noinline]] global void misaligned(in any32 *p, in any32 *r) { *r = *p + *p; }
[[noinline]] global u32 sum(in V32 *p) {
    V32 x = *p;
    return x[0] + x[1] + x[2] + x[3];
}
static u8 bytes[18] = {123, 1,0,0,0, 2,0,0,0, 3,0,0,0, 4,0,0,0, 154};
global u32 run() {
    any32 *p = (any32 *)(bytes + 1);
    misaligned(p, p);
    if (bytes[0] != 123 || bytes[17] != 154) return 3;
    if (bytes[1] != 2 || bytes[5] != 4 || bytes[9] != 6 || bytes[13] != 8) return 4;
"""
source += f'    if (sum(&a32) != {sum(a) & mask}u32) return 5;\n'
source += checks + '    return 0;\n}\n'
Path('ordinary.x').write_text(source)

flags = [profile, '-O2', '-fwrapv', '-fcheck-machine-writes']
run(cc, *flags, '-S', 'ordinary.x', '-o', 'ordinary.s')
code = Path('ordinary.s').read_text()
missing = sorted(op for op in expect if op not in code)
assert not missing, missing
final = subprocess.run([cc, *flags, '-S', 'ordinary.x', '-o', 'ordinary.s', '--print-machine-after=final'],
                       capture_output=True, text=True, timeout=30, check=True).stderr
assert 'i128(' in final and not re.search(r'i128\(\$\w+\) = mips\.move', final)
run(cc, *flags, '-mno-mmi-vectors', '-S', 'ordinary.x', '-o', 'scalar.s')
scalar = Path('scalar.s').read_text()
assert 'paddb' not in scalar and 'pmultw' not in scalar
run(cc, *flags, '-c', 'ordinary.x', '-o', 'ordinary.o')
run(cc, *flags, '-g', '-c', 'ordinary.x', '-o', 'debug.o')
assert words('debug.o') == words('ordinary.o')

# This loop has no source-level vectors. The vectorizer makes the
# packed operations after the initial lowering of fixed vectors.
Path('loop.x').write_text("""
global void add(in u32 *restrict a, in u32 *restrict b, in u32 *restrict dst) {
    for (u32 i = 0; i < 64; ++i) dst[i] = a[i] + b[i];
}
""")
run(cc, profile, '-O3', '-fcheck-machine-writes', '-S', 'loop.x', '-o', 'loop.s')
assert 'paddw' in Path('loop.s').read_text()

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
if not (link := shutil.which('mips64-elf-ld')) or not (play := os.environ.get('CROSS_PLAY_AUTOTEST')):
    raise SystemExit(77)
Path('start.s').write_text(start)
run(assembler, profile, 'start.s', '-o', 'start.o')
folder = Path('images')
folder.mkdir(exist_ok=True)
run(link, '-EL', '-Ttext=0x00100000', '-e', '_start', '-o', folder / 'ordinary.elf',
    'start.o', 'ordinary.o')
(folder / 'ordinary.expected').write_text('')
os.environ['HOME'] = str(Path.cwd())
result = subprocess.run([play, folder], capture_output=True, text=True, timeout=30)
assert result.returncode == 0 and 'SUCCEEDED' in result.stdout, (result.stdout, result.stderr)
