# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check memory costs and the load delay of an R3000 with uncached RAM."""
from pathlib import Path
import subprocess
import sys


def run(*args):
    return subprocess.check_output([sys.argv[1], *args], text=True)


for cpu, issue in [('ps1', 5), ('r3000', 1)]:
    costs = run('-mprofile=ps1', '-mtune=' + cpu, '--print-costs')
    for name in ['lb', 'lbu', 'lh', 'lhu', 'lw', 'lwl', 'lwr']:
        assert f'{name}  latency: 2  issue: {issue}  available: yes' in costs, (cpu, name)
    assert 'sw  latency: 1  issue: 1  available: yes' in costs

model = run('-mprofile=ps1', '--print-model-entry=cpu:ps1')
assert 'cache "l1i"' in model and 'size = 4096;' in model and 'line = 16;' in model
assert 'memory "scratchpad"' in model and 'size = 1024;' in model and 'holds = ["data"];' in model
assert f"address = {0x1f800000};" in model

source = Path('depend.x')
source.write_text('global u32 depend(const u32 *p) { return *p + 7; }\n')
assembly = run('-mprofile=ps1', '-O2', '-S', source, '-o', '-')
code = assembly.split('\ndepend:\n')[1].split('.end depend')[0]
ops = [line.split()[0] for line in code.splitlines() if line.startswith('\t') and not line.startswith('\t.')]
assert ops == ['lw', 'jr', 'addiu'], ops
