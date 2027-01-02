# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""The traps in each function of object_bounds.x: none where an access is proved or its object unknown."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix('.x')
target, trap = {'x86_64': (['x86_64-linux-gnu'], 'ud2'), 'aarch64': (['aarch64-linux-gnu'], 'brk|udf'),
                'arm': (['armv7-linux-gnueabihf'], r'\.inst 0xe7f000f0'), 'powerpc': (['powerpc-linux-gnu'], 'trap'),
                'riscv': (['riscv64-linux-gnu'], 'ebreak|unimp'),
                'mips': (['mips-elf', '-mprofile=vr4300-o32'], 'break')}[arch]


def traps(*options):
    """The number of traps in each function."""
    text = subprocess.check_output([cc, '-target', *target, '-O2', '-fcheck-machine-writes', *options,
                                    '-S', source, '-o', '-'], text=True)
    return {name: len(re.findall(rf'^\t(?:{trap})\b', body, re.M))
            for name, body in re.findall(r'^(\w+):[^\n]*\n(.*?)^\s*\.size \1\b', text, re.M | re.S)}


found = traps('-fobject-bounds-trap')
for name, count in found.items():
    if name.endswith(('_proved', '_unknown')):
        assert count == 0, (name, count)
    elif name.endswith(('_checked', '_refused')):
        assert count == 1, (name, count)
assert found['release_bit'] == 1 and found['clear_from'] >= 1 and len(found) > 20, found
for options in [], ['-fbounds-trap']:
    assert not any(traps(*options).values()), options
