# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check both native and scalar lowering of vector conditional expressions."""
from pathlib import Path
import subprocess
import sys

cc, arch = sys.argv[1:]
triple = {'x86_64': 'x86_64-unknown-linux-gnu', 'arm': 'arm-none-eabi',
          'aarch64': 'aarch64-elf', 'mips': 'mipsel-unknown-elf',
          'powerpc': 'powerpc-eabi'}[arch]
program = """
typedef f32 quad [[ext_vector_type(4)]];
typedef i32 mask [[ext_vector_type(4)]];
global void larger(in quad *a, in quad *b, in quad *c) { *c = *a > *b ? *a : *b; }
global void choose(in mask *m, in quad *a, in quad *b, in quad *c) { *c = *m ? *a : *b; }
global void positive(in quad *a, in quad *c) { *c = *a > 0.0f32 ? *a : 0.0f32; }
global void fill(in mask *m, in quad *a, in f32 b, in quad *c) { *c = *m ? b : *a; }
"""
args = [cc, '-target', triple, '-fcheck-machine-writes', '-c', 'select.x', '-o', 'select.o']
Path('select.x').write_text(program)
for level in ('-O0', '-O2'):
    subprocess.run(args + [level], check=True, timeout=30)
for invalid in ('i16', 'f32'):
    Path('select.x').write_text(program.replace('typedef i32', 'typedef ' + invalid))
    result = subprocess.run(args, capture_output=True, timeout=30)
    assert result.returncode > 0 and b'selector' in result.stderr, result
