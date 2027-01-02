# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Loops of the RSP whose passes overlap: clocks, code around them, results."""
import os
from pathlib import Path
import random
import struct
import sys

from units import cc, pass_clocks, run

ld, layout, mode = sys.argv[3:6]
runner = os.getenv('CROSS_RSP_RUNNER')
if mode == 'execute' and not runner:
    sys.exit(77)

source = '''
typedef i16 V [[ext_vector_type(8)]];

// The loads of a pass run beside the sums of the one before.
[[noinline]] global void blend(V *restrict to, const V *from, in V g, u32 n) {
    $::_ctc2(0, 0);
    do {
        V x, y;
        $::_vmulf(x, from[0], g, 8);
        $::_vmacf(x, from[1], g, 9);
        $::_vmulf(y, from[2], g, 10);
        $::_vmacf(y, from[3], g, 11);
        $::_vadd(x, x, y, 0);
        to[0] = x;
        from += 4;
        to++;
    } while (--n != 0);
}

// Here a store may reach what the next pass loads, which stays behind it.
[[noinline]] global void blend_any(V *to, const V *from, in V g, u32 n) {
    $::_ctc2(0, 0);
    do {
        V x, y;
        $::_vmulf(x, from[0], g, 8);
        $::_vmacf(x, from[1], g, 9);
        $::_vmulf(y, from[2], g, 10);
        $::_vmacf(y, from[3], g, 11);
        $::_vadd(x, x, y, 0);
        to[0] = x;
        from += 4;
        to++;
    } while (--n != 0);
}

// A loop that may not run at all, with addresses from memory.
[[noinline]] global V *gather(V *restrict to, const u16 *at, const u16 *stop, in V g) {
    while (at != stop) {
        V x = *(const V *)(uptr)at[0], y = *(const V *)(uptr)at[1];
        $::_vmulf(x, x, g, 8);
        $::_vmacf(x, y, g, 9);
        *to++ = x;
        at += 2;
    }
    return to;
}

// Each pass reads what the one before stored.
[[noinline]] global void chain(V *p, in V g, u32 n) {
    do {
        V x;
        $::_vmulf(x, p[0], g, 8);
        $::_vmacf(x, p[1], g, 9);
        p[1] = x;
        p++;
    } while (--n != 0);
}

// The carry of the last sum of a pass goes into the first of the next, and
// the state of both sums lives on from pass to pass.
[[noinline]] global V ramp(V *restrict to, in V step, in V start, u32 n) {
    V low = start, high = start;
    $::_ctc2(0, 0);
    do {
        V x;
        $::_vadd(x, low, high, 0);
        $::_vmudh(x, x, step, 9);
        to[0] = x;
        $::_vaddc(low, low, step, 8);
        $::_vadd(high, high, step, 9);
        $::_vaddc(low, low, step, 10);
        to++;
    } while (--n != 0);
    return low ^ high;
}

#define data ((V *)256)
#define words ((const u32 *)0xc00)
[[section(".text.start")]] global void start() {
    $::_ctc2(0, 0);
    $::_ctc2(0, 1);
    $::_ctc2(0, 2);
    V g = data[0];
    u32 n = words[0];
    blend(data + 64, data + 1, g, n);
    // `from` behind `to`, so that each pass loads an earlier result.
    blend_any(data + 8, data + words[1], g, n);
    V *end = gather(data + 96, (const u16 *)0xc80, (const u16 *)0xc80 + 2 * words[2], g);
    chain(data + 112, g, n);
    end[0] = ramp(data + 128, g, data[1], n);
    $::_break();
}
'''
flags = ['-mprofile=n64-rsp', '-Wall', '-Werror', '-fcheck-machine-writes']
Path('unit.x').write_text(source)


def clocks(name, *options):
    """The clocks of the loop of a function."""
    run(cc, *flags, *options, '-fasm-clocks', '-S', 'unit.x', '-o', 'unit.s')
    asm = Path('unit.s').read_text()
    return max(pass_clocks(asm[asm.index(f'\n{name}:'):asm.index(f'.end {name}')]))


if mode == 'compile':
    plain = ['-O2', '-fno-modulo-sched']
    assert clocks('blend', '-O2') <= 10 < 16 < clocks('blend', *plain)
    assert clocks('blend', '-O2') < clocks('blend_any', '-O2') < clocks('blend_any', *plain)
    assert clocks('gather', '-O2') <= 10 < clocks('gather', *plain)
    # Code in front of a loop is no gain for a size goal.
    run(cc, *flags, '-Os', '-S', 'unit.x', '-o', 'size.s')
    run(cc, *flags, '-Os', '-fno-modulo-sched', '-S', 'unit.x', '-o', 'same.s')
    assert Path('size.s').read_text() == Path('same.s').read_text()
    sys.exit()

rng = random.Random(1)
inputs = []
for n in (1, 2, 3, 5, 8):
    for rest in (0, 1, n):
        data = bytearray(rng.randbytes(4096))
        struct.pack_into('>3I', data, 0xc00, n, rng.choice([5, 7, 8]), rest)
        struct.pack_into('>32H', data, 0xc80, *(256 + 16 * rng.randrange(64) for _ in range(32)))
        inputs.append(data)
results = []
for options in (['-O0'], ['-O2', '-fno-modulo-sched'], ['-O2'], ['-O3'], ['-O2', '-g']):
    run(cc, *flags, *options, '-c', 'unit.x', '-o', 'unit.o')
    run(ld, '-T', layout, '-o', 'imem=imem', '-o', 'dmem=dmem', 'unit.o')
    pool = Path('dmem').read_bytes()
    assert len(pool) <= 256
    found = []
    for data in inputs:
        Path('input').write_bytes(pool + data[len(pool):])
        run(runner, 'imem', 'input', 'output')
        found.append(Path('output').read_bytes()[256:0xc00])
    results.append(found)
for found in results[1:]:
    assert found == results[0]
