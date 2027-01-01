# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""RSP instruction fields, including both notations for elements."""
from pathlib import Path
import struct
import sys

from units import assembler, run

program = []
expected = []


def add(text, word):
    program.append(text)
    expected.append(word)


ops = ('vmulf vmulu vrndp vmulq vmudl vmudm vmudn vmudh '
       'vmacf vmacu vrndn vmacq vmadl vmadm vmadn vmadh '
       'vadd vsub - vabs vaddc vsubc').split()
ops += ['-'] * 10 + 'vlt veq vne vge vcl vch vcr vmrg vand vnand vor vnor vxor vnxor'.split()
selectors = ['', '[$1]', '[0q]', '[1q]'] + [f'[{i}h]' for i in range(4)] + [f'[{i}]' for i in range(8)]
for fn, op in enumerate(ops):
    if op in ('-', 'vmacq'):
        continue
    for e, selector in enumerate(selectors):
        add(f'{op} $v31,$v01,$v3{selector}', 0x4a030fc0 | e << 21 | fn)
for e in range(8, 11):
    add(f'vsar $v31,{e}', 0x4a0007dd | e << 21)
add('vmacq $v31', 0x4a0007cb)
add('vnop', 0x4a000037)
add('vnull', 0x4a00003f)
for fn, op in enumerate('vrcp vrcpl vrcph vmov vrsq vrsql vrsqh'.split(), 48):
    for i in range(8):
        add(f'{op} $v31[{i}],$v00[{7-i}]', 0x4a0047c0 | (15-i) << 21 | i << 11 | fn)
for i, scale in enumerate([1, 2, 4, 8, 16, 16, 8, 8, 16, 16, 16, 16]):
    for op, base in [('l', 0xc89f0000), ('s', 0xe89f0000)]:
        if i == 10 and op == 'l':
            continue
        for e in range(16):
            for n in [-64, -1, 0, 63]:
                add(f'{op}{"bsldqrpuhfwt"[i]}v $v31[{e}],{n*scale}($4)',
                    base | i << 11 | e << 7 | (n & 127))
for k, direction in enumerate(['f', 't']):
    for e in range(16):
        add(f'm{direction}c2 $4,$v31[{e}]', 0x4804f800 | k << 23 | e << 7)
    for n, name in enumerate(['vco', 'vcc', 'vce']):
        add(f'c{direction}c2 $4,${name}', 0x48440000 | k << 23 | n << 11)
    names = ('sp.mem_addr sp.dram_addr sp.rd_len sp.wr_len sp.status sp.dma_full sp.dma_busy '
             'sp.semaphore dpc.start dpc.end dpc.current dpc.status dpc.clock dpc.bufbusy '
             'dpc.pipebusy dpc.tmem')
    for n, name in enumerate(names.split()):
        add(f'm{direction}c0 $4,${name}', 0x40040000 | k << 23 | n << 11)
add('vadd $v00,$v0,$v1.e0', 0x4b010010)
add('vxor $v31,$v00,$v1.q1', 0x4a6107ec)
add('vmudh $v31,$v00,$v1.h2', 0x4ac107c7)
add('vmov $v31.e4,$v1.e3', 0x4b6167f3)
add('mtc2 $4,$v31.e7', 0x4884ff00)
add('lqv $v31.b3,($4)', 0xc89f2180)
add('lw $4,1($5)', 0x8ca40001)
add('addu $4,$4,$4', 0x00842021)
add('break', 13)
flags = ['-target', 'mips-unknown-elf', '-march=rsp']


def assemble(lines, reject=False):
    Path('rsp.s').write_text('.text\n.set noreorder\n' + '\n'.join(lines) + '\n')
    run(assembler, *flags, 'rsp.s', '-o', 'rsp.o', reject=reject)


assemble(program)
data = Path('rsp.o').read_bytes()
assert data[:6] == b'\x7fELF\1\2'
start, = struct.unpack_from('>I', data, 32)
stride, count, strings = struct.unpack_from('>HHH', data, 46)
sections = [struct.unpack_from('>10I', data, start + i * stride) for i in range(count)]
offset, = [s[4] for s in sections if data.startswith(b'.text\0', sections[strings][4] + s[0])]
for i, word in enumerate(expected):
    got, = struct.unpack_from('>I', data, offset + 4*i)
    assert got == word, (program[i], hex(got), hex(word))

Path('imem').write_bytes(data[offset:offset+4*len(expected)])
listing = run(sys.executable, Path(__file__).with_name('rsp_disasm.py'), 'imem').splitlines()[2:]
assert len(listing) == len(expected)
assert not any(line.startswith('.word') for line in listing)
assert 'mfc0 $4,$sp.status' in listing and 'cfc2 $4,$vcc' in listing
assert 'vmulf $v31,$v01,$v03[0q]' in listing and 'lqv $v31[3],0($4)' in listing
assemble(listing)
assert Path('rsp.o').read_bytes()[offset:offset+4*len(listing)] == Path('imem').read_bytes()

for bad in ['mult $4,$5', 'div $0,$4,$5', 'mflo $2', 'mthi $3', 'lwl $2,0($3)',
            'swl $4,0($5)', 'syscall', 'rfe', 'tlbp', 'lwc1 $f0,0($2)', 'mfc0 $2,$16',
            'vadd $v32,$v0,$v1', 'vxor $v0,$v1,$v2[8]', 'vmov $v1[8],$v3[0]',
            'lqv $v1[0],8($4)', 'slv $v1,256($4)', 'lpv $v1,-520($4)', 'mtc2 $4,$v5[16]']:
    assemble([bad], reject=True)
