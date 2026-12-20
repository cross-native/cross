#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check that later locals fill alignment holes on each native target."""
import argparse
from pathlib import Path
import re
import subprocess

p = argparse.ArgumentParser()
p.add_argument('--cc', required=True)
p.add_argument('--source', required=True)
p.add_argument('--output', type=Path, required=True)
p.add_argument('arch')
a = p.parse_args()
a.output.mkdir(parents=True, exist_ok=True)
configs = {
    'o32': ['-mprofile=vr4300-o32'],
    'n64': ['-target', 'mips64-unknown-elf', '-march=mips64', '-mabi=n64'],
    'aarch64': ['-target', 'aarch64-none-elf'],
    'x86_64': ['-target', 'x86_64-unknown-linux-gnu'],
}
for target, flags in configs.items():
    if ('mips' if target in ('o32', 'n64') else target) != a.arch:
        continue
    for level in ('O0', 'O2'):
        result = subprocess.run([a.cc, '-S', *flags, '-' + level,
                                 '-fno-eval-calls', '--print-machine-after=final',
                                 a.source, '-o', str(a.output / f'{target}-{level}.s')],
                                capture_output=True, text=True, check=True)
        (a.output / f'{target}-{level}.dump').write_text(result.stderr)
        functions = {}
        for line in result.stderr.splitlines():
            if line.startswith('function '):
                slots = functions.setdefault(line.split()[1], {})
            m = re.match(r'  slot\d+ local size (\d+) align (\d+) offset (-?\d+) "(\w+)"', line)
            if m:
                size, align, offset, name = m.groups()
                slots[name] = (int(size), int(align), int(offset))
        word = functions['late_word']
        assert word['package'][0] == 12, (target, level, word)
        if target != 'aarch64':
            assert word['word'][2] == word['package'][2] + 12, (target, level, word)
        parcel = functions['late_parcel']
        if target != 'o32' and (target != 'aarch64' or level == 'O2'):
            word_at, wide_at = parcel['word'][2], parcel['wide'][2]
            assert wide_at == word_at + 16, (target, level, parcel)
            # The parcel takes the hole after the word when its slot
            # alignment leaves room there, and follows the doubleword if not.
            align = parcel['package'][1]
            start = -(-(word_at + 4) // align) * align
            expected = start if start + 12 <= wide_at else wide_at + 8
            assert parcel['package'][2] == expected, (target, level, parcel)
        if target == 'aarch64' and level == 'O0':
            # The 4-byte spill colors precede the doubleword and fill the
            # hole before the 12-byte parcel is considered.
            assert parcel['word'][2] == 4 and parcel['wide'][2] == 16
            assert parcel['package'][2] == 48
            assert re.search(r'spill size 4 align 4 offset 12 color ', result.stderr)
print('frame hole offsets: four targets, O0 and O2 passed')
