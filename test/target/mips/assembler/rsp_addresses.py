# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Data memory named without a base register, by symbols and by numbers."""
import os
from pathlib import Path
import random
import re
import struct
import sys

from units import assembler, cc, run

ld, layout, mode = sys.argv[3:6]
runner = os.getenv('CROSS_RSP_RUNNER')
if mode == 'execute' and not runner:
    sys.exit(77)

flags = ['-mprofile=n64-rsp', '-fcheck-machine-writes', '-Wframe-larger-than=0', '-Werror']
types = '''
typedef i16 V [[ext_vector_type(8)]];
typedef struct Half [[packed]] { i16 x[4]; } Half;
'''


def assemble(name, text, reject=False):
    Path(name + '.s').write_text('.text\n.set noreorder\n' + text)
    return run(assembler, '-target', 'mips-unknown-elf', '-march=rsp', name + '.s', '-o', name + '.o', reject=reject)


def link(*objects, script=layout, reject=False):
    result = run(ld, '--fatal-warnings', '-T', script, '-o', 'imem=imem', '-o', 'dmem=dmem', *objects, reject=reject)
    return result if reject else (Path('imem').read_bytes(), Path('dmem').read_bytes())


def functions(source, *extra):
    """The text of each function of a compilation."""
    Path('unit.x').write_text(types + source)
    run(cc, *flags, '-O2', *extra, '-S', 'unit.x', '-o', 'unit.s')
    return dict(re.findall(r'^(\w+):\n(.*?)^\.end', Path('unit.s').read_text(), re.M | re.S))


def operations(text):
    """The mnemonics of a function without its return."""
    return ' '.join(op for op in re.findall(r'^\t(\w+)', text, re.M) if op not in ('jr', 'nop'))


if mode == 'compile':
    # A displacement counts elements. It reaches both ends of the 4096
    # bytes of data memory, which the layout may map at another address.
    Path('ends.ld').write_text('''
image imem (.v = 0x1000, .p = 0) { text { *:*(.text) }; }
image dmem (.v = 0x04000000, .p = 0) {
    data { *:*(.data) };
    .v = 0x04000c00; .p = 0xc00;
    top { *:*(.top) };
}
''')
    data = ('.data\n.p2align 4\n.globl low\nlow: .space 1024\n.globl far\nfar: .space 64\n'
            '.section .top,"aw"\n.globl top\ntop: .space 1024\n')
    scales = {'b': 1, 's': 2, 'l': 4, 'd': 8, 'p': 8, 'u': 8, 'q': 16, 'r': 16, 'h': 16, 'f': 16, 't': 16}
    formats = [(d + f + 'v', scale) for d in 'ls' for f, scale in scales.items()] + [('swv', 16)]
    symbols, numbers = [], []
    for op, scale in formats:
        for name, addend, address in [('low', 0, 0), ('low', scale, scale), ('low', 63 * scale, 63 * scale),
                                      ('top', 1024 - scale, -scale)]:
            symbols.append(f'{op} $v3[2],%lo({name}+{addend})($t0)\n')
            numbers.append(f'{op} $v3[2],{address}($t0)\n')
    # The field of a relocation holds no larger addend.
    symbols = [s for s in symbols if 'top' not in s or '+1008' in s]
    numbers = [n for n in numbers if ',-' not in n or ',-16(' in n]
    images = []
    for text in (symbols, numbers):
        assemble('use', ''.join(text) + data)
        images.append(link('use.o', script='ends.ld'))
    assert len(symbols) == len(numbers) > 70 and images[0] == images[1]
    for op, scale in formats:
        for name, other in [('far', data), ('odd', '.data\n.byte 0\n.globl odd\nodd: .byte 0\n')]:
            if name == 'odd' and scale == 1:
                continue
            assemble('use', f'{op} $v1[0],%lo({name})($0)\n')
            assemble('other', other)
            error = link('use.o', 'other.o', script='ends.ld', reject=True)
            assert f'multiples of {scale} in the first or last {64 * scale} bytes of data memory' in error, error
    for bad in ['lqv $v1,0,%hi(low)($0)', 'lqv $v1,0,%lo(low)', 'lqv $v1,0,%lo(8)($0)',
                'lqv $v1,0,low($0)', 'lsv $v1[0],%lo(low+128)($0)']:
        assemble('use', bad + '\n' + data, reject=True)

    # Scalars reach all of data memory, also behind an index.
    table = '''
global i16 table[16] = { 1, 2, 3 };
global u8 bytes[8] = { 1, 2, 3 };
global u32 word;
V input [[address(0x100)]];
'''
    expect = {'one': 'lh', 'two': 'sh sh', 'count': 'lw addiu sw', 'pick': 'sll lh lh addu',
              'byte': 'lbu', 'put': 'sll sh', 'fixed': 'lw sw', 'past': 'li sqv', 'vectors': 'lqv sqv',
              'near': 'sll lqv sqv', 'parts': 'lqv ldv ldv lsv sqv', 'integers': 'lqv ldv lsv lqv vxor sqv',
              'pass': 'addiu'}
    source = table + '''
global i32 one() { return table[3]; }
global void two(i32 x) { table[2] = (i16)x; table[15] = (i16)x; }
global void count() { ++word; }
global i32 pick(u32 i) { return table[i] + table[i + 2]; }
global i32 byte(u32 i) { return bytes[i]; }
global void put(u32 i, i32 x) { table[i - 1] = (i16)x; }
global void fixed() { *(volatile u32 *)4092 = *(volatile u32 *)64; }
global void past(V x) { *(V *)1024 = x; }
global void vectors() { *(V *)1008 = input; }
global void near(V *p, u32 i) { *p = ((const V *)512)[i]; }
global void parts(V *p) {
    V v = *p;
    $::_ldv(v, 0, *(const Half *)504);
    $::_ldv(v, 8, *(const Half *)8);
    $::_lsv(v, 2, *(const i16 *)126);
    *p = v;
}
global void integers(V *p, u32 at) {
    V v = *p;
    $::_ldv(v, 8, *(const Half *)(at + 8));
    $::_lsv(v, 0, *(const i16 *)(at - 2));
    *p = v ^ *(const V *)(at + 64);
}
global i16 *pass() { return table; }
'''
    for base in [[], ['-mdata-bases=none']]:
        code = functions(source, *base)
        for name, text in code.items():
            assert sorted(operations(text).split()) == sorted(expect[name].split()), text
            assert len(re.findall(r'\(\$zero\)|\$zero,%lo', text)) >= (name in (
                'one', 'two', 'count', 'fixed', 'vectors', 'parts', 'pass')), text

    # Whole vectors need the promise of a data base, which the profile
    # makes for the compiler's constants and for .sdata.
    source = '''
[[section(".sdata")]] global V state[2] = { { 1 }, { 2 } };
global V other = { 3 };
global void low(V *p) { state[1] = state[0] ^ *p; }
global void table(V *p, u32 i) { *p = state[i]; }
global void high(V *p) { *p = other; }
global void literal(V *p) { V k = { 1, 2, 3, 4 }; *p = k; }
'''
    for base, expect in [([], ['lqv lqv vxor sqv', 'sll lqv sqv', 'addiu lqv sqv', 'lqv sqv']),
                         (['-mdata-bases=rsp-constants'],
                          ['addiu lqv lqv vxor sqv', 'addiu sll addu lqv sqv', 'addiu lqv sqv', 'lqv sqv']),
                         (['-mdata-bases=none'],
                          ['addiu lqv lqv vxor sqv', 'addiu sll addu lqv sqv', 'addiu lqv sqv', 'addiu lqv sqv']),
                         (['-fno-merge-constants'],
                          ['lqv lqv vxor sqv', 'sll lqv sqv', 'addiu lqv sqv', 'addiu lqv sqv'])]:
        code = functions(source, *base)
        for name, ops in zip(('low', 'table', 'high', 'literal'), expect):
            assert sorted(operations(code[name]).split()) == sorted(ops.split()), (base, code[name])

    # A layout that breaks the promise fails to link.
    Path('slot.ld').write_text('''
image imem (.v = 0x1000, .p = 0) { text { *:*(.text*) }; }
image dmem (.v = 0x600, .p = 0) { data { *:*(.rodata* .sdata* .data*) }; }
''')
    for base in [[], ['-mdata-bases=none']]:
        run(cc, *flags, '-O2', *base, '-c', 'unit.x', '-o', 'unit.o')
        link('unit.o')
        error = link('unit.o', script='slot.ld', reject=not base)
        assert base or 'R_MIPS_RSP_LO7' in error and '-mdata-bases=none' in error, error
    error = run(cc, '-mprofile=vr4300-o32', '-mdata-bases=rsp-sdata', '-S', 'unit.x', '-o', 'unit.s', reject=True)
    assert "base 'zero'" in error, error
    sys.exit()

# The same kinds of access on the emulator, against Python.
source = types + '''
global i16 table[16] = { 5, -6, 7, -8, 9, -10, 11, -12, 13, -14, 15, -16, 17, -18, 19, -20 };
global const u8 order[8] = { 7, 2, 5, 0, 3, 6, 1, 4 };
[[section(".sdata")]] global V state[3] = { { 1, 2, 3, 4, 5, 6, 7, 8 }, { -1, -2, -3 }, { 9 } };
global V other = { 1000, 2000, 3000 };
global u32 word;
[[section(".text.start")]] global void run() {
    u32 n = *(const u32 *)512 & 7;
    V *to = (V *)1024;
    i32 sum = 0;
    for (u32 i = 0; i < 8; ++i) sum += table[order[i]] * (i32)(i == n) + table[i + n];
    table[n + 2] = (i16)sum;
    word = (u32)sum;
    V k = { 100, 200, 300, 400, 500, 600, 700, 800 };
    V v = *(const V *)528;
    to[0] = v + k;
    to[1] = state[n & 1] ^ v;
    state[2] = other - v;
    $::_ldv(v, 8, *(const Half *)504);
    $::_lsv(v, 0, *(const i16 *)126);
    to[2] = v;
    to[3] = state[2] + 7;
    *(u32 *)4088 = word + (u32)table[n + 2];
    $::_break();
}
'''


def wrap(x):
    return (x + 32768) % 65536 - 32768


flags.remove('-Werror')
for level in ['-O0', '-O1', '-O2', '-O3', '-Os', '-O2 -mdata-bases=none', '-O2 -fno-merge-constants']:
    Path('run.x').write_text(source)
    run(cc, *flags, *level.split(), '-c', 'run.x', '-o', 'run.o')
    pool = link('run.o')[1]
    assert len(pool) <= 496
    rng = random.Random(0x6409)
    for case in range(16):
        data = bytearray(rng.randbytes(4096))
        data[:len(pool)] = pool
        data[126:128] = pool[126:128].ljust(2, b'\0')
        struct.pack_into('>I', data, 512, case)
        Path('input').write_bytes(data)
        run(runner, 'imem', 'input', 'output')
        actual = Path('output').read_bytes()
        n = case & 7
        table = [5, -6, 7, -8, 9, -10, 11, -12, 13, -14, 15, -16, 17, -18, 19, -20]
        total = table[[7, 2, 5, 0, 3, 6, 1, 4][n]] + sum(table[i + n] for i in range(8))
        v = struct.unpack_from('>8h', data, 528)
        state = [[1, 2, 3, 4, 5, 6, 7, 8], [-1, -2, -3, 0, 0, 0, 0, 0]][n & 1]
        last = [wrap(a - b) for a, b in zip([1000, 2000, 3000, 0, 0, 0, 0, 0], v)]
        mixed = list(struct.unpack_from('>h', data, 126)) + list(v[1:4]) + list(struct.unpack_from('>4h', data, 504))
        expect = ([wrap(a + 100 * (i + 1)) for i, a in enumerate(v)] + [a ^ b for a, b in zip(state, v)] + mixed +
                  [wrap(a + 7) for a in last])
        assert list(struct.unpack_from('>32h', actual, 1024)) == expect, (level, case)
        assert struct.unpack_from('>i', actual, 4088)[0] == total + wrap(total), (level, case)
