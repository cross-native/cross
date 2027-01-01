# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare generated big-endian IMEM and DMEM on a standalone RSP."""
import os
from pathlib import Path
import random
import struct
import subprocess
import sys

from units import cc, run

ld, layout, mode = sys.argv[3:6]
here = Path(__file__).resolve().parent
runner = os.getenv('CROSS_RSP_RUNNER')
if mode == 'execute' and not runner:
    sys.exit(77)


def build(source):
    flags = ['-mprofile=n64-rsp', '-O2', '-Werror', '-Wframe-larger-than=0',
             '-fcheck-machine-writes']
    images = []
    for debug in [[], ['-g']]:
        run(cc, *flags, *debug, '-c', source, '-o', 'unit.o')
        run(ld, '-T', layout, '-o', 'imem=imem', '-o', 'dmem=dmem', 'unit.o')
        images.append((Path('imem').read_bytes(), Path('dmem').read_bytes()))
    assert images[0] == images[1], source
    assert 0 < len(images[0][0]) <= 4096 and not images[0][1]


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


def stream(rng):
    ops = {0: 'vmulf', 4: 'vmudl', 5: 'vmudm', 6: 'vmudn', 7: 'vmudh', 8: 'vmacf',
           12: 'vmadl', 13: 'vmadm', 14: 'vmadn', 15: 'vmadh', 16: 'vadd', 17: 'vsub',
           19: 'vabs', 20: 'vaddc', 21: 'vsubc', 32: 'vlt', 33: 'veq', 34: 'vne',
           35: 'vge', 39: 'vmrg', 40: 'vand', 41: 'vnand', 42: 'vor', 43: 'vnor',
           44: 'vxor', 45: 'vnxor', 51: 'vmov'}
    order = list(ops)
    rng.shuffle(order)
    order = [0, 8, 8, 20, 16, 21, 32, 39] + order + rng.choices(order, k=7)
    code = ['''
typedef i16 V [[ext_vector_type(8)]];
global void run() {
    V *p = (V *)256;
    V *dst = (V *)1536;
    u16 *flags = (u16 *)512;
    V r = p[0], a;
    u32 co, cc;
    $::_ctc2(0, 0);
    $::_ctc2(0, 1);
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
    flags[{2*i}] = (u16)co;
    flags[{2*i+1}] = (u16)cc;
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
    for program in range(16):
        descriptor = stream(rng)
        for case in range(16):
            data = bytearray(rng.randbytes(4096))
            data[32] = len(descriptor) // 4
            data[64:64+len(descriptor)] = descriptor
            if case < 2:
                data[256:384] = (b'\x80\0\x7f\xff' if case else b'\0\0\xff\xff') * 32
            check('stream', data, program * 16 + case)
