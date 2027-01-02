# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check straight-line issue listings through BREAK against RSP clock traces."""
from collections import Counter
import os
from pathlib import Path
import random
import re
import sys

from units import assembler, cc, run

ld, layout = sys.argv[3:5]
runner = os.getenv('CROSS_RSP_RUNNER')
flags = ['-mprofile=n64-rsp', '-O2', '-Wframe-larger-than=0', '-Werror', '-fcheck-machine-writes']
Path('input').write_bytes(random.Random(649).randbytes(4096))


def check(source, reference, *options):
    run(cc, *flags, *options, '-S', '-fasm-clocks', source, '-o', 'unit.s')
    text = Path('unit.s').read_text()
    now = count = 0
    paired = False
    waits = Counter()
    for line in text.splitlines():
        if not line.startswith('\t') or line.startswith(('\t.', '\t#')):
            continue
        note = re.search(r'# clock (\d+)(.*)', line)
        assert note, line
        assert paired == ('pair 2' in note[2]), line
        for duration, reason in re.findall(r'wait (\d+) (\w+)', note[2]):
            waits[reason] += int(duration)
            now += int(duration)
        if not paired:
            now += 1
        assert int(note[1]) == now, line
        count += 1
        paired = 'pair 1' in note[2]
        if line.split()[0] == 'break':
            break
    assert not paired and f'# block 1 total {now} clocks' in text
    measured = (count, now, waits['scalar'], waits['vector'], waits['memory'])
    if reference:
        assert measured == reference, (source, measured)
    run(assembler, flags[0], 'unit.s', '-o', 'unit.o')
    run(ld, '-T', layout, '-o', 'imem=imem', '-o', 'dmem=dmem', 'unit.o')
    if runner:
        summary = run(runner, 'imem', 'input', 'output')
        match = re.search(r'(\d+) instructions (\d+) clocks \(scalar (\d+) vector (\d+) memory (\d+) branch 0\)',
                          summary)
        # Runners that only produce DMEM need not report timing.
        if ' clocks ' in summary:
            assert match, summary
            assert measured == tuple(map(int, match.groups())), (source, measured, summary)


for kernel in ('resample', 'matrix'):
    check(Path(__file__).with_name(f'rsp_{kernel}.x'), None)

# Executed words, issue clocks, scalar, vector and memory waits in the
# reference traces. The break is included and the dead return is not.
for name, reference, body in [
    ('broadcast', None, 'i16 n=(i16)p[1]; a=(V)n; b=v[1]; b[3]=n; q[0]=a; q[1]=b; d[1]=b[5]+7;'),
    ('product', None, 'd[0]=p[0]*p[1];'),
    ('constant', None, 'q[0]=(V)0; q[1]=(V)123; q[2]=v[0]*v[1]+v[0][3];'),
    ('gather', None, 'i16 *s=(i16 *)256; a=(V){s[0],s[1],s[2],s[3],s[6],s[7],s[9],s[15]}; q[0]=a;'),
    ('load', (7, 8, 1, 0, 0), 'd[0] = p[0]+p[1];'),
    ('move', (10, 14, 2, 2, 0), 'a = v[0]; $::_mtc2(p[0],a,4); $::_mfc2(x,a,4); d[1] = x+1;'),
    ('partial', (6, 8, 0, 2, 0), '$::_lsv(a,0,v[0]); $::_lsv(a,2,v[1]); $::_ssv(a,2,q[0]);'),
    ('carry', (8, 13, 0, 6, 0), 'a = v[0]; b = v[1]; $::_vaddc(c,a,b,0); $::_vadd(c,a,b,0); q[1] = c;'),
    ('compare', (11, 14, 2, 2, 0),
     'a = v[0]; b = v[1]; $::_vlt(c,a,b,0); $::_cfc2(x,1); d[0] = x&255; q[0] = c;'),
    ('accumulator', (9, 14, 0, 6, 0),
     'a = v[0]; b = v[1]; $::_vmudh(c,a,b,0); $::_vmadh(c,b,a,0); $::_vsar(a,9); q[0] = a;'),
    ('divider', (8, 13, 0, 6, 0),
     'a = v[0]; $::_vrcph(c,0,a,8); $::_vrcpl(c,1,a,9); $::_vrcph(c,2,a,10); q[1] = c;'),
    ('bus', (4, 6, 0, 0, 2), '$::_ctc2(0,0); $::_ctc2(0,1); $::_ctc2(0,2);'),
    ('control', (5, 7, 2, 0, 0), '$::_mfc0(x,4); d[0] = x+7;'),
    ('transpose', (29, 34, 0, 5, 0), '$::_ltv(v[0],4,v[8]); $::_stv(v[0],4,q[8]);'),
    ('unaligned', (7, 9, 0, 2, 0), 'typedef V U [[aligned(1)]]; *(U *)2053 = *(U *)259;'),
]:
    source = Path(name + '.x')
    source.write_text('''
typedef i16 V [[ext_vector_type(8)]];
global void run() {
    V *v = (V *)256, *q = (V *)2048, a, b, c;
    u32 *p = (u32 *)16, *d = (u32 *)1024, x;
    ''' + body + '''
    $::_break();
}
''')
    check(source, reference)
    if reference is None:
        for flag in ('-fno-schedule-insns', '-fno-schedule-insns2'):
            check(source, None, flag)


# With both schedulers disabled the fourth load stands just before VMOV.
# The pair decoder takes the lane for a register from v8 on. Where that is
# the load's, it skips the pair, but the actual input is as ready as ever.
selector = Path('selector.x')
unscheduled = ('-fno-schedule-insns', '-fno-schedule-insns2')
met = 0
for lane in range(8):
    selector.write_text('''
typedef i16 V [[ext_vector_type(8)]];
global void run() {
    V *v = (V *)256, *q = (V *)2048;
    V x = v[0], y = v[1], z = v[2], w = v[3];
    $::_vmov(x,LANE,y,8);
    q[0] = x;
    q[1] = z;
    q[2] = w;
    $::_break();
}
'''.replace('LANE', str(lane)))
    listing = run(cc, *flags, *unscheduled, '-S', selector, '-o', '-')
    loaded = int(re.findall(r'\tlqv\t\$v(\d+)', listing[:listing.index('\tvmov\t')])[-1])
    met += loaded == lane + 8
    check(selector, (11, 15, 0, 4 if loaded == lane + 8 else 5, 0), *unscheduled)
assert met == 1
