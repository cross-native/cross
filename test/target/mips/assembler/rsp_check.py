# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Link a pair of RSP images and compare all of DMEM with a host C function."""
import os
from pathlib import Path
import subprocess
import sys

from units import cc, run

ld, layout = sys.argv[3:5]
runner = os.getenv('CROSS_RSP_RUNNER')
if not runner:
    sys.exit(77)

types = '''
typedef i16 V [[ext_vector_type(8)]];
typedef u16 U [[ext_vector_type(8)]];
typedef i32 L [[ext_vector_type(8)]];
typedef u32 M [[ext_vector_type(8)]];
'''


def build(source, *extra, level='-O2'):
    Path('run.x').write_text(types + source)
    flags = ['-mprofile=n64-rsp', level, '-fcheck-machine-writes', '-Werror', '-Wframe-larger-than=0', *extra]
    run(cc, *flags, '-S', 'run.x', '-o', 'run.s')
    images = []
    for debug in [[], ['-g']]:
        run(cc, *flags, *debug, '-c', 'run.x', '-o', 'run.o')
        run(ld, '-T', layout, '-o', 'imem=imem', '-o', 'dmem=dmem', 'run.o')
        images.append((Path('imem').read_bytes(), Path('dmem').read_bytes()))
    assert images[0] == images[1]
    return Path('run.s').read_text()


def model(source):
    Path('model.c').write_text('''
#include <stdint.h>
#include <stdio.h>

static unsigned char d[4096];
static unsigned half(int i) { return d[i]*256u + d[i+1]; }
static int sx(unsigned a) { return (int)(a & 32767) - (int)(a & 32768); }
static int sample(int i) { return sx(half(i)); }
static int clip(int64_t x) { return x < -32768 ? -32768 : x > 32767 ? 32767 : x; }
static void put(int i, unsigned x) { d[i] = x >> 8; d[i+1] = x; }
static unsigned word(int i) { return half(i)*65536u + half(i+2); }
static void store(int i, unsigned x) { put(i, x >> 16); put(i+2, x); }
''' + source + '''
int main(void) {
    if (fread(d, 1, sizeof d, stdin) != sizeof d) return 1;
    reference();
    return fwrite(d, 1, sizeof d, stdout) != sizeof d;
}
''')
    run(os.environ.get('HOST_CC', 'cc'), '-std=c99', '-O2', 'model.c', '-o', 'model')


def check(name, case, data, end=4096):
    """Compare DMEM below `end`, where the stack of a program with calls begins."""
    pool = Path('dmem').read_bytes()
    data[:len(pool)] = pool
    Path('input').write_bytes(data)
    clocks = run(runner, 'imem', 'input', 'output')
    actual = Path('output').read_bytes()
    expected = subprocess.run(['./model'], input=data, stdout=subprocess.PIPE, check=True, timeout=10).stdout
    assert len(actual) == len(expected) == 4096
    if actual[:end] != expected[:end]:
        i = next(i for i in range(end) if actual[i] != expected[i])
        raise AssertionError((name, case, i, actual[i:i+16].hex(), expected[i:i+16].hex()))
    if not case:
        print(name, len(Path('imem').read_bytes()), 'bytes', clocks.strip())
    return clocks
