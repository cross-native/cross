# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""GTE defaults, selectors, register banks, built-ins and pipeline gaps."""
from itertools import product
from pathlib import Path
import shutil
import sys

from units import assemble, compile_unit, run, words

ps1 = '-mprofile=ps1'
data = """VXY0 VZ0 VXY1 VZ1 VXY2 VZ2 RGBC OTZ IR0 IR1 IR2 IR3 SXY0 SXY1 SXY2 SXYP
          SZ0 SZ1 SZ2 SZ3 RGB0 RGB1 RGB2 RES1 MAC0 MAC1 MAC2 MAC3 IRGB ORGB LZCS LZCR"""
control = """RT11RT12 RT13RT21 RT22RT23 RT31RT32 RT33 TRX TRY TRZ L11L12 L13L21
             L22L23 L31L32 L33 RBK GBK BBK LR1LR2 LR3LG1 LG2LG3 LB1LB2 LB3
             RFC GFC BFC OFX OFY H DQA DQB ZSF3 ZSF4 FLAG"""
source, reference, expected = [], [], []
for i, (d, c) in enumerate(zip(data.split(), control.split(), strict=True)):
    for op, name, base in (('mtc2', d, 0x48840000), ('ctc2', c, 0x48c40000),
                           ('mfc2', d, 0x48040000), ('cfc2', c, 0x48440000)):
        source.append(f'{op} $4,${name}')
        reference.append(f'{op} $4,${i}')
        expected.append(base | i << 11)
    for op, base in (('lwc2', 0xc884fffc), ('swc2', 0xe884fffc)):
        source.append(f'{op} {d.lower()},-4($4)')
        reference.append(f'{op} ${i},-4($4)')
        expected.append((base & ~0x1f0000) | i << 16)

# Conventional COP2 fields including the ignored command number.
defaults = dict(rtps=0x0180001, rtpt=0x0280030, nclip=0x1400006, avsz3=0x158002d,
                avsz4=0x168002e, mvmva=0x0400012, sqr=0x0a00428, op=0x170000c,
                ncs=0x0c8041e, nct=0x0d80420, nccs=0x108041b, ncct=0x118043f,
                ncds=0x0e80413, ncdt=0x0f80416, cc=0x138041c, cdp=0x1280414,
                dcpl=0x0680029, dpcs=0x0780010, dpct=0x0f8002a, intpl=0x0980011,
                gpf=0x190003d, gpl=0x1a0003e)
for op, command in defaults.items():
    source.append(op)
    reference.append(f'cop2 {command}')
    expected.append(0x4a000000 | command)
    for sf, lm in product(range(2), repeat=2):
        for mx, v, cv in product(range(4 if op == 'mvmva' else 1), repeat=3):
            args = [sf, mx, v, cv, lm] if op == 'mvmva' else [sf, lm]
            source.append(op + ' ' + ','.join(map(str, args)))
            bits = sf << 19 | mx << 17 | v << 15 | cv << 13 | lm << 10
            value = (command & ~0x80400) | bits
            reference.append(f'cop2 {value}')
            expected.append(0x4a000000 | value)

assert assemble('\n'.join(source), ps1) == tuple(expected)
if gnu := shutil.which('mips64-elf-as'):
    Path('ref.s').write_text('.set noreorder\n' + '\n'.join(reference) + '\n')
    run(gnu, '-march=r3000', '-EL', 'ref.s', '-o', 'ref.o')
    assert words('ref.o')[:len(expected)] == tuple(expected)
for bad in ('ctc2 $4,$IR0', 'mfc2 $4,$FLAG', 'mvmva 1,4,0,2,1', 'rtps 2'):
    assemble(bad, ps1, reject=True)
for bad in ('rtpt', 'lwc2 $VXY0,0($4)'):
    assemble(bad, '-mprofile=r3000-o32', reject=True)

commands = ''.join(f'$::_{name}();' for name in defaults)
code = compile_unit('global void commands() {' + commands + '}', ps1, '-O2')
assert [w & 0x1ffffff for w in code if w >> 25 == 0x25] == list(defaults.values())
compile_unit('global void bad() { $::_mvmva(0,1,2,4,0); }', ps1, reject=True)
routine = Path(sys.argv[3]).read_text().split('### Transforming a triangle')[1].split('```text\n')[1].split('```')[0]
for level in ('-O0', '-O2', '-Os'):
    code = compile_unit(routine, ps1, level)
    command = code.index(0x4a280030)
    loads = [i for i, w in enumerate(code) if w >> 26 == 50]
    assert [code[i] >> 16 & 31 for i in loads] == list(range(6))
    assert command - loads[-1] >= 3
    assert [w >> 16 & 31 for w in code[command:] if w >> 26 == 58] == [12, 13, 14]
    for write, read, rs in [('mtc2', 'mfc2', 0), ('ctc2', 'cfc2', 2)]:
        code = compile_unit(f"""global u32 f(in u32 x) {{
            u32 y;
            $::_{write}(x, 1);
            $::_mvmva(1,2,3,1,0);
            $::_{read}(y, 1);
            return y + 7;
        }}""", ps1, level)
        command = code.index(0x4a4da012)
        transfer = next(i for i, w in enumerate(code) if w >> 21 == 0x240 + rs)
        assert command - next(i for i, w in enumerate(code) if w >> 21 == 0x244 + rs) >= 3
        assert transfer > command
        assert code[transfer + 1] >> 21 & 31 != code[transfer] >> 16 & 31
        reordered = assemble(f'.set reorder\n{write} $4,$1\nrtps\n{read} $4,$1\naddiu $4,$4,1', ps1)
        assert reordered[1:4] == (0, 0, 0x4a180001)
        assert reordered[5] == 0

# The user model in the manual shares the CP2 transfers and has its own command.
models = Path(sys.argv[3]).with_name('models.md').read_text()
example = models.split('This example adds a command')[1].split('```text\n')[1].split('```')[0]
Path('geometry.xm').write_text(example)
custom = ('--model=geometry.xm', '-target', 'mipsel-unknown-elf', '-march=geometry')
assert assemble('mtc2 $4,VERTEX\nctc2 $5,Scale\nproject 3', *custom) == (
    0x48842000, 0x48c52000, 0x4a000003)
code = compile_unit('global void f(in u32 x) { $::_mtc2(x,"vertex"); $::_project(3); }', *custom, '-O2')
assert code[:4] == (0x48842000, 0, 0, 0x4a000003)

assert compile_unit('global void f(in u32 x) { $::_mtc2(x,"vxy0"); }', ps1, '-O2')[0] == 0x48840000
error = compile_unit('global void f(in u32 x) { $::_mtc2(x,"vertx"); }', *custom, reject=True)
assert "operand type 'cp2'" in error and "did you mean 'vertex'?" in error, error
error = compile_unit('global void f(in u32 x) { $::_ctc2(x,"vertex"); }', *custom, reject=True)
assert "operand type 'cp2c'" in error and "did you mean" not in error, error
