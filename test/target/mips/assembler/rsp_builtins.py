# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check each RSP built-in through allocation, scheduling and assembly."""
from pathlib import Path
import re

from units import cc, run

types = 'typedef i16 V [[ext_vector_type(8)]];\n'
forms = {
    'vmulf vmulu vmulq vmudl vmudm vmudn vmudh vmacf vmacu vmadl vmadm vmadn vmadh '
    'vadd vsub vabs vaddc vsubc vlt veq vne vge vcl vch vcr vmrg vand vnand vor vnor vxor vnxor': 'r,a,b,15',
    'vrndp vrndn': 'r,1,b,9', 'vmacq': 'r', 'vsar': 'r,10',
    'vrcp vrcpl vrcph vmov vrsq vrsql vrsqh': 'r,5,a,13',
    'mfc0 mtc0': 'word,4', 'mfc2 mtc2': 'word,r,5', 'cfc2 ctc2': 'word,1',
    'lbv lsv llv ldv lqv lrv lpv luv lhv lfv sbv ssv slv sdv sqv srv spv suv shv sfv swv': 'r,2,p[1]',
    'ltv stv': 'p[0],4,p[8]', 'vnop vnull': '',
}
source = types
for names, fields in forms.items():
    for name in names.split():
        source += f'''global void try_{name}(in V *p, in V a, in V b, in u32 word) {{
    V r = a;
    $::_{name}({fields});
    p[9] = r;
    *(u32 *)p = word;
}}
'''

flags = ['-mprofile=n64-rsp', '-O2', '-fcheck-machine-writes']
Path('unit.x').write_text(source)
run(cc, *flags, '-S', 'unit.x', '-o', 'unit.s')
run(cc, *flags, '-c', 'unit.x', '-o', 'unit.o')
asm = Path('unit.s').read_text()
for names in forms:
    for op in names.split():
        assert re.search(r'\t' + op + r'(?:\t|\n)', asm), op
assert 'ltv\t$v24,4,128(' in asm and 'stv\t$v24,4,128(' in asm
for operand in ('-1', '16', 'word'):
    Path('unit.x').write_text(types + '''
global V bad(in V a, in V b, in u32 word) {
    V c;
    $::_vmulf(c,a,b,''' + operand + ''');
    return c;
}
''')
    run(cc, *flags, '-S', 'unit.x', '-o', 'unit.s', reject=True)
Path('unit.x').write_text('''
typedef i32 W [[ext_vector_type(4)]];
global W bad(in W a, in W b) { W c; $::_vadd(c,a,b,0); return c; }
''')
run(cc, *flags, '-S', 'unit.x', '-o', 'unit.s', reject=True)
