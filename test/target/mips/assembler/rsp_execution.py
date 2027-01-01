# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare generated big-endian IMEM and DMEM on a standalone RSP."""
import os
from pathlib import Path
import random
import re
import struct
import subprocess
import sys

from units import cc, run

ld, layout, mode = sys.argv[3:6]
here = Path(__file__).resolve().parent
runner = os.getenv('CROSS_RSP_RUNNER')
if mode == 'execute' and not runner:
    sys.exit(77)


def build(source, allow_frame=False, defines=(), data_limit=0, listing=False):
    flags = ['-mprofile=n64-rsp', '-O2', '-Werror', '-fcheck-machine-writes', *defines]
    if not allow_frame:
        flags.append('-Wframe-larger-than=0')
    images = []
    for debug in [[], ['-g']]:
        run(cc, *flags, *debug, '-c', source, '-o', 'unit.o')
        run(ld, '-T', layout, '-o', 'imem=imem', '-o', 'dmem=dmem', 'unit.o')
        images.append((Path('imem').read_bytes(), Path('dmem').read_bytes()))
    assert images[0] == images[1], source
    assert 0 < len(images[0][0]) <= 4096 and len(images[0][1]) <= data_limit
    if defines or listing:
        run(cc, *flags, '-S', '-fasm-clocks', source, '-o', 'sound.s')
        return Path('sound.s').read_text()


def check(name, data, case):
    Path('input').write_bytes(data)
    clocks = run(runner, 'imem', 'input', 'output')
    actual = Path('output').read_bytes()
    expect = subprocess.run(['./model', name], input=data, stdout=subprocess.PIPE,
                            check=True, timeout=10).stdout
    assert len(actual) == len(expect) == 4096
    if actual != expect:
        i = next(k for k in range(4096) if actual[k] != expect[k])
        raise AssertionError((name, case, i, actual[i:i+16].hex(), expect[i:i+16].hex()))
    if not case:
        print(name, len(Path('imem').read_bytes()), 'bytes', clocks.strip())
        if match := re.search(r'(\d+) clocks', clocks):
            return int(match[1])


def stream(rng):
    ops = {0: 'vmulf', 1: 'vmulu', 4: 'vmudl', 5: 'vmudm', 6: 'vmudn', 7: 'vmudh',
           8: 'vmacf', 9: 'vmacu',
           12: 'vmadl', 13: 'vmadm', 14: 'vmadn', 15: 'vmadh', 16: 'vadd', 17: 'vsub',
           19: 'vabs', 20: 'vaddc', 21: 'vsubc', 32: 'vlt', 33: 'veq', 34: 'vne',
           35: 'vge', 36: 'vcl', 37: 'vch', 38: 'vcr', 39: 'vmrg', 40: 'vand',
           41: 'vnand', 42: 'vor', 43: 'vnor',
           44: 'vxor', 45: 'vnxor', 51: 'vmov'}
    order = list(ops)
    rng.shuffle(order)
    order = [0, 8, 8, 20, 16, 21, 32, 39, 37, 36] + order + rng.choices(order, k=6)
    assert len(order) <= (256-64)//4
    code = ['''
typedef i16 V [[ext_vector_type(8)]];
global void run() {
    V *p = (V *)256;
    V *dst = (V *)1536;
    u16 *flags = (u16 *)512;
    V r = p[0], a;
    u32 co, cc, ce;
    $::_ctc2(0, 0);
    $::_ctc2(0, 1);
    $::_ctc2(0, 2);
''']
    descriptor = bytearray()
    for i, op in enumerate(order):
        j, e, lane = rng.randrange(1, 8), rng.randrange(16), rng.randrange(8)
        descriptor.extend([op, j, e, lane])
        second = lane if op == 51 else 'r'
        code.append(f'''
    $::_{ops[op]}(r, {second}, p[{j}], {e});
    dst[{2*i}] = r;
    $::_vsar(a, 10);
    dst[{2*i+1}] = a;
    $::_cfc2(co, 0);
    $::_cfc2(cc, 1);
    $::_cfc2(ce, 2);
    flags[{3*i}] = (u16)co;
    flags[{3*i+1}] = (u16)cc;
    flags[{3*i+2}] = (u16)ce;
''')
    for i in range(3):
        code.append(f'    $::_vsar(a, {8+i}); ((V *)3584)[{i}] = a;\n')
    code.append('    $::_break();\n}\n')
    Path('stream.x').write_text(''.join(code))
    build('stream.x')
    return descriptor


rng = random.Random(0x6401)
if mode == 'execute':
    run(os.environ.get('HOST_CC', 'cc'), '-std=c99', '-O2', here / 'rsp_model.c', '-o', 'model')
for name in ('resample', 'matrix'):
    build(here / ('rsp_' + name + '.x'))
    if mode == 'execute':
        for case in range(128):
            data = bytearray(rng.randbytes(4096))
            # Include zero, both saturation limits and exact half-way ties.
            if case < 4:
                data[256:1536] = (b'\0\0', b'\x80\0', b'\x7f\xff', b'\0\x40')[case] * 640
            struct.pack_into('>II', data, 16, rng.randrange(32 << 16), rng.randrange(4 << 16))
            check(name, data, case)
if mode == 'execute':
    # Interleave high and low halves of both operations on the shared divider.
    Path('divider.x').write_text('''
typedef i16 V [[ext_vector_type(8)]];
global void run() {
    V x = *(V *)256, r = x;
    $::_vrcp(r, 0, x, 8);
    $::_vrsqh(r, 1, x, 9);
    $::_vrcpl(r, 2, x, 10);
    $::_vrcph(r, 3, x, 11);
    $::_vrsql(r, 4, x, 12);
    $::_vrcph(r, 5, x, 8);
    $::_vrsq(r, 6, x, 8);
    $::_vrsqh(r, 7, x, 8);
    *(V *)512 = r;
    $::_break();
}
''')
    build('divider.x')
    for case in range(32):
        data = bytearray(rng.randbytes(4096))
        struct.pack_into('>HII', data, 256, 4**(case % 8), 4**(case % 16), 4**(15-case % 16))
        check('divider', data, case)
    for program in range(16):
        descriptor = stream(rng)
        for case in range(16):
            data = bytearray(rng.randbytes(4096))
            data[32] = len(descriptor) // 4
            data[64:64+len(descriptor)] = descriptor
            if case < 2:
                data[256:384] = (b'\x80\0\x7f\xff' if case else b'\0\0\xff\xff') * 32
            check('stream', data, program * 16 + case)


def transfers(name, source):
    Path('transfer.x').write_text('typedef i16 V [[ext_vector_type(8)]];\n' + source)
    build('transfer.x', allow_frame=name in ('loop', 'pressure'))
    for i in range(16):
        data = bytearray(rng.randbytes(4096))
        struct.pack_into('>I', data, 16, i if name == 'unaligned' else 256)
        if i % 2 == 0:
            data[288:290] = bytes(2)
        Path('input').write_bytes(data)
        run(runner, 'imem', 'input', 'output')
        actual = Path('output').read_bytes()
        if name == 'pressure':
            assert actual[1024:1600] == data[256:832], (name, i)
            continue
        if name == 'loop':
            x = struct.unpack_from('>8h', data, 256)
            y = struct.unpack_from('>8h', data, 272)
            result = [a ^ max(-32768, min(32767, a + 4*b)) for a, b in zip(x, y)]
            assert struct.unpack_from('>8h', actual, 288) == tuple(result), (name, i)
            continue
        if name == 'transpose':
            for lane in range(8):
                pos = 272 + 18*lane
                data[pos:pos+2] = data[512+2*lane:514+2*lane]
            data[768:784] = data[512:528]
        elif name == 'unaligned':
            data[527-i:543-i] = data[256+i:272+i]
        elif name == 'alias':
            data[256:260] = bytes.fromhex('002a0011')
            data[32:36] = bytes.fromhex('00000011')
            data[512:528] = data[272:288]
            data[514:516] = bytes.fromhex('0011')
        else:
            x = struct.unpack_from('>8h', data, 256)
            y = struct.unpack_from('>8h', data, 272)
            q, = struct.unpack_from('>h', data, 288)
            for j in range(8):
                z = q if q and j == 1 else x[j]
                dot = x[j] * (y[j] + z)
                clipped = max(-32768, min(32767, (dot + 16384) // 32768))
                struct.pack_into('>h', data, 512 + 2*j, clipped)
        assert data == actual, (name, i)


if mode == 'execute':
    transfers('unaligned', '''
typedef V U [[aligned(1)]];
global void run() {
    u32 i = *(u32 *)16;
    U *a = (U *)(256 + i);
    U *b = (U *)(512 + (15-i));
    *b = *a;
    $::_break();
}
''')
    transfers('alias', '''
global void run() {
    i16 *p = (i16 *)256;
    i16 *q = (i16 *)*(u32 *)16;
    V v = *(V *)272;
    p[0] = 17;
    $::_lsv(v, 2, q[0]);
    p[0] = 42;
    $::_ssv(v, 2, q[1]);
    *(u32 *)32 = (u32)p[1];
    *(V *)512 = v;
    $::_break();
}
''')
    transfers('branch', '''
global void run() {
    V x = *(V *)256, y = *(V *)272, r, save = x;
    i16 *q = (i16 *)288;
    $::_vmulf(r,x,y,0);
    if (*q) { $::_lsv(x,2,*q); }
    $::_vmacf(r,x,save,0);
    *(V *)512 = r;
    $::_break();
}
''')
    transfers('transpose', '''
global void run() {
    V *p = (V *)*(u32 *)16;
    V *a = (V *)512;
    V *b = (V *)768;
    $::_ltv(p[1], 0, a[0]);
    $::_stv(p[1], 0, b[0]);
    $::_break();
}
''')
    transfers('loop', '''
[[noinline]] global V add(in V a, in V b, in u32 n) {
    while (n) {
        $::_vadd(a, a, b, 0);
        n--;
    }
    return a;
}
[[section(".text.start")]] global void run() {
    V *a = (V *)256;
    V x = a[0];
    V y = add(x, a[1], 4);
    $::_vxor(y, x, y, 0);
    a[2] = y;
    $::_break();
}
''')
    transfers('pressure', '[[noinline]] global void flood(in V *a, in V *b) {\n' +
              ''.join(f' V x{i}=a[{i}];\n' for i in range(36)) +
              ''.join(f' b[{i}]=x{i};\n' for i in range(36)) + '''
}
[[section(".text.start")]] global void run() {
    flood((V *)256, (V *)1024);
    $::_break();
}
''')


# Run both spellings on exactly the same inputs, including rounding ties
# and products at the signed endpoints. Some runners also report clocks.
for kernel in ('RESAMPLE', 'PREDICT', 'MIX'):
    times = []
    for raw in (False, True):
        defines = ['-D' + kernel] + (['-DBUILTINS'] if raw else [])
        asm = build(here / 'rsp_sound.x', defines=defines, data_limit=16)
        if kernel == 'RESAMPLE':
            assert asm.count('\tldv\t') == 16 and '\tlsv\t' not in asm
            # Moving a half-loaded vector inside a live dot product
            # would take sixteen transfers to preserve the accumulator.
            assert '\tmfc2\t' not in asm and '\tmtc2\t' not in asm
            assert '\tvor\t' not in asm
        if kernel == 'MIX':
            assert asm.count('\tvmulf\t') == 4 and '\tmtc2\t' not in asm
        if mode == 'compile':
            continue
        rng = random.Random(0x6403)
        pool = Path('dmem').read_bytes()
        for case in range(128):
            data = bytearray(rng.randbytes(4096))
            data[:len(pool)] = pool
            if case < 4:
                data[256:1536] = (b'\0\0', b'\x80\0', b'\x7f\xff', b'\0\x40')[case] * 640
            struct.pack_into('>II', data, 16, rng.randrange(128 << 16), rng.randrange(32 << 16))
            clocks = check(kernel, data, case)
            if clocks is not None:
                times.append(clocks)
    if times:
        assert times[0] <= times[1], (kernel, times)


# The filter rounds each product separately. Include short counts,
# odd fractions, and a final store over the old four-sample history.
build(here / 'rsp_filter.x', data_limit=16)
if mode == 'execute':
    rng = random.Random(0x6404)
    pool = Path('dmem').read_bytes()
    for case in range(128):
        data = bytearray(rng.randbytes(4096))
        data[:len(pool)] = pool
        pitch = (0, 1, 32768, 65535)[case % 4] if case < 16 else rng.randrange(65536)
        count = 320 if case < 4 else case - 4 if case < 21 else rng.randrange(321)
        start = 320 if case < 4 else rng.randrange(320, 354, 2)
        room = 320 - max(16, (count + 15) & ~15)
        end = 32 * rng.randrange(room // 32 + 1)
        struct.pack_into('>5H', data, 128, case % 2, pitch, count, start, end)
        if case == 2:
            data[144:154] = b'\x80\x00' * 5
            data[256:768] = b'\x80\x00' * 256
        check('filter', data, case)


# Exercise both the peeled passes and the repeated back edge. Check
# the state after the last store, including all eight wrapping gains.
for kernel in ('RESAMPLE', 'PREDICT', 'MIX'):
    asm = build(here / 'rsp_blocks.x', defines=['-D' + kernel], data_limit=16)
    assert '\tmfc2\t' not in asm and '\tmtc2\t' not in asm
    # What the loop waits for at its head counts in its clocks. Count down
    # by one iteration or up by the size of the four buses.
    clocks = [int(n) for n in re.findall(r'wait 1 branch.*?# block \d+ total (\d+) clocks', asm, re.S)]
    assert min(clocks) <= {'RESAMPLE': 85, 'PREDICT': 27, 'MIX': 16}[kernel], (kernel, clocks)
    step = '64' if kernel == 'MIX' else '-1'
    counters = re.findall(r'\taddiu\t(\$\w+),\1,' + step + r'\s', asm)
    assert any(f'\tbne\t{reg},' in asm for reg in counters), kernel
    if mode == 'execute':
        rng = random.Random(0x6405)
        pool = Path('dmem').read_bytes()
        for case in range(64):
            data = bytearray(rng.randbytes(4096))
            data[:len(pool)] = pool
            blocks = 16 - case % 16
            struct.pack_into('>III', data, 16, rng.randrange(64 << 16),
                             rng.randrange(2 << 16), blocks)
            check('blocks_' + kernel, data, case)


def check_mixer_loop(source, budget):
    asm = build(here / source, data_limit=128, listing=True)
    # The self-loop listing includes the compulsory taken branch.
    loop = re.search(r'wait 1 branch\n.*?# block \d+ total (\d+) clocks', asm, re.S)
    assert loop and int(loop[1]) <= budget, (source, loop and loop[1])


# The four bus sums round only after adding both products. Compare
# the fractional state even when the whole part stops at the target.
check_mixer_loop('rsp_envelope.x', 31)
if mode == 'execute':
    rng = random.Random(0x6406)
    pool = Path('dmem').read_bytes()
    for case in range(128):
        data = bytearray(rng.randbytes(4096))
        data[:len(pool)] = pool
        reset = case % 2
        count = 320 if case < 4 else (case-4)//2 if case < 72 else rng.randrange(321)
        start = 32*rng.randrange((320-max(32, count))//32+1)
        struct.pack_into('>7H', data, 128, reset, count, start,
                         *(start+b for b in (1088, 1408, 1728, 2048)))
        struct.pack_into('>HH', data, 144, rng.randrange(32768), rng.randrange(32768))
        params = 240 if reset else 224
        for side in range(2):
            rate = rng.choice([0, 65535, 65536, 65537, 0x7fffffff,
                               rng.randrange(1 << 31), rng.randrange(131072)])
            struct.pack_into('>HI', data, params+6*side, rng.randrange(32768), rate)
        struct.pack_into('>HH', data, params+12, rng.randrange(32768), rng.randrange(32768))
        check('envelope', data, case)


# Exercise signed gains, including a zero-length command and in-place
# reads from a destination that is itself scaled by 32767/32768.
check_mixer_loop('rsp_mix.x', 11)
if mode == 'execute':
    rng = random.Random(0x6407)
    pool = Path('dmem').read_bytes()
    for case in range(96):
        data = bytearray(rng.randbytes(4096))
        data[:len(pool)] = pool
        count = 320 if case < 8 else case-8 if case < 42 else rng.randrange(321)
        gain = (-32768, 32767, -1, 0)[case//2] if case < 8 else rng.randrange(-32768, 32768)
        src = 32*rng.randrange(10)
        dst = src if case % 2 else 640+32*rng.randrange(10)
        struct.pack_into('>hHHH', data, 128, gain, count, src, dst)
        check('mix', data, case)
