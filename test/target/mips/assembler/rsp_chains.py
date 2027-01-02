# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Sums, independent chains and vectors in parts on the two pipes of the RSP."""
from pathlib import Path
import re

from units import cc, run

types = '''
typedef i16 V [[ext_vector_type(8)]];
typedef struct Half [[packed]] { i16 x[4]; } Half;
'''
ordered = ('-fno-schedule-insns', '-fno-schedule-insns2')
here = Path(__file__).resolve().parent


def listing(source, *options):
    """The instructions of each function, with their clocks."""
    if isinstance(source, str):
        Path('unit.x').write_text(types + source)
        source = 'unit.x'
    flags = ['-mprofile=n64-rsp', '-O2', '-Wall', '-Werror', '-fcheck-machine-writes', '-fasm-clocks', *options]
    run(cc, *flags, '-S', source, '-o', 'unit.s')
    return Path('unit.s').read_text()


def words(asm):
    return [line.split()[0] for line in asm.splitlines() if re.match(r'\t[a-z]', line)]


def loop_clocks(asm):
    """The clocks of each block that branches back to a label above."""
    labels, result, back = set(), [], False
    for line in asm.splitlines():
        if line.endswith(':'):
            labels.add(line[:-1])
        elif branch := re.match(r'\tb\w+\t.*?(\.L[\w.]+)', line):
            back = branch[1] in labels
        elif total := re.search(r'# block \d+ total (\d+) clocks', line):
            if back:
                result.append(int(total[1]))
            back = False
    return result


# The low accumulator of VNAND goes into the last product. The copy of a
# vector that lives on also writes it, so it runs before VNAND.
asm = listing('''
global void sum(V *p, const Half *h, in V a, in V b, in V c) {
    V x = p[0], t, m;
    $::_vmudl(t, a, b, 2);
    $::_vmadm(m, x, b, 2);
    $::_vnand(m, c, t, 7);
    V z = x;
    $::_ldv(z, 0, *h);
    $::_vmadn(m, a, z, 3);
    p[1] = m;
    p[2] = x;
}
''')
order = words(asm)
assert order.count('vor') == 1 and 'mfc2' not in order, asm
assert order.index('vor') < order.index('vnand') < order.index('vmadn'), asm

# Two halves are one register, and no copy or warning starts them.
asm = listing('''
global void windows(V *to, const Half *from, i32 n) {
    do {
        V a, b;
        $::_ldv(a, 0, from[0]); $::_ldv(a, 8, from[9]);
        $::_ldv(b, 0, from[1]); $::_ldv(b, 8, from[10]);
        $::_vmulf(a, a, b, 0);
        *to++ = a;
        from++;
    } while (--n != 0);
}
''')
assert words(asm).count('ldv') == 4 and 'vor' not in words(asm), asm
Path('unit.x').write_text(types + 'global V whole(in V b) { V a, r; $::_vadd(r, a, b, 0); return r; }\n')
assert "'a' is used uninitialized" in run(
    cc, '-mprofile=n64-rsp', '-Wall', '-Werror', '-S', 'unit.x', '-o', 'unit.s', reject=True)

# A store or a vector operation can take the slot of the branch.
asm = listing('''
global void fill(V *to, const V *last, in V a, in V b) {
    V x = a;
    do { to++; $::_vaddc(x, x, b, 0); *to = x; } while (to != last);
}
''', '-O2', '-fno-modulo-sched')
assert re.search(r'\tbne\t.*\n\tsqv\t', asm), asm

# The step of a pointer that the slot already holds runs on both paths, also
# where the same step stands in front of the block behind the loop.
steps = [len(re.findall(r'\taddiu\t\$\w+,\$\w+,16\s', listing('''
[[section(".text.start")]] global void run() {
    V *p = (V *)320, *q = (V *)1184;
    V a = p[0], b = p[7];
    u32 n = (((const u32 *)256)[14] & 7) + 1;
    do {
        V t, r;
        $::_vmudl(t, a, b, 13);
        $::_vmadm(b, t, t, 6);
        $::_vmadl(r, t, t, 0);
        q[8] = t;
        $::_vmadh(r, t, t, 5);
        q++;
    } while (--n != 0);
    $::_break();
}
''', '-O3', *options))) for options in ((), ('-fno-schedule-insns2',))]
assert steps[0] == steps[1] > 3, steps

# Chains that do not depend on each other fill each other's waits, and the
# order of the source is never faster.
chains = '''
global void chains(V *to, const V *x, const V *c, i32 n) {
    do {
''' + ''.join(f'''
        V p{i};
        $::_vmulf(p{i}, x[{i}], c[{i}], 0);
        $::_vadd(p{i}, p{i}, p{i}, 3);
        $::_vadd(p{i}, p{i}, p{i}, 6);
''' for i in range(4)) + ''.join(f'        to[{i}] = p{i};\n' for i in range(4)) + '''
        x += 4; to += 4;
    } while (--n != 0);
}
'''
assert loop_clocks(listing(chains))[0] <= 28 < loop_clocks(listing(chains, *ordered))[0]

# One line a clock, with the vectors of the next pass loaded in this one.
laid = '''
global void laid(V *to, const V *s, in V c, i32 n) {
    V x0 = s[0], x1 = s[1], x2 = s[2], x3 = s[3], p0, p1, p2, p3;
    do {
        $::_vmulf(p0, x0, c, 8);    x0 = s[4];
        $::_vmulf(p1, x1, c, 9);    x1 = s[5];
        $::_vmulf(p2, x2, c, 10);   x2 = s[6];
        $::_vmulf(p3, x3, c, 11);   x3 = s[7];
        $::_vadd(p0, p0, p0, 3);    s += 4;
        $::_vadd(p1, p1, p1, 3);    n--;
        $::_vadd(p2, p2, p2, 3);
        $::_vadd(p3, p3, p3, 3);
        $::_vadd(p0, p0, p0, 6);
        $::_vadd(p1, p1, p1, 6);
        $::_vadd(p2, p2, p2, 6);
        $::_vadd(p3, p3, p3, 6);
        to[0] = p0; to[1] = p1; to[2] = p2; to[3] = p3;
        to += 4;
    } while (n != 0);
}
'''
kept, source = (loop_clocks(listing(laid, *options)) for options in ((), ordered))
assert len(kept) == len(source) == 1 and kept[0] <= source[0], (kept, source)
for name in ('filter', 'mix', 'envelope'):
    both = [loop_clocks(listing(here / f'rsp_{name}.x', *options)) for options in ((), ordered)]
    assert len(both[0]) == len(both[1]) and all(a <= b for a, b in zip(*both)), (name, both)
