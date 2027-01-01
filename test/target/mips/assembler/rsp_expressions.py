# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Random lane expressions, limiting cases and interleaved built-ins."""
import random
import struct

from rsp_check import build, check, model

rng = random.Random(6403)
prefix = '''
#define CLIP(x) ((V)((x)>32767 ? 32767 : ((x)<-32768 ? -32768 : (x))))
global void run() {
    V x = *(V *)256, y = *(V *)272, z = *(V *)288;
    U a = (U)x, b = (U)y;
    U *outp = (U *)1024;
'''
reference = '''
static void reference(void) {
    for (int i = 0; i < 16; i += 2) {
        int x = sample(256+i), y = sample(272+i), z = sample(288+i);
        uint32_t a = half(256+i), b = half(272+i);
'''


def exercise(name, expressions, extra='', twin='', expect=()):
    source, host = prefix + extra, reference + twin
    for i, (cross, c) in enumerate(expressions):
        source += f'    outp[{i}] = (U)({cross});\n'
        host += f'        put({1024+16*i}+i, {c});\n'
    code = build(source + '    $::_break();\n}\n')
    for op in expect:
        assert '\t' + op + '\t' in code, op
    model(host + '    }\n}\n')
    for case in range(32):
        data = bytearray(rng.randbytes(4096))
        if case < 5:
            limits = [-32768, -32767, -1, 0, 1, 15, 16384, 32767]
            struct.pack_into('>16h', data, 256, *limits, *(limits[case:] + limits[:case]))
        check(name, case, data)


exercise('bits', [('x+y', 'x+y'), ('x-y', 'x-y'), ('a*b', 'a*b'), ('~a', '~a'),
                  ('x&y', 'a&b'), ('x|y', 'a|b'), ('x^y', 'a^b'), ('-x', '-x'),
                  ('x < 0 ? -x : x', 'x < 0 ? -x : x'), ('!x', '-(!x)')],
         expect=['vaddc', 'vsubc', 'vmudn', 'vand', 'vor', 'vxor', 'vnor', 'vabs'])
exercise('shifts', [('x >> 3', 'x >> 3'), ('b << 15', 'b << 15'), ('a >> 1', 'a >> 1'),
                    ('a << (b & 15)', 'a << (b & 15)'), ('a >> (b & 15)', 'a >> (b & 15)'),
                    ('x >> (b & 15)', 'x >> (b & 15)')], expect=['vmudm', 'vmudn', 'vmudl'])
for left, right in [('x', 'y'), ('a', 'b')]:
    tests = [f'{left} {op} {right}' for op in ['==', '!=', '<', '<=', '>', '>=']]
    exercise('compare-' + left, [(t, f'-({t})') for t in tests] +
             [(f'{t} ? z : x', f'{t} ? z : x') for t in tests] +
             [(f'{t} ? {left} : {right}', f'{t} ? {left} : {right}') for t in tests[2:]] +
             [('x ? y : z', 'x ? y : z')], expect=['vlt', 'vge', 'veq', 'vne', 'vmrg'])
exercise('broadcast', [('(V)n', 'n'), ('(V)m', 'm'), ('(V)(i16)(n^m)', 'sx(n^m)')],
         '    i16 n=*(i16 *)512, m=*(i16 *)514;\n',
         '        int n=sample(512), m=sample(514);\n')
exercise('interleave', [('p', 'x*y'), ('m', 'x < z ? y : z'),
                         ('r', 'clip(((int64_t)x*y+(int64_t)z*x+16384)>>15)'),
                         ('hi', 'acc >> 32'), ('md', 'acc >> 16'), ('lo', 'acc')], '''
    V r, hi, md, lo;
    $::_ctc2(0x953a, 0);
    $::_ctc2(0x728e, 1);
    $::_vmulf(r,x,y,0);
    V p = x*y;
    V m = x < z ? y : z;
    $::_vmacf(r,z,x,0);
    $::_vsar(hi,8);
    $::_vsar(md,9);
    $::_vsar(lo,10);
    u32 co, cc;
    $::_cfc2(co,0);
    $::_cfc2(cc,1);
    *(u16 *)512=(u16)co;
    *(u16 *)514=(u16)cc;
''', '''
        put(512, 0x953a);
        put(514, 0x728e);
        int64_t acc = 2*((int64_t)x*y + (int64_t)z*x) + 32768;
''')
for n in range(6):
    expressions = []
    for i in range(8):
        v, c = 'a', 'a'
        for j in range(4):
            op = rng.choice(['+', '-', '*', '&', '|', '^'])
            rhs = rng.choice(['a', 'b', str(rng.randrange(65536))])
            v = f'({v} {op} {rhs})'
            c = f'(({c} {op} {rhs}) & 65535u)'
        expressions.append((v, c))
    exercise('random-' + str(n), expressions)

exercise('widen', [('(V)(((L)x*(L)y)>>16)', '(x*y)>>16'), ('(U)(((M)a*(M)b)>>16)', '(a*b)>>16'),
                   ('(V)(((L)x*(L)y)>>15)', '(x*y)>>15'), ('CLIP(q)', 'clip((x*y+16384)>>15)'),
                   ('CLIP(s)', 'clip(x+y)'), ('CLIP(t)', 'clip(x-y)'),
                   ('a+b < a ? (U)65535 : a+b', 'a+b > 65535 ? 65535 : a+b'),
                   ('a < b ? (U)0 : a-b', 'a < b ? 0 : a-b')],
         '    L s=(L)x+(L)y, t=(L)x-(L)y, q=((L)x*(L)y+16384)>>15;\n',
         expect=['vmudh', 'vsar', 'vmulf', 'vadd', 'vsub'])

# The implicit accumulator input crosses the branch and loop backedge.
code = build('''
global void run() {
    V x=*(V *)256, y=*(V *)272, r;
    u32 n=*(u32 *)512;
    $::_vmulf(r,x,y,0);
    while (n) {
        x = x+y;
        --n;
    }
    $::_vmacf(r,x,y,0);
    *(V *)1024 = r;
    $::_break();
}
''')
model('''
static void reference(void) {
    for (unsigned i=0; i<16; i+=2) {
        int x=sample(256+i), y=sample(272+i);
        int z=sx(x+word(512)*y);
        put(1024+i, clip(((int64_t)x*y+(int64_t)z*y+16384)>>15));
    }
}
''')
for case in range(32):
    data = bytearray(rng.randbytes(4096))
    struct.pack_into('>I', data, 512, case)
    check('loop', case, data)

exercise('elements', [('x*q', 'x*sample(272+(i&~3))'), ('h+x', 'sample(278+(i&8))+x'),
                      ('y[4]*x', 'sample(280)*x'), ('x-y[7]', 'x-sample(286)'),
                      ('(a+7)*(b-9)', '(a+7)*(b-9)'), ('(x*23)^1234', '(x*23)^1234')], '''
    V q={y[0],y[0],y[2],y[2],y[4],y[4],y[6],y[6]};
    V h={y[3],y[3],y[3],y[3],y[7],y[7],y[7],y[7]};
''')

code = build('''
typedef i16 Lane [[aligned(1)]];
global void run() {
    Lane *p=(Lane *)*(u32 *)128;
    Lane *q=(Lane *)*(u32 *)132;
    V x={p[0],p[1],p[2],p[3],q[0],q[1],q[2],q[3]};
    *(V *)1024=x;
    x[1]=p[5];
    x[2]=p[-2]; x[3]=p[-1];
    x[4]=p[8]; x[5]=p[9]; x[6]=p[10]; x[7]=p[11];
    *(V *)1040=x;
    q[4]=x[2]; q[5]=x[3]; q[6]=x[4]; q[7]=x[5];
    q[10]=x[0]; q[11]=x[1]; q[14]=x[7];
    i16 old=p[18];
    q[18]=42;
    x[0]=old;
    *(V *)1056=x;
    $::_break();
}
''')
model('''
static void reference(void) {
    int p=word(128), q=word(132);
    for (int i=0; i<8; i+=2) {
        put(1024+i, half(p+i));
        put(1032+i, half(q+i));
        put(1048+i, half(p+16+i));
    }
    put(1040, half(p));
    put(1042, half(p+10));
    put(1044, half(p-4));
    put(1046, half(p-2));
    for (int i=0; i<8; i+=2) put(q+8+i, half(1044+i));
    put(q+20, half(1040)); put(q+22, half(1042)); put(q+28, half(1054));
    int old=half(p+36);
    put(q+36,42);
    put(1056,old);
    for (int i=2; i<16; i+=2) put(1056+i,half(1040+i));
}
''')
for case in range(32):
    data = bytearray(rng.randbytes(4096))
    p = 320 + case % 16
    struct.pack_into('>II', data, 128, p, p if case < 16 else 640 + case % 16)
    check('lanes', case, data)

code = build('''
global void run() {
    u32 x=*(u32 *)256, y=*(u32 *)260;
    i16 a=*(i16 *)264, b=*(i16 *)266;
    u16 c=*(u16 *)268, d=*(u16 *)270;
    *(u32 *)1024=x*y;
    *(i32 *)1028=a*b;
    *(u32 *)1032=(u32)c*(u32)d;
    *(i32 *)1036=a*d;
    *(u16 *)1040=(u16)(x*c);
    $::_break();
}
''')
model('''
static void reference(void) {
    store(1024,word(256)*word(260));
    store(1028,sample(264)*sample(266));
    store(1032,half(268)*half(270));
    store(1036,sample(264)*(int)half(270));
    put(1040,word(256)*half(268));
}
''')
for case in range(128):
    data = bytearray(rng.randbytes(4096))
    if case < 36:
        edge = [0, 1, 32767, 32768, 65534, 65535]
        a, b = edge[case//6], edge[case%6]
        struct.pack_into('>8H', data, 256, a, b, b, a, a, b, a, b)
    check('products', case, data)
