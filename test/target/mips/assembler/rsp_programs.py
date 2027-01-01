# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tiny absolute addresses, frame limits, split images and both bounds."""
from pathlib import Path
import sys

from units import assembler, cc, run

ld, layout = sys.argv[3:5]
profile = '-mprofile=n64-rsp'
source = Path('unit.x')
source.write_text('''
global u32 item = 123;
[[section(".text.start")]]
global void run() {
    item += 3;
    $::_break();
}
''')
flags = [profile, '-O2', '-Wframe-larger-than=0', '-Werror', '-fcheck-machine-writes']
run(cc, *flags, '-S', source, '-o', 'unit.s')
asm = Path('unit.s').read_text()
assert '%lo(item)' in asm and 'lui' not in asm and 'addiu\t$sp' not in asm, asm
link = [ld, '-T', layout, '-o', 'imem=imem', '-o', 'dmem=dmem', 'unit.o']
images = []
for debug in [[], ['-g']]:
    run(cc, *flags, *debug, '-c', source, '-o', 'unit.o')
    run(*link)
    images.append((Path('imem').read_bytes(), Path('dmem').read_bytes()))
assert images[0] == images[1] and images[0][1] == bytes.fromhex('0000007b')
for op in ['*', '/', '%']:
    source.write_text('global i32 f(i32 a, i32 b) { return a ' + op + ' b; }\n')
    assert 'scalar multiply' in run(cc, *flags, '-S', source, '-o', 'unit.s', reject=True)
for section, memory in [('text', 'IMEM'), ('data', 'DMEM'), ('bss', 'DMEM')]:
    for size in [4096, 4100]:
        Path('limit.s').write_text(f'.{section}\n.space {size}\n')
        run(assembler, profile, 'limit.s', '-o', 'unit.o')
        error = run(*link, reject=size > 4096)
        if size > 4096:
            assert memory in error, error
