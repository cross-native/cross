# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Allegrex encoding, register views and built-ins."""
from pathlib import Path
import re
import shutil
import struct

from units import assemble, compile_unit, run, words

profile = '-mprofile=psp-allegrex'
flags = (profile, '-mvfpu')
packed = (*flags, '-ffast-math')
fixture = Path(__file__).with_suffix('.s').read_text()
cases = re.findall(r'^([a-z].*?) +# ([0-9a-f]{8})$', fixture, re.M)
expected = tuple(int(hexword, 16) for _, hexword in cases)
actual = assemble(fixture, *flags)
assert len(actual) == len(cases)
for (instruction, _), want, got in zip(cases, expected, actual):
    assert want == got, (instruction, hex(want), hex(got))

# PSPDEV gas 2.37 lacks vc2i.s and puts the seed of vrnds.s in VS.
# Armips and the PSP interpreter use VD for the seed.
other = ('vrnds.s', 'vc2i.s')
if gnu := shutil.which('psp-as'):
    reference = re.sub(r'^(vcst\.\w \w+),9', r'\1,VFPU_PI', fixture, flags=re.M)
    reference = reference.replace('vuc2i.s ', 'vuc2ifs.s ')
    for op in other:
        reference = re.sub('^' + re.escape(op) + ' .*', 'nop', reference, flags=re.M)
    Path('psp.s').write_text(reference)
    run(gnu, '-march=allegrex', '-EL', '-32', 'psp.s', '-o', 'psp.o')
    ref = words('psp.o')
    for i, (instruction, _) in enumerate(cases):
        if not instruction.startswith(other):
            assert actual[i] == ref[i], (instruction, hex(actual[i]), hex(ref[i]))
if armips := shutil.which('armips'):
    rest = [(insn, actual[i]) for i, (insn, _) in enumerate(cases) if insn.startswith(other)]
    Path('rest.psp').write_text('.psp\n.create "rest.bin",0\n' +
                                ''.join(insn + '\n' for insn, _ in rest) + '.close\n')
    run(armips, 'rest.psp')
    assert Path('rest.bin').read_bytes() == b''.join(struct.pack('<I', w) for _, w in rest)

# Exercise all the non-branch forms in one managed function.
calls = []
for instruction, _ in cases:
    op, _, operands = instruction.partition(' ')
    if op == 'nop' or op.startswith('bv'):
        continue
    args = []
    for operand in re.findall(r'\[.*?\]|[^,]+', operands):
        if operand == '$5':
            args.append('r')
        elif '(' in operand:
            args.append('*a' if op.endswith('.s') else '*b')
        else:
            args.append('1')
    calls.append('    $::_' + op.replace('.', '_') + '(' + ', '.join(args) + ');')
source = """
typedef f32 quad [[ext_vector_type(4)]];
global u32 f(in u32 *a, in quad *b) {
    u32 r;
""" + '\n'.join(calls) + """
    return r;
}
"""
assert len(calls) >= 267
assert len(compile_unit(source, *flags, '-O2')) >= len(calls)
for branch, encoding in zip(('bvf', 'bvt', 'bvfl', 'bvtl'), expected[6:14:2]):
    code = compile_unit("""
[[naked, clobber("vfpu","vcc")]]
global void f() {
    register void *link "ra";
    $::_vcmp_q(2,0,4);
    $::_""" + branch + """(2, done);
    $::_vadd_q(1,0,4);
done:
    $::_jr(link);
}
""", *flags)
    assert any(x >> 16 == encoding >> 16 for x in code), branch

code = compile_unit("""
global u32 flags() {
    $::_vcmp_q(2,0,4);
    u32 result;
    $::_mfvc(result,3);
    return result;
}
""", *flags, '-O2')
assert code[code.index(0x6c048082) + 1] == 0xffff0000
for reg in (0, 3, 7):
    code = compile_unit(f"""
global u32 read_control() {{
    $::_vcmp_q(2,0,4);
    $::_vmfvc(8,{reg});
    u32 result;
    $::_mfvc(result,{reg});
    return result;
}}
""", *flags, '-O2')
    assert code.count(0xffff0000) == (2 if reg == 3 else 0), (reg, code)
assert assemble('mfvc $5,CC', *flags) == (expected[1],)
assert assemble('vcmp.s EZ,S000', *flags) == (0x6c000008,)
assert assemble('vrot.q C000,S000,[s,s,c,s]', *flags) == (0xf3aa8080,)
assert assemble('vadd.q C000,C010,C020', profile, reject=True)
assert compile_unit('global void f() { $::_vnop(); }', profile, reject=True)
for bad in ('vadd.q C001,C010,C020', 'vadd.p C001,C010,C020', 'vone.t R320',
            'vhtfm4.q R001,M200,R412', 'vhtfm2.p C012,M200,S413',
            'vone.s S800', 'vone.q S000', 'vmidt.q M010', 'lv.q C000,4($4)',
            'sv.s S000,2($4)', 'vcmp.s BAD,S000', 'vpfxs [q,y,z,w]',
            'vrot.q C000,S000,[s,c,s,0]', 'vrot.q C000,S000,[s,-s,c,s]'):
    assert assemble(bad, *flags, reject=True), bad

vectors = """
typedef f32 pair [[ext_vector_type(2)]];
typedef f32 triple [[ext_vector_type(3)]];
typedef f32 quad [[ext_vector_type(4)]];
global void plus(in quad *a, in quad *b, in quad *c) { *c = *a + *b; }
global void scale(in triple *a, in f32 b, in triple *c) { *c = *a * b; }
global void diff(in pair *a, in pair *b, in pair *c) { *c = *a - *b; }
global void larger(in quad *a, in quad *b, in quad *c) { *c = *a > *b ? *a : *b; }
global f32 dot(in quad *a, in quad *b) {
    quad p = *a * *b;
    return p[0] + p[1] + p[2] + p[3];
}
"""
for opt in ('-O0', '-O2', '-Os'):
    code = compile_unit(vectors, *packed, opt)
    assert any(x >> 26 == 54 for x in code)  # lv.q
    assert any(x >> 26 == 62 for x in code)  # sv.q
    assert 0x60018082 in code  # vadd.q
    assert 0x60c00081 in code  # vsub.p with disjoint low and high pairs
    assert 0x65608001 in code  # vscl.t, scalar in the unused fourth row
    assert 0x6c018087 in code and 0xd2a68082 in code
    if opt != '-O0':
        assert 0x64818082 in code  # vdot.q
    assert compile_unit(vectors, *packed, opt, '-g') == code
    for scalar in ((profile, '-ffast-math'), flags):
        assert 0x60018082 not in compile_unit(vectors, *scalar, opt)

across = compile_unit("""
typedef f32 quad [[ext_vector_type(4)]];
global void touch(in quad *arg);
global void across(in quad *a, in quad *b) {
    quad keep = *a + *b;
    touch(a);
    *b = keep * *a;
}
""", *packed, '-O2')
call = next(i for i, x in enumerate(across) if x >> 26 == 3)
assert sum(x >> 21 == 0x243 for x in across[:call]) == 4
assert sum(x >> 21 == 0x247 for x in across[call + 2:]) == 4
raw = compile_unit("""
typedef f32 quad [[ext_vector_type(4)]];
global void raw(in quad *a) {
    $::_vone_q(2);
    *a = *a + *a;
    $::_sv_q(2, a[1]);
}
""", *packed, '-O2')
assert 0xd0078082 in raw and not any(x >> 23 == 0xc0 for x in raw)

# An ABI can list a register bank disabled for this translation.
forward = """
[[noinline]] static u32 product(in u32 a, in u32 b) { return a * b; }
[[naked, clobber()]]
global u32 forward(in u32 a, in u32 b) {
    [[musttail]] return product(a,b);
}
"""
for options, first in (((profile,), 'at'), (flags, 'vfpu0')):
    warning = compile_unit(forward, *options, '-Werror=naked-tail-clobbers', reject=True)
    assert f"may change '{first}'" in warning, warning
