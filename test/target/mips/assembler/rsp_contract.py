# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A fixed-address, register-only routine and its independent caller."""
import os
from pathlib import Path
import random
import re
import struct
import sys

from units import assembler, cc, run

ld, layout = sys.argv[3:5]
profile = '-mprofile=n64-rsp'
source = '''typedef i16 V [[ext_vector_type(8)]];
global V bias = {10,20,30,40,50,60,70,80};
[[section(".text.filter"), clobber("t4", "at", "v11")]]
global V filter(in V x "v05", in V w "v17", in u32 k "s2") -> "v23" {
    V a = bias, b, r;
    u32 next = k + 3;
    $::_mtc2(next, a, 2);
    $::_vxor(b, x, w, 0);
    $::_vmulf(r, a, b, 0);
    return r;
}
'''
Path('slot.ld').write_text('''
image imem (.v = 0x1800, .p = 0) {
    text { *:*(.text.filter .text .text.*) };
    assert(.v <= 0x1900, "filter code exceeds slot");
}
image dmem (.v = 0x600, .p = 0) {
    data { *:*(.rodata* .data* .sdata*) };
    assert(.v <= 0x610, "filter data exceeds slot");
}
''')
flags = [profile, '-O2', '-Wframe-larger-than=0', '-Werror', '-fcheck-machine-writes']
for remove, register in [(', "v11"', 'v[0-9][0-9]'), ('"t4", ', '[a-z][0-9]'), ('"at", ', 'at')]:
    Path('filter.x').write_text(source.replace(remove, ''))
    error = run(cc, *flags, '-S', 'filter.x', '-o', 'filter.s', reject=True)
    assert re.search("writes '" + register + "' outside its clobber contract", error), error
Path('filter.x').write_text(source)
run(cc, *flags, '-S', 'filter.x', '-o', 'filter.s')
asm = Path('filter.s').read_text()
assert 'jr\t$ra' in asm and '($sp)' not in asm and '%lo(bias)' in asm, asm
images = []
for debug in [[], ['-g']]:
    run(cc, *flags, *debug, '-c', 'filter.x', '-o', 'filter.o')
    run(ld, '-T', 'slot.ld', '-o', 'imem=code', '-o', 'dmem=coeff', 'filter.o')
    images.append((Path('code').read_bytes(), Path('coeff').read_bytes()))
assert images[0] == images[1]
code, coeff = images[0]
assert len(code) <= 256 and coeff == struct.pack('>8h', *range(10, 81, 10))
Path('caller.s').write_text('''
.text
.set noreorder
addiu $s2,$zero,256
lqv $v05,0($s2)
lqv $v17,16($s2)
jal 0x1800
nop
sqv $v23,32($s2)
sqv $v05,48($s2)
sqv $v17,64($s2)
break
''')
run(assembler, profile, 'caller.s', '-o', 'caller.o')
run(ld, '-T', layout, '-o', 'imem=imem', '-o', 'dmem=dmem', 'caller.o')
Path('imem').write_bytes(Path('imem').read_bytes().ljust(2048, b'\0') + code)
if runner := os.getenv('CROSS_RSP_RUNNER'):
    initial = bytearray(random.Random(0x6402).randbytes(4096))
    initial[1536:1552] = coeff
    Path('dmem').write_bytes(initial)
    run(runner, 'imem', 'dmem', 'actual')
    a = [10, 259, 30, 40, 50, 60, 70, 80]
    x = struct.unpack_from('>8h', initial, 256)
    w = struct.unpack_from('>8h', initial, 272)
    result = [(i * (j ^ k) + 16384) // 32768 for i, j, k in zip(a, x, w)]
    struct.pack_into('>8h', initial, 288, *result)
    initial[304:336] = initial[256:288]
    assert initial == Path('actual').read_bytes()
