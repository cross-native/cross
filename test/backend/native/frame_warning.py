# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the warning against the backend's final frame size."""
from pathlib import Path
import subprocess
import sys

cc, arch = sys.argv[1:3]
triple = {'x86_64': 'x86_64-unknown-linux-gnu', 'powerpc': 'powerpc-unknown-eabi',
          'arm': 'armv7-none-eabi', 'aarch64': 'aarch64-unknown-linux-gnu',
          'mips': 'mips-unknown-elf', 'riscv': 'riscv64-unknown-elf'}[arch]
Path('frame.x').write_text('''
global void sink(u8 *data);
global void framed() { u8 data[128]; sink(data); }
''')


def build(*flags, reject=False):
    result = subprocess.run([cc, '-target', triple, '-O2', '-S', '-fstack-usage', *flags,
                             'frame.x', '-o', 'frame.s'], text=True, capture_output=True)
    assert (result.returncode > 0) == reject, result.stderr
    return result.stderr


assert not build()
size = int(Path('frame.su').read_text().split('\t')[1])
assert size >= 128
option = '-Wframe-larger-than='
assert 'stack frame' in build(option + '0')
assert 'stack frame' in build(option + str(size-1), '-Werror', reject=True)
assert not build(option + str(size), '-Werror')
assert not build(option + '0', '-Wno-frame-larger-than')
assert not build(option + '0', '-w')
build(option + '-1', reject=True)
