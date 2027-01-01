# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""EE quadword encodings. Exercise distinct, equal and zero registers."""
from pathlib import Path
import shutil

from units import assemble, cc, compile_unit, run, words

profile = '-mprofile=ps2-ee'
groups = {
    8: """paddw psubw pcgtw pmaxw paddh psubh pcgth pmaxh
          paddb psubb pcgtb - - - - -
          paddsw psubsw pextlw ppacw paddsh psubsh pextlh ppach
          paddsb psubsb pextlb ppacb - - pext5 ppac5""",
    40: """- pabsw pceqw pminw padsbh pabsh pceqh pminh
           - - pceqb - - - - -
           padduw psubuw pextuw - padduh psubuh pextuh -
           paddub psubub pextub qfsrv""",
    9: """pmaddw - psllvw psrlvw pmsubw - - -
          pmfhi pmflo pinth - pmultw pdivw pcpyld -
          pmaddh phmadh pand pxor pmsubh phmsbh - -
          - - pexeh prevh pmulth pdivbw pexew prot3w""",
    41: """pmadduw - - psravw - - - -
           pmthi pmtlo pinteh - pmultuw pdivuw pcpyud -
           - - por pnor - - - -
           - - pexch pcpyh - - pexcw -""",
}


def cases(d, s, t, count):
    rd, rs, rt = d << 11, s << 21, t << 16
    for function, names in groups.items():
        for n, op in enumerate(names.split()):
            if op == '-':
                continue
            code = 0x70000000 | (n << 6) | function
            if op.startswith('pmf'):
                yield f'{op} ${d}', code | rd
            elif op.startswith('pmt'):
                yield f'{op} ${s}', code | rs
            elif op.startswith('pdiv'):
                yield f'{op} ${s},${t}', code | rs | rt
            elif op.startswith(('pabs', 'pexch', 'pexcw', 'pexeh', 'pexew', 'prev',
                                'prot', 'pcpyh', 'pext5', 'ppac5')):
                yield f'{op} ${d},${t}', code | rd | rt
            elif op.endswith('vw'):
                yield f'{op} ${d},${t},${s}', code | rd | rs | rt
            else:
                yield f'{op} ${d},${s},${t}', code | rd | rs | rt
    for n, suffix in enumerate(('lw', 'uw', 'slw', 'lh', 'sh')):
        yield f'pmfhl.{suffix} ${d}', 0x70000030 | (n << 6) | rd
    yield f'pmthl.lw ${s}', 0x70000031 | rs
    for op, code in [('psllh', 52), ('psrlh', 54), ('psrah', 55),
                     ('psllw', 60), ('psrlw', 62), ('psraw', 63)]:
        shift = count % (16 if op.endswith('h') else 32)
        yield f'{op} ${d},${t},{shift}', 0x70000000 | code | rd | rt | (shift << 6)
    yield f'plzcw ${d},${s}', 0x70000004 | rd | rs
    yield f'mfsa ${d}', 40 | rd
    yield f'mtsa ${s}', 41 | rs
    for op, code in [('mtsab', 0x04180000), ('mtsah', 0x04190000)]:
        yield f'{op} ${s},{count}', code | rs | count
    for op, code in [('lq', 0x78000000), ('sq', 0x7c000000)]:
        offset = (count - 8) * 16
        yield f'{op} ${t},{offset}(${s})', code | rs | rt | (offset & 65535)


program = []
for args in [(2, 5, 7, 3), (31, 17, 0, 31), (0, 0, 30, 0), (9, 9, 9, 12)]:
    program.extend(cases(*args))
source = '\n'.join(op for op, _ in program)
expected = tuple(w for _, w in program)
assert len(expected) == 4 * 97
assert assemble(source, profile) == expected
if gnu := shutil.which('mips64-elf-as'):
    run(gnu, '-march=r5900', '-EL', '-32', 'unit.s', '-o', 'gas.o')
    assert words('gas.o')[:len(program)] == expected
for invalid in ['psraw $1,$2,32', 'paddb $2,$3', 'mtsah $3,65536']:
    assemble(invalid, profile, reject=True)
assemble('paddw $2,$3,$4', '-mprofile=vr4300-o32', reject=True)
code = """
global u64 counts(in u64 a) {
    u64 result;
    $::_plzcw(result, a);
    return result;
}
"""
assert any(w & 0xfc1f07ff == 0x70000004 for w in compile_unit(code, profile, '-O2'))
compile_unit(code, '-mprofile=vr4300-o32', reject=True)

# A normal vector lvalue can stand in any of the 128-bit positions.
source = 'typedef i16 V [[vector_size(16)]];\n'
for instruction, _ in cases(2, 5, 7, 3):
    mnemonic, operands = instruction.split()
    name = mnemonic.replace('.', '_')
    arguments = operands.replace('$2', 'd').replace('$5', '*a').replace('$7', '*b')
    if mnemonic in ('mfsa', 'mtsa', 'plzcw', 'mtsab', 'mtsah'):
        continue
    if mnemonic in ('lq', 'sq'):
        arguments = 'd,*a' if mnemonic == 'lq' else '*a,*b'
    store = '*dst = d;' if arguments.startswith('d') else ''
    source += f"""
global void test_{name}(in V *a, in V *b, in V *dst) {{
    V d;
    $::_{name}({arguments});
    {store}
}}
"""
compile_unit(source, profile, '-O2')

irq = """
global void callee();
[[interrupt("irq")]] global void tick() { callee(); }
"""
Path('irq.x').write_text(irq)
run(cc, profile, '-O2', '-S', '-fcheck-machine-writes', 'irq.x', '-o', 'irq.s')
code = Path('irq.s').read_text()
for op in ('sq', 'lq', 'mfhi1', 'mthi1', 'mflo1', 'mtlo1', 'mfsa', 'mtsa', 'eret'):
    assert op in code, op
