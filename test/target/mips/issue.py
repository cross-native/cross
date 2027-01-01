# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the logical pipes and pair costs of the MIPS tuning CPU."""
from pathlib import Path
import subprocess
import sys


def run(*args, reject=False):
    p = subprocess.run([sys.argv[1], '-target', 'mipsel-unknown-elf', *args],
                       capture_output=True, text=True)
    assert (p.returncode > 0 if reject else p.returncode == 0), (args, p.stderr)
    return p.stderr if reject else p.stdout


def entry(cpu, *args):
    return run(*args, '--print-model-entry=cpu:' + cpu)


model = Path('issue.xm')
option = '--model=' + str(model)
resolved = entry('r5900')
assert 'issue_width = 2;' in resolved
for cpu in ('5900', 'r5900'):
    desc = entry(cpu)
    for setting in ('pipe.alu=3', 'pipe.memory=2', 'pipe.mac0=1', 'pipe.mac1=2',
                    'pair.branch.eret=0', 'pair.wide.lzc=2', 'pair.cop2.move2=2'):
        assert f'"{setting}"' in desc, desc
model.write_text(resolved)
assert entry('r5900', option) == resolved
for bad in ('pipe.memory=0', 'pipe.alu=2', 'pair.wide.alu=3'):
    model.write_text(resolved.replace('pipe.memory=2', bad))
    assert 'invalid or duplicate schedule setting' in run(option, '--print-costs', reject=True)
model.write_text('cpu "plain" { architecture = "mips"; inherits = "r5900"; schedule = []; }')
assert 'schedule = [];' in entry('plain', option)
