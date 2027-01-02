# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the MIPS pair model with the vector pipe and a single-issue variant."""
import os
from pathlib import Path
import random
import struct
import sys

from units import cc, run

flags = ['-mprofile=n64-rsp', '-O2', '-fcheck-machine-writes']
model = run(cc, *flags, '--print-model-entry=cpu:rsp')
for setting in ('pipe.cop2=2', 'pipe.memory=1', 'pipe.move2=1', 'pair.lockstep=1',
                'pair.branch-last=1', 'store.load-distance=2', 'store.cop-moves=1',
                'taken.delay=1', 'taken.pair-align=3'):
    assert f'"{setting}"' in model
costs = run(cc, *flags, '--print-costs')
for n, words in [(3, 'lb lhu lw mfc2 cfc2 mfc0'), (4, 'lsv lqv vmulf vmacf mtc2')]:
    for word in words.split():
        assert f'\n{word}  latency: {n}  issue: 1' in costs
option = '--model=timing.xm'
for bad in ('pair.lockstep=2', 'store.load-distance=32', 'taken.pair-align=7'):
    Path('timing.xm').write_text(model.replace('pair.lockstep=1', bad))
    assert 'invalid or duplicate schedule setting' in run(
        cc, *flags, option, '--print-costs', reject=True)
Path('timing.xm').write_text(model.replace('pipe.cop2=2', 'pipe.cop2=1'))


def body(source, *args):
    asm = run(cc, *flags, *args, '-S', source, '-o', '-')
    return [line.strip() for line in asm.splitlines()
            if line.startswith('\t') and not line.startswith('\t.')]


matrix = Path(__file__).with_name('rsp_matrix.x')
words = body(matrix, '-fno-schedule-insns')
assert words == body(matrix, '-fno-schedule-insns', '-g')
assert words != body(matrix, '-fno-schedule-insns', option)
assert [w.split()[0] for w in words if w.startswith('vm')] == ['vmulf', *['vmacf'] * 3] * 4

# Without the second pass only the value scheduler can keep several
# completed rows in flight. Dead intermediate results still update ACC.
tiles = Path('tiles.x')
tiles.write_text('''
typedef i16 V [[ext_vector_type(8)]];
global void tiles(in V *p, in V *q) {
    V x = p[0], y = p[1], z = p[2], w = p[3], r;
''' + ''.join(f'''
    $::_vmulf(r,x,y,{i});
    $::_vmacf(r,z,w,{i});
    q[{i}] = r;
''' for i in range(4)) + '}')
for enabled in (False, True):
    options = ['-fno-schedule-insns2']
    if not enabled:
        options.append('-fno-schedule-insns')
    code = body(tiles, *options)
    assert code == body(tiles, *options, '-g')
    ops = [w.split()[0] for w in code]
    assert [op for op in ops if op.startswith('vm')] == ['vmulf', 'vmacf'] * 4
    ready = ops[:ops.index('sqv')].count('vmacf')
    assert (ready > 1) == enabled, code

# A four-cycle load feeds a four-cycle product. Count the main group
# and the scalar remainder. A single-cycle load removes the interlock.
# Passes that overlap would add products in front of the loop.
loop = Path('loop.x')
loop.write_text('''
typedef i16 V [[ext_vector_type(8)]];
global void run() {
    V *dst = (V *)1024, *src = (V *)256;
    V c = *(V *)32;
    u32 n = *(u32 *)16;
    for (u32 i = 0; i < n; i++) {
        V t;
        $::_vmulf(t,src[i],c,0);
        dst[i] = t;
    }
    $::_break();
}
''')
load = 'instruction "lqv" {\n        latency = '
Path('timing.xm').write_text(model.replace(load + '4', load + '1'))
for args, products in [([], 5), (['-funroll-factor=2'], 3), (['-fno-unroll-loops'], 1), ([option], 1)]:
    assert sum(w.startswith('vmulf') for w in body(loop, '-fno-modulo-sched', *args)) == products, args

# Pay one NOP on entry only if a backedge saves a cycle. The decrement
# can issue with VXOR at an even word, but never at an odd target. The
# last VXOR takes the slot of the branch, which issues with the second.
align = Path('align.x')
loop_words = ['addiu', 'vxor', 'vxor', 'bne', 'vxor']
for initial, expected in [('++n;', ['addiu', 'nop', *loop_words]), ('', loop_words)]:
    align.write_text('''
typedef i16 V [[ext_vector_type(8)]];
global V start(in V x, in V y, in V z, in V w, in u32 n) {
    ''' + initial + '''
    do {
        $::_vxor(x,x,w,0);
        $::_vxor(y,y,w,0);
        $::_vxor(z,z,w,0);
    } while (--n);
    $::_vxor(x,x,y,0);
    $::_vxor(x,x,z,0);
    return x;
}
''')
    code = body(align)
    assert [w.split()[0] for w in code[:len(expected)]] == expected, code
    assert code == body(align, '-g')
    if initial:
        Path('timing.xm').write_text(model.replace('taken.pair-align=3', 'taken.pair-align=0'))
        assert [w.split()[0] for w in body(align, option)[:6]] == ['addiu', *loop_words]
        listed = body(align, '-fasm-clocks')
        assert '# block 1 total 2 clocks' in listed
        assert '# block 2 total 4 clocks' in listed
        assert listed[3].endswith('# clock 2 pair 1 wait 1 branch'), listed
        assert listed[4].endswith('# clock 2 pair 2')
        assert listed[7].startswith('vxor') and listed[7].endswith('# clock 4')
        assert listed == body(align, '-g', '-fasm-clocks')

if runner := os.getenv('CROSS_RSP_RUNNER'):
    ld, layout = sys.argv[3:5]
    run(cc, *flags, '-c', loop, '-o', 'loop.o')
    run(ld, '-T', layout, '-o', 'imem=imem', '-o', 'dmem=dmem', 'loop.o')
    data = bytearray(random.Random(64).randbytes(4096))
    for n in range(18):
        struct.pack_into('>I', data, 16, n)
        Path('input').write_bytes(data)
        run(runner, 'imem', 'input', 'output')
        expected = data.copy()
        for i in range(n * 8):
            a, = struct.unpack_from('>h', data, 256 + 2*i)
            b, = struct.unpack_from('>h', data, 32 + 2*(i % 8))
            struct.pack_into('>h', expected, 1024 + 2*i, min(32767, (a*b + 16384) // 32768))
        assert Path('output').read_bytes() == expected, n


# Coprocessor moves use the load and store ports. The third move
# encounters both reservations, two cycles behind the first two.
bus = Path('bus.x')
bus.write_text('''
global void run() {
    $::_ctc2(0,0);
    $::_ctc2(0,1);
    $::_ctc2(0,2);
    $::_break();
}
''')
listed = body(bus, '-fasm-clocks')
assert listed[2].endswith('# clock 5 wait 2 memory'), listed
assert listed[4] == '# block 1 total 6 clocks'
assert listed[-1] == '# block 2 total 2 clocks'

# While a vector input is pending the older word can itself be
# blocked by a load from two cycles before.
bus.write_text('''
typedef i16 V [[ext_vector_type(8)]];
global void run() {
    V x = *(V *)256, t;
    $::_ctc2(0,1);
    $::_vmulf(t,x,x,0);
    $::_break();
}
''')
listed = body(bus, '-fasm-clocks')
assert listed[1].endswith('# clock 5 pair 1 wait 1 vector wait 1 memory wait 1 vector'), listed
assert listed[2].endswith('# clock 5 pair 2')

# Identical suffixes at different clocks must still share code. The
# jump and its filled slot are inserted after local scheduling.
tails = Path('tails.x')
tails.write_text('''
[[noinline]] global u32 a(u32 x) {
    x = (x ^ 13) + 11;
    x = x ^ 99;
    return (x >> 4) + x;
}
[[noinline]] global u32 b(u32 x) {
    x = (x ^ 37) + 4;
    x = (x ^ 13) + 11;
    x = x ^ 99;
    return (x >> 4) + x;
}
''')
plain = body(tails, '-Os')
assert plain[0].startswith('beq') and '.Lcross.tail.' in plain[0]
listed = body(tails, '-Os', '-fasm-clocks')
assert [w.split('\t# clock ')[0] for w in listed if '# clock ' in w] == plain, listed
assert listed[0].endswith('# clock 1') and listed[1].endswith('# clock 2')
assert listed[2] == '# block 1 total 2 clocks'
assert listed[-1] == '# block 2 total 5 clocks'
