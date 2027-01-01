# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the MIPS pair model with the vector pipe and a single-issue variant."""
from pathlib import Path

from units import cc, run

flags = ['-mprofile=n64-rsp', '-O2', '-fcheck-machine-writes']
model = run(cc, *flags, '--print-model-entry=cpu:rsp')
for setting in ('pipe.cop2=2', 'pipe.memory=1', 'pipe.move2=1', 'pair.lockstep=1',
                'pair.branch-last=1', 'store.load-distance=2', 'store.cop-moves=1',
                'taken.delay=1', 'taken.pair-align=3'):
    assert f'"{setting}"' in model
costs = run(cc, *flags, '--print-costs')
for n, words in [(3, 'lb lhu lw mfc2 cfc2 mfc0'), (4, 'lsv lqv vmulf vmacf mtc2')]:
    for word in words.split():
        assert f'\n{word}  latency: {n}  issue: 1' in costs
option = '--model=timing.xm'
for bad in ('pair.lockstep=2', 'store.load-distance=32', 'taken.pair-align=7'):
    Path('timing.xm').write_text(model.replace('pair.lockstep=1', bad))
    assert 'invalid or duplicate schedule setting' in run(
        cc, *flags, option, '--print-costs', reject=True)
Path('timing.xm').write_text(model.replace('pipe.cop2=2', 'pipe.cop2=1'))


def body(source, *args):
    asm = run(cc, *flags, *args, '-S', source, '-o', '-')
    return [line.strip() for line in asm.splitlines()
            if line.startswith('\t') and not line.startswith('\t.')]


matrix = Path(__file__).with_name('rsp_matrix.x')
words = body(matrix, '-fno-schedule-insns')
assert words == body(matrix, '-fno-schedule-insns', '-g')
assert words != body(matrix, '-fno-schedule-insns', option)
assert [w.split()[0] for w in words if w.startswith('vm')] == ['vmulf', *['vmacf'] * 3] * 4
