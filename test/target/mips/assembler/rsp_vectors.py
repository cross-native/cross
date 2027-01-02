# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""RSP register arguments and results, vector memory, phis and spills."""
import os
from pathlib import Path
import re

from units import cc, run

# A redundant lane insert becomes a generic copy during selection.
os.environ['CROSS_VERIFY_MIR'] = '1'

types = '''
typedef i16 V [[ext_vector_type(8)]];
typedef u16 W [[ext_vector_type(8)]];
typedef V U [[aligned(1)]];
'''


def compile_vectors(source, frame=False, level='-O2'):
    Path('unit.x').write_text(types + source)
    flags = ['-mprofile=n64-rsp', level, '-fcheck-machine-writes']
    if not frame:
        flags += ['-Wframe-larger-than=0', '-Werror']
    run(cc, *flags, '-S', 'unit.x', '-o', 'unit.s')
    run(cc, *flags, '-c', 'unit.x', '-o', 'unit.o')
    return Path('unit.s').read_text()


asm = compile_vectors('''
global void copy(in V *p, in V *q) { *p = *q; }
global void unaligned(in U *p, in U *q) { *p = *q; }
global V patch(in V v, in i16 x) { v[1] = x; return v; }
global u16 get(in W v) { return v[5]; }
global V empty() { V zero = {0}; return zero; }
global V coefficients = {1,2,3,4,5,6,7,8};
global V load() { return coefficients; }
global V loop(in V a, in V b, in u32 n) {
    while (n) {
        $::_vadd(a, a, b, 0);
        n--;
    }
    return a;
}
''')
for op in ('lqv', 'sqv', 'lrv', 'srv', 'mfc2', 'mtc2', 'vxor', 'vadd'):
    assert '\t' + op + '\t' in asm, asm
assert asm.count('\tlrv\t') == asm.count('\tsrv\t') == 1
assert '%lo(coefficients)' in asm and '$v00' in asm and '$v01' in asm

asm = compile_vectors('''
global V sum(in V x, in V y, in i16 *q) {
    V r;
    $::_vmulf(r,x,y,0);
    V save = x;
    $::_lsv(x,2,*q);
    $::_vmacf(r,x,save,0);
    return r;
}
''')
between = asm.split('\tvmulf\t')[1].split('\tvmacf\t')[0]
assert '\tvor\t' not in between and '\tlsv\t' in between, asm

# Every input is live at the first store, since the pointers can alias.
asm = compile_vectors('global void flood(in V *a, in V *b) {\n' +
                      ''.join(f' V x{i}=a[{i}];\n' for i in range(36)) +
                      ''.join(f' b[{i}]=x{i};\n' for i in range(36)) + '}\n', True)
offsets = re.findall(r'\t[ls]qv\t[^\n]*?,(\d+)\(\$sp\)', asm)
assert offsets and all(int(offset) % 16 == 0 for offset in offsets), asm

# An edge into a join can need a non-coalesced copy while ACC_LO is live.
compile_vectors('''
global V join(in V x, in V y, in i16 *q) {
    V r, save = x;
    $::_vmulf(r,x,y,0);
    if (*q) { $::_lsv(x,2,*q); }
    $::_vmacf(r,x,save,0);
    return r;
}
''')

# A call changes every vector register, and a result that lies elsewhere
# moves to the first one.
asm = compile_vectors('''
global V outer(in V a);
global V both(in V a) { V x = outer(a); return a + x; }
global V later(in V a, in V b) {
    V r, t;
    $::_vmudh(r, a, b, 15);
    $::_vmudl(t, r, a, 2);
    return r;
}
''', True)
before, after = asm.split('\tjal\touter\n')
assert re.search(r'\tsqv\t[^\n]*\(\$sp\)', before) and re.search(r'\tlqv\t[^\n]*\(\$sp\)', after), asm
assert re.search(r'\tvmudl\t.*\tvor\t\$v00,', after, re.S), asm

# A private function takes vectors whoever chooses its interface.
Path('unit.x').write_text(types + '''
[[noinline]] static V set(V v, u32 x) { $::_mtc2(x, v, 4); return v; }
global void run(V *p, u32 x) { p[1] = set(p[0], x); }
''')
for level in ('-O0', '-Og', '-O1', '-O2', '-Os', '-O2 -fno-private-abi'):
    run(cc, '-mprofile=n64-rsp', *level.split(), '-fcheck-machine-writes', '-c', 'unit.x', '-o', 'unit.o')

# Selecting the CPU directly also selects the vector calling convention.
Path('unit.x').write_text(types + '''
global V product(in V a, in V b) {
    V r;
    $::_vmudh(r, a, b, 0);
    return r;
}
''')
run(cc, '-target', 'mips-unknown-elf', '-march=rsp', '-O2', '-c', 'unit.x', '-o', 'unit.o')

asm = compile_vectors('''
global V choose(in V a, in V b, in V c) {
    return a < b ? a+b : b*c;
}
global W shift(in W x) { return (x>>5) ^ (x<<3); }
global V magnitude(in V x) { return x < 0 ? -x : x; }
''')
for op in ('vaddc', 'vmudn', 'vlt', 'vmrg', 'vmudl', 'vabs', 'vsar'):
    assert '\t' + op + '\t' in asm, op

Path('unit.x').write_text('''
global void add(in u16 *restrict a, in u16 *restrict b, in u16 *restrict d) {
    for (u32 i = 0; i < 64; ++i) d[i] = a[i] + b[i];
}
global void high(in u16 *restrict a, in u16 *restrict b, in u16 *restrict d) {
    for (u32 i = 0; i < 64; ++i) d[i] = (u16)(((u32)a[i] * b[i]) >> 16);
}
''')
run(cc, '-mprofile=n64-rsp', '-O3', '-fcheck-machine-writes', '-S', 'unit.x', '-o', 'unit.s')
asm = Path('unit.s').read_text()
assert '\tvaddc\t' in asm and '\tvmudl\t' in asm

Path('unit.x').write_text(types + '''
typedef i32 Wide [[ext_vector_type(8)]];
global V high(in V x, in V y) { return (V)(((Wide)x * (Wide)y) >> 16); }
''')
run(cc, '-mprofile=n64-rsp', '-O0', '-S', 'unit.x', '-o', 'unit.s')
assert '\tvmudh\t' in Path('unit.s').read_text()

asm = compile_vectors('''
global V lanes(in V a, in V b) {
    V q={b[0],b[0],b[2],b[2],b[4],b[4],b[6],b[6]};
    V h={b[3],b[3],b[3],b[3],b[7],b[7],b[7],b[7]};
    return (q*a + h) ^ (b[4]*a - b[7]);
}
''')
for op, selector in [('vmudn', 2), ('vaddc', 7), ('vmudn', 12), ('vsubc', 15)]:
    assert re.search(rf'\t{op}\t[^\n]*,{selector}\n', asm), (op, selector)
assert 'mfc2' not in asm and 'mtc2' not in asm and 'vxor\t' in asm

asm = compile_vectors('''
global V gain(in V a) { return (a * 13 + 123) ^ 775; }
global V next(in V a) { return (a >> 5) - 79; }
''')
assert asm.count('\tlqv\t') == 2 and asm.count('\t.quad ') == 1, asm
assert 'mtc2' not in asm and 'vxor\t' in asm

# A caller that passes constants has the function optimized once more.
compile_vectors('''
[[noinline]] static void gain(in V *p, in u32 n) { do { *p = *p * 13 ^ 77; ++p; } while (--n); }
global void run() { gain((V *)512, *(u32 *)496); }
''')

asm = compile_vectors('''
global V gather(in V v, in i16 *p) {
    v[1]=p[5];
    v[2]=p[-2]; v[3]=p[-1];
    v[4]=p[8]; v[5]=p[9]; v[6]=p[10]; v[7]=p[11];
    return v;
}
global void scatter(in V v, in i16 *p) {
    p[4]=v[2]; p[5]=v[3]; p[6]=v[4]; p[7]=v[5];
    p[10]=v[0]; p[11]=v[1];
    p[14]=v[7];
}
''')
for op, lane, offset in [('lsv', 2, 10), ('llv', 4, -4), ('ldv', 8, 16),
                         ('sdv', 4, 8), ('slv', 0, 20), ('ssv', 14, 28)]:
    assert re.search(rf'\t{op}\t[^,]*,{lane},{offset}\(', asm), (op, asm)
assert 'mtc2' not in asm and 'mfc2' not in asm

asm = compile_vectors('''
global i32 offset(in V v) { return v[2]+4; }
global u32 index(in W v) { return (u32)v[3]+4; }
''')
assert asm.count('\tmfc2\t') == 2 and asm.count('\tandi\t') == 1
assert '\tsll\t' not in asm and '\tsra\t' not in asm, asm

# Independent gathers start with undefined lanes. Sharing their input
# register forces a copy of the first vector between the two half loads.
asm = compile_vectors('''
global void gather(in i16 *p, in i16 *q, in V *dst) {
    V x={p[0],p[1],p[2],p[3],q[0],q[1],q[2],q[3]};
    V y={p[4],p[5],p[6],p[7],q[4],q[5],q[6],q[7]};
    *dst=x*y;
}
''')
assert asm.count('\tldv\t') == 4 and '\tvor\t' not in asm, asm

# A callee stores whole vectors through the address of its result, also where
# scalars that outlive the call lie in front of that object.
asm = compile_vectors('''
typedef struct Row { V r[3]; u32 n; } Row;
[[noinline]] static Row turn(Row q) {
    Row r;
    r.r[0] = q.r[1];
    r.r[1] = q.r[2];
    r.r[2] = q.r[0];
    r.n = q.n + 1;
    return r;
}
global u32 keep(Row *p, u32 n, u32 *k) {
    u32 a = k[0], b = k[1], c = k[2], d = k[3], e = k[4], f = k[5], g = k[6], h = k[7], i = k[8];
    *p = turn(*p);
    return a ^ b * c ^ d * e ^ f * g ^ h * i ^ n;
}
''', True, '-O1')
homes = [int(at) for at in re.findall(r'\taddiu\t\$a\d,\$sp,(\d+)\n', asm)]
assert homes and not any(at % 16 for at in homes), (homes, asm)

# A record of two vectors is two registers, through a function that takes and
# returns it as well, and its copies in memory take vector registers.
asm = compile_vectors('''
typedef struct Pair { V hi, lo; } Pair;
typedef struct Words { [[aligned(8)]] u32 w[6]; } Words;
[[always_inline]] static inline Pair step(Pair v, V rate) {
    Pair r;
    V t;
    $::_vmudl(t, v.lo, rate, 9);
    $::_vmadm(t, v.hi, rate, 9);
    $::_vmadn(t, v.lo, rate, 8);
    r.lo = t;
    $::_vmadh(t, v.hi, rate, 8);
    r.hi = t;
    return r;
}
global void ramp(V *to, const Pair *from, const V *rate, i32 n) {
    Pair v = *from;
    V r = *rate;
    do {
        *to++ = v.hi;
        v = step(v, r);
    } while (--n != 0);
}
global void copy(Pair *to, const Pair *from) { *to = *from; }
global void eights(Words *to, const Words *from) { *to = *from; }
global void clear(Pair *to) { *to = (Pair){}; }
''')
body = {name: [op for op in re.findall(r'^\t([a-z]\w*)', text, re.M) if op not in ('jr', 'nop')]
        for name, text in re.findall(r'^(\w+):\n(.*?)^\.end', asm, re.M | re.S)}
assert sorted(body['ramp']) == sorted(
    ['lqv'] * 3 + ['sqv', 'vmudl', 'vmadm', 'vmadn', 'vmadh', 'addiu', 'addiu', 'bne']), asm
assert body['copy'] == ['lqv', 'lqv', 'sqv', 'sqv'], asm
assert sorted(body['eights']) == ['ldv'] * 3 + ['sdv'] * 3, asm
assert body['clear'] == ['vxor', 'sqv', 'sqv'], asm

# Operations on vectors touch no memory, and transfers only the bytes that they
# name: a load keeps its value past them. What a loop does not change is
# loaded in front of it.
asm = compile_vectors('''
typedef struct Half [[packed, may_alias]] { u8 x[8]; } Half;
global void apart(V *p, V a) {
    V x = p[0];
    $::_vmulf(a, a, x, 0);
    $::_sdv(a, 0, *(Half *)&p[1]);
    p[2] = p[0];
}
global void meet(V *p, V a) {
    V x = p[0];
    $::_vmulf(a, a, x, 0);
    $::_sdv(a, 0, *(Half *)&p[0]);
    p[2] = p[0];
}
global void gain(V *restrict p, const V *k, i32 n) {
    do {
        V x = *p;
        $::_vmulf(x, x, *k, 0);
        *p++ = x;
    } while (--n != 0);
}
''')
body = dict(re.findall(r'^(\w+):\n(.*?)^\.end', asm, re.M | re.S))
assert [body[name].count('\tlqv\t') for name in ('apart', 'meet')] == [1, 2], asm
loop = body['gain'].split('bb.1:')[1].split('\tbne\t')[0]
assert '\tlqv\t' in loop and '($a1)' not in loop, asm

# The immediate of a form stays one where a pass of a nested loop is copied.
compile_vectors('''
global void nested(V *p, const V *from, const u32 *counts) {
    V x = from[0], y = from[1];
    V *end = p + (counts[0] & 7);
    u32 inner = (counts[2] & 3) + 1;
    for (; p < end; p++)
        for (u32 j = 0; j < inner; ++j) {
            $::_vmulf(x, x, y, 0);
            p[0] = x;
        }
}
''', level='-O3')

asm = compile_vectors('''
global V broadcast(in i16 x) { return (V)x; }
''')
assert asm.count('\tmtc2\t') == 1 and re.search(r'\tvor\t[^\n]*,8\n', asm), asm
