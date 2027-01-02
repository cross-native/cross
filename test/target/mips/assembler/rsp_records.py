# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Random programs over records of vectors, with and without calls, and copies at every alignment."""
import random
import struct

from rsp_check import build, check, model

rng = random.Random(0x6152)
records = '''
typedef struct Pair { V hi, lo; } Pair;
typedef struct Row { V r[3]; u32 n; } Row;
'''
twin = records.replace('V hi', 'L8 hi').replace('V r', 'L8 r').replace('u32', 'uint32_t')
functions = '''
%s Pair swap(Pair v) { Pair r; r.hi = v.lo; r.lo = v.hi; return r; }
%s Pair twist(Pair v, %s x) { Pair r = v; r.lo = %s; if (r.lo%s & 1) r.hi = x; return r; }
%s Row turn(Row q, Pair v) { Row r; r.r[0] = q.r[1]; r.r[1] = v.hi; r.r[2] = %s; r.n = q.n + 1; return r; }
'''


def helpers(how):
    return functions % (how, how, 'V', 'v.lo ^ x', '[3]', how, 'q.r[0] + v.lo')


cross = '''
[[section(".text.start")]] global void run() {
    Pair *m = (Pair *)256;
    u32 s = *(u32 *)512, n = *(u32 *)516;
    Pair a = m[0], b = m[1], c = m[2];
    Row q = {.n = s};
    q.r[0] = a.lo; q.r[1] = b.hi; q.r[2] = c.lo;
'''
host = '''
typedef struct { uint16_t l[8]; } L8;
''' + twin + '''
static L8 get(int at) { L8 v; for (int i = 0; i < 8; i++) v.l[i] = half(at+2*i); return v; }
static void set(int at, L8 v) { for (int i = 0; i < 8; i++) put(at+2*i, v.l[i]); }
static Pair fetch(int at) { Pair p = {get(at), get(at+16)}; return p; }
static void leave(int at, Pair p) { set(at, p.hi); set(at+16, p.lo); }
static L8 op(char k, L8 a, L8 b) {
    for (int i = 0; i < 8; i++) {
        unsigned x = a.l[i], y = b.l[i];
        a.l[i] = k == '+' ? x+y : k == '-' ? x-y : k == '*' ? x*y : k == '&' ? x&y : k == '|' ? x|y : x^y;
    }
    return a;
}
''' + functions % ('static', 'static', 'L8', "op('^', v.lo, x)", '.l[3]', 'static', "op('+', q.r[0], v.lo)") + '''
static void reference(void) {
    uint32_t s = word(512), n = word(516);
    Pair a = fetch(256), b = fetch(288), c = fetch(320);
    Row q = {.n = s};
    q.r[0] = a.lo; q.r[1] = b.hi; q.r[2] = c.lo;
'''


class Program:
    """The same statements for the RSP and for the host."""
    def __init__(self):
        self.x, self.c, self.loops = [], [], 0

    def both(self, depth, x, c=None):
        self.x.append('    ' * depth + x)
        self.c.append('    ' * depth + (x if c is None else c))

    def place(self):
        return rng.choice([f'{r}.{m}' for r in 'abc' for m in ('hi', 'lo')] + [f'q.r[{i}]' for i in range(3)])

    def value(self, deep=2):
        if not deep or rng.random() < .25:
            p = self.place()
            return p, p
        k, (x, c), (y, d) = rng.choice('+-*&|^'), self.value(deep - 1), self.value(deep - 1)
        return f'({x} {k} {y})', f"op('{k}', {c}, {d})"

    def statement(self, depth):
        kind, r, t = rng.randrange(14), rng.choice('abc'), rng.choice('abc')
        lane, i = rng.randrange(8), rng.randrange(4)
        if kind < 4:
            p, (x, c) = self.place(), self.value()
            self.both(depth, f'{p} = {x};', f'{p} = {c};')
        elif kind == 4:
            self.both(depth, f'{r} = {t};')
        elif kind == 5:
            self.both(depth, f'{r} = m[s & 3];', f'{r} = fetch(256+32*(s & 3));')
        elif kind == 6:
            self.both(depth, f'm[{i}] = {r};', f'leave({256+32*i}, {r});')
        elif kind == 7:
            p = self.place()
            self.both(depth, f'{r} = {rng.choice([f"swap({t})", f"twist({t}, {p})"])};')
        elif kind == 8:
            p = self.place()
            self.both(depth, f'{p}[{lane}] = (i16)s;', f'{p}.l[{lane}] = s;')
        elif kind == 9:
            p = self.place()
            self.both(depth, f's = (s << 1) + (u16){p}[{lane}];', f's = (s << 1) + {p}.l[{lane}];')
        elif kind == 10 and depth < 3:
            self.both(depth, f'if (s & {1 << i}) {{')
            self.block(depth + 1)
            self.both(depth, '} else {')
            self.block(depth + 1)
            self.both(depth, '}')
        elif kind == 11 and depth < 2:
            self.both(depth, f'for (u32 i = 0; i < n + {i}; i++) {{', f'for (uint32_t i = 0; i < n + {i}; i++) {{')
            self.block(depth + 1)
            self.both(depth, '}')
        elif kind == 12:
            self.both(depth, f'q = turn(q, {r});')
        else:
            self.both(depth, 'q.n += s;')

    def block(self, depth):
        for _ in range(rng.randrange(1, 4)):
            self.statement(depth)


# The functions of the last programs stay calls.
for number in range(36):
    program = Program()
    called = number >= 24
    for _ in range(rng.randrange(3, 6) if called else rng.randrange(4, 12)):
        program.statement(1)
    source = records + helpers('[[noinline]] static' if called else '[[always_inline]] static inline')
    source += cross + '\n'.join(program.x) + '''
    Pair *o = (Pair *)1024;
    o[0] = a; o[1] = b; o[2] = c;
    *(Row *)1120 = q;
    u32 *padding = (u32 *)1172;
    padding[0] = padding[1] = padding[2] = 0;
    *(u32 *)1184 = s;
    $::_break();
}
'''
    if called:
        build(source, '-Wno-frame-larger-than', level=['-O2', '-Os', '-O1', '-O3'][number % 4])
    else:
        build(source)
    model(host + '\n'.join(program.c) + '''
    leave(1024, a); leave(1056, b); leave(1088, c);
    for (int i = 0; i < 3; i++) set(1120+16*i, q.r[i]);
    store(1168, q.n);
    for (int i = 1172; i < 1184; i++) d[i] = 0;
    store(1184, s);
}
''')
    for case in range(6):
        data = bytearray(rng.randbytes(4096))
        struct.pack_into('>II', data, 512, rng.getrandbits(32), case % 3)
        check(f'records-{number}', case, data, 2048 if called else 4096)

# What a copy moves through vector registers: 16 bytes, 8 bytes, and the rest
# in words, from and to any address.
sizes = [(8, 4), (10, 2), (16, 1), (20, 4), (24, 8), (31, 1), (32, 2), (40, 8), (48, 16)]
source, reference = '', ''
for k, (size, alignment) in enumerate(sizes):
    unit = {1: 'u8', 2: 'u16'}.get(alignment, 'u32')
    count = size // {'u8': 1, 'u16': 2, 'u32': 4}[unit]
    source += f'typedef struct C{k} {{ [[aligned({alignment})]] {unit} w[{count}]; }} C{k};\n'
build(source + '''
global void run() {
    u32 i = *(u32 *)16;
''' + ''.join(f'''    {{
        const C{k} *from = (const C{k} *)({512 + 64 * k} + (i & {(16 - a) & 15}));
        C{k} *to = (C{k} *)({2048 + 64 * k} + ((15 - i) & {(16 - a) & 15}));
        *to = *from;
    }}
''' for k, (size, a) in enumerate(sizes)) + '''
    $::memcpy((u8 *)3000, (const u8 *)(1501 + i), 43);
    $::memset((u8 *)3101, (u8)i, 29);
    $::_break();
}
''')
model('''
#include <string.h>
static void reference(void) {
    unsigned i = word(16);
''' + ''.join(f'    memcpy(d+{2048 + 64 * k}+((15-i) & {(16 - a) & 15}), d+{512 + 64 * k}+(i & {(16 - a) & 15}), {size});\n'
              for k, (size, a) in enumerate(sizes)) + '''
    memcpy(d+3000, d+1501+i, 43);
    memset(d+3101, i, 29);
}
''')
for case in range(16):
    data = bytearray(rng.randbytes(4096))
    struct.pack_into('>I', data, 16, case)
    check('copies', case, data)
