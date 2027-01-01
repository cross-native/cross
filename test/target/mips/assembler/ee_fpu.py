# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Emotion Engine arithmetic and its opt-in single-precision ABI."""
from pathlib import Path
import shutil

from units import assemble, compile_unit, run, words

profile = '-mprofile=ps2-ee'
flags = (profile, '-mnon-ieee-float')
forms = []
for op, fn in [('add', 0), ('sub', 1), ('mul', 2), ('div', 3), ('rsqrt', 22),
               ('madd', 28), ('msub', 29), ('max', 40), ('min', 41)]:
    forms.append((op + '.s $f4,$f6,$f8', 0x46083100 | fn))
for op, fn in [('adda', 24), ('suba', 25), ('mula', 26), ('madda', 30), ('msuba', 31),
               ('c.f', 48), ('c.eq', 50), ('c.lt', 52), ('c.le', 54)]:
    forms.append((op + '.s $f6,$f8', 0x46083000 | fn))
forms.extend([('abs.s $f4,$f8', 0x46004105), ('mov.s $f4,$f8', 0x46004106),
              ('neg.s $f4,$f8', 0x46004107), ('trunc.w.s $f4,$f8', 0x46004124),
              ('cvt.s.w $f4,$f8', 0x46804120)])
source = '\n'.join(op for op, _ in forms)
expected = tuple(w for _, w in forms)
assert assemble(source, *flags) == expected
if gnu := shutil.which('mips64-elf-as'):
    Path('ee.s').write_text('.set noreorder\n.text\n' + source + '\n')
    run(gnu, '-march=r5900', '-EL', '-32', 'ee.s', '-o', 'ee.o')
    assert words('ee.o')[:len(forms)] == expected

# The EE manual calls the truncating conversion CVT.W.S. SQRT.S
# reads ft, although some assemblers use the ordinary MIPS fs field.
assert assemble('cvt.w.s $f4,$f8\nsqrt.s $f4,$f8', *flags) == (0x46004124, 0x46080104)
for bad in ('add.d $f4,$f6,$f8', 'c.un.s $f6,$f8', 'round.w.s $f4,$f8'):
    assemble(bad, *flags, reject=True)
asm = 'mula.s $f6,$f8'
assemble(asm, '-mprofile=vr4300-o32', reject=True)

code = """
global f32 calc(in f32 a, in f32 b) {
    f32 result;
    $::_mula_s(a,b);
    $::_madda_s(a,a);
    $::_msub_s(result,b,b);
    return result + a - b;
}
"""
compile_unit(code, profile, reject=True)
compile_unit(code, profile, '-mhard-float', reject=True)
compile_unit(code, '-mprofile=psp-allegrex', '-mnon-ieee-float', reject=True)
for opt in ('-O0', '-O2', '-Os'):
    program = compile_unit(code, *flags, opt)
    funcs = [x & 63 for x in program if x >> 21 == 0x230]
    assert funcs[:3] == [26, 30, 29] and 0 in funcs and 1 in funcs, funcs
    expr = 'global f32 calc(in f32 a, in f32 b) { return a * b; }'
    assert 0x46000002 in [x & 0xffe0003f for x in compile_unit(expr, *flags, opt)]
    assert all(x >> 26 != 17 for x in compile_unit(expr, profile, opt))

# The added EE variant must not mask the ordinary ISA requirement.
reason = compile_unit('global f32 root(in f32 a) { return $::sqrt(a); }',
                      '-target', 'mipsel-unknown-elf', '-march=mips1', reject=True)
assert "requires feature 'mips2'" in reason, reason
