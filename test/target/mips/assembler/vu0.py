# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""VU0 macro mode. Exercise every mask and compare the fields with GNU as."""
import shutil

from units import assemble, compile_unit, run, words

profile = '-mprofile=ps2-ee'
program = []
builtins = []


def add(text, *args):
    program.append(text)
    name = text.split()[0].split('.')[0]
    if name.startswith(('vilwr', 'viswr', 'qm', 'cfc', 'ctc')):
        name = text.split()[0].replace('.', '_')
    builtins.append(f'$::_{name}({", ".join(map(str, args))});')


for mask in range(1, 16):
    suffix = '.' + ''.join(c for n, c in enumerate('xyzw') if (8 >> n) & mask)
    for op in ('add', 'sub', 'mul', 'madd', 'msub', 'max', 'mini'):
        simple = op in ('max', 'mini')
        for acc in ([''] if simple else ['', 'a']):
            for component in ['', *'xyzwi', *('' if simple else 'q')]:
                name = 'v' + op + acc + component
                dest = '$ACC' if acc else '$vf31'
                right = {'q': '$Q', 'i': '$I'}.get(component, '$vf3')
                add(f'{name}{suffix} {dest},$vf17,{right}', mask,
                    *([] if acc else [31]), 17, *([3] if right == '$vf3' else []))
    for op in ['vabs', 'vmr32', 'vmove', *[f'v{kind}{n}' for kind in ('ftoi', 'itof')
                                         for n in (0, 4, 12, 15)]]:
        add(f'{op}{suffix} $vf14,$vf0', mask, 14, 0)
    for op in ['vrget', 'vrnext']:
        add(f'{op}{suffix} $vf6,$R', mask, 6)
    for op in ['vlq', 'vsq']:
        add(f'{op}i{suffix} $vf11,($vi9++)', mask, 11, 9)
        add(f'{op}d{suffix} $vf11,(--$vi9)', mask, 11, 9)
    add(f'vmfir{suffix} $vf7,$vi13', mask, 7, 13)
for i, a in enumerate('xyzw'):
    for j, b in enumerate('xyzw'):
        for op in ['vdiv', 'vrsqrt']:
            add(f'{op} $Q,$vf23{a},$vf4{b}', 23, i, 4, j)
    add(f'vsqrt $Q,$vf23{a}', 23, i)
    add(f'vmtir $vi8,$vf12{a}', 8, 12, i)
    for op in ('vrinit', 'vrxor'):
        add(f'{op} $R,$vf29{a}', 29, i)
    for op in ('vilwr', 'viswr'):
        add(f'{op}.{a} $vi15,($vi1)', 15, 1)
for op in ('viadd', 'visub', 'viand', 'vior'):
    add(f'{op} $vi2,$vi0,$vi11', 2, 0, 11)
add('viaddi $vi3,$vi14,-16', 3, 14, -16)
add('vopmula.xyz $ACC,$vf2,$vf1', 2, 1)
add('vopmsub.xyz $vf9,$vf1,$vf2', 9, 1, 2)
add('vclipw.xyz $vf31,$vf6', 31, 6)
add('vwaitq')
add('vnop')
add('vcallms 120', 15)
add('vcallmsr $vi27', 27)
for suffix in ('', '.ni', '.i'):
    add(f'qmfc2{suffix} $8,$vf14', 'v', 14)
    add(f'qmtc2{suffix} $8,$vf9', 'v', 9)
    add(f'cfc2{suffix} $9,$vi16', 'x', 16)
    add(f'ctc2{suffix} $9,$vi21', 'x', 21)
add('lqc2 $vf19,-32($6)', 19, '*p')
add('sqc2 $vf18,48($7)', 18, '*p')
for op in ['bc2f', 'bc2t', 'bc2fl', 'bc2tl']:
    program.extend([f'{op} 1f', 'nop', '1:'])
actual = assemble('\n'.join(program), profile)
assert len(actual) == len(builtins) + 8
if gnu := shutil.which('mips64-elf-as'):
    run(gnu, '-march=r5900', '-EL', '-32', 'unit.s', '-o', 'gas.o')
    oracle = words('gas.o')
    for op, a, b in zip((s for s in program if s != '1:'), actual, oracle):
        assert a == b, (op, hex(a), hex(b))

assert assemble('vadd $vf1,$vf2,$vf3', profile) == (0x4be31068,)
assert assemble('vadd.xz $vf1xz,$vf2xz,$vf3xz', profile) == (0x4b431068,)
for bad in ['vadd.xx $vf1,$vf1,$vf2', 'vadd.y $vf1,$vf2,$vf32', 'vmulq $vf3,$vf1,$I',
            'vsqrt $Q,$vf1', 'vrsqrt $Q,$vf3w,$vf9yz', 'viadd $vi1,$vi16,$vi0',
            'vopmula.w $ACC,$vf1,$vf9', 'vcallms 9', 'dmfc2 $2,$3']:
    assemble(bad, profile, reject=True)
assemble('vadd $vf1,$vf2,$vf3', '-mprofile=vr4300-o32', reject=True)

source = """
typedef u32 V [[vector_size(16)]];
global void raw(in V *p) {
    V v;
    i32 x;
""" + '\n'.join(builtins) + '\n}\n'
code = compile_unit(source, profile, '-O2')
# Arithmetic before the transfers has only immediate operands.
assert any(w == 0x4be38fc0 for w in code)
compile_unit('global void f() { $::_vadd(16,1,2,3); }', profile, reject=True)
compile_unit('global void f() { $::_vadd(15,1,2,3); }', '-mprofile=vr4300-o32', reject=True)
for i, op in enumerate(['bc2f', 'bc2t', 'bc2fl', 'bc2tl']):
    code = compile_unit(f"""
[[naked, clobber("vu-vf")]]
global void ready() {{
    register void *link "ra";
    $::_{op}(done);
    $::_vmove(15, 12, 1);
done:
    $::_jr(link);
}}
""", profile)
    assert any(w >> 16 == 0x4900 + i for w in code), op
