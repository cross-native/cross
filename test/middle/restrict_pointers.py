# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""The loads of restrict_pointers.x: one where a restrict parameter keeps the store apart, more where it does not."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix('.x')
target, load = {'x86_64': (['x86_64-linux-gnu'], r'\t(?!lea)\w+\t-?\d*\(%r(?!sp).*, %e'),
                'mips': (['mips-elf', '-mprofile=vr4300-o32'], r'\tlw\t\$\w+,-?\d+\(\$(?!sp)')}[arch]
text = subprocess.check_output([cc, '-target', *target, '-O2', '-fcheck-machine-writes', '-S', source, '-o', '-'], text=True)
for name in re.findall(r'global i32 (\w+_(?:apart|meet))\(', source.read_text()):
    body = re.search(rf'^{name}:\n(.*?)^\.(size|end) {name}\b', text, re.M | re.S)[1]
    loads = len(re.findall(load, body))
    # A delay slot takes the load of one arm of the choice, which leaves two.
    once = 2 if arch == 'mips' and name == 'choice_apart' else 1
    assert loads == once if name.endswith('apart') else loads > 1, (name, loads, body)
if arch == 'x86_64':
    body = re.search(r'^gain:\n(.*?)^\.size gain\b', text, re.M | re.S)[1]
    loop = body[body.rindex('.p2align'):] if '.p2align' in body else body
    assert len(set(re.findall(r'\((%\w+)\)', loop))) == 1, body
else:
    # No branch leads to the empty arm of the choice, which leaves the code.
    body = re.search(r'^choice_apart:\n(.*?)^\.end', text, re.M | re.S)[1]
    assert '\tb\t' not in body, body
