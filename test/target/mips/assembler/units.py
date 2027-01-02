# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build small console programs and read the words of an ELF32 .text."""
from pathlib import Path
import re
import struct
import subprocess
import sys

cc, assembler = sys.argv[1:3]


def run(*args, reject=False):
    result = subprocess.run(args, capture_output=True, text=True, timeout=30)
    assert (result.returncode > 0 if reject else result.returncode == 0), (
        args, result.stderr)
    return result.stderr if reject else result.stdout


def words(path):
    data = Path(path).read_bytes()
    assert data[:6] == b'\x7fELF\1\1'
    start, = struct.unpack_from('<I', data, 32)
    stride, count, strings = struct.unpack_from('<HHH', data, 46)
    sections = [struct.unpack_from('<10I', data, start + i * stride) for i in range(count)]
    for name, _, _, _, offset, size, *_ in sections:
        if data.startswith(b'.text\0', sections[strings][4] + name):
            return struct.unpack_from(f'<{size // 4}I', data, offset)
    raise AssertionError(path)


def assemble(source, *flags, reject=False):
    Path('unit.s').write_text('.text\n.set noreorder\n' + source + '\n')
    result = run(assembler, *flags, 'unit.s', '-o', 'unit.o', reject=reject)
    return result if reject else words('unit.o')


def compile_unit(source, *flags, reject=False):
    Path('unit.x').write_text(source + '\n')
    result = run(cc, *flags, '-fcheck-machine-writes', '-c', 'unit.x', '-o', 'cc.o', reject=reject)
    return result if reject else words('cc.o')


def pass_clocks(listing):
    """The clocks of one pass of each loop in a listing of -fasm-clocks."""
    lines, labels, loops = listing.splitlines(), {}, []
    for at, line in enumerate(lines):
        if line.endswith(':'):
            labels[line[:-1]] = at
        elif (back := re.match(r'\tb\w*\t.*?(\.L[\w.]+)', line)) and back[1] in labels:
            blocks = '\n'.join(lines[labels[back[1]]:]).split(' clocks\n')
            after = '\n'.join(lines[at:]).count(' clocks\n')
            loops.append(sum(int(block.split()[-1]) for block in blocks[:len(blocks) - after]))
    return loops
