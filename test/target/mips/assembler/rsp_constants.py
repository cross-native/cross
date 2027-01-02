# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Vector constants: where they are formed, and one copy of equal ones."""
import os
from pathlib import Path
import random
import re
import struct
import sys

from units import cc, run

ld, layout, mode = sys.argv[3:6]
runner = os.getenv('CROSS_RSP_RUNNER')
if mode == 'execute' and not runner:
    sys.exit(77)
os.environ['CROSS_VERIFY_MIR'] = '1'

flags = ['-mprofile=n64-rsp', '-fcheck-machine-writes', '-Wframe-larger-than=0', '-Werror']
types = '''
typedef i16 V [[ext_vector_type(8)]];
typedef struct Half [[packed]] { i16 x[4]; } Half;
[[always_inline]] static inline V zero(void) { V r = { 0 }; return r; }
'''
loads = r'\tlqv\t[^\n]*%lo\(|\taddiu\t[^\n]*,\$zero,%lo\('
zeros = r'\tvxor\t(\$v\d+),\1,\1,0$'
ones = zeros.replace('vxor', 'vnxor')


def functions(source, *extra, name='unit'):
    """The text of each function of a compilation."""
    Path(name + '.x').write_text(types + source)
    run(cc, *flags, '-O2', *extra, '-S', name + '.x', '-o', name + '.s')
    asm = Path(name + '.s').read_text()
    return dict(re.findall(r'^(\w+):\n(.*?)^\.end', asm, re.M | re.S))


def loop(text):
    """From the target of the last backward branch to its delay slot."""
    found = ''
    for branch in re.finditer(r'\tb\w*\t[^\n]*?(\.L\S+)\n[^\n]*\n', text):
        start = text.find('\n' + branch[1] + ':\n')
        if 0 <= start < branch.start():
            found = text[start:branch.end()]
    assert found, text
    return found


def image(*objects):
    run(ld, '-T', layout, '-o', 'imem=imem', '-o', 'dmem=dmem', *objects)
    return Path('dmem').read_bytes()


each = ' do { %s ++p; } while (--n != 0); }\n'
product = '{ V a; $::_vmulf(a, *p, %s, 0); *p = a; }'
if mode == 'compile':
    # A constant object, a member or an element of one, a local literal,
    # numbers in expressions and zero leave the loop.
    source = '''
static const V weights = { 1, 2, 3, 4, 5, 6, 7, 8 };
static const struct { u32 tag; V row[2]; } table = { 7, { { 9 }, { 1, 2, 3, 4, 5, 6, 7, 8 } } };
global const V shared = { 8, 7, 6, 5, 4, 3, 2, 1 };
''' + ''.join(f'global void {name}(V *p, i32 n) {{' + each % body for name, body in [
        ('object', product % 'weights'), ('member', product % 'table.row[1]'), ('exported', product % 'shared'),
        ('local', '{ V k = { 1, 2, 3, 4, 5, 6, 7, 8 }; *p = *p * k; }'), ('numbers', '*p = (*p * 13 + 300) ^ 9;'),
        ('negative', '*p = -*p;'), ('clear', '*p = zero();'), ('fill', '*p = -1;')])
    for level in ['-O1', '-O2', '-O3', '-Os']:
        code = functions(source, level)
        for name, text in code.items():
            inside = loop(text)
            outside = text.replace(inside, '\n')
            for pattern, names in [(zeros, ('negative', 'clear')), (ones, ('fill',))]:
                assert not re.search(loads, inside) and not re.search(pattern, inside, re.M), (level, name, text)
                assert bool(re.search(pattern, outside, re.M)) == (name in names), text
    # Three functions share one of the vectors, and the objects that only
    # they read are gone.
    asm = Path('unit.s').read_text()
    assert asm.count('\t.quad ') == 2 and 'weights:' not in asm and 'table:' not in asm and 'shared:' in asm, asm

    # Two loops and a nest read one register.
    code = functions('''
static const V weights = { 1, 2, 3, 4, 5, 6, 7, 8 };
global void nest(V *p, i32 m, i32 n) {
    do { for (i32 i = n; i > 0; --i) { V a; $::_vmulf(a, *p, weights, 0); *p++ = a; } } while (--m);
}
global void row(V *p, i32 m, i32 n) {
    while (m-- > 0) { V a; $::_vmulf(a, *p, weights, 0); *p++ = a; }
    while (n-- > 0) { V a; $::_vmudh(a, *p, weights, 0); *p++ = a; }
}
''')
    assert all(len(re.findall(r'\tlqv\t[^\n]*\(\$(?:at|zero)\)', text)) == 1 for text in code.values()), code

    # Without a register to spare the load stays where it is read, as it
    # does beside a call, and another follows one. None needs a frame slot
    # for the vector.
    def crowded(live):
        return ('static const V weights = { 1, 2, 3, 4, 5, 6, 7, 8 };\n'
                'global void crowded(V *to, const V *from, i32 n) {\n' +
                ''.join(f' V x{i} = from[{i}];\n' for i in range(live)) +
                ' do {\n V a; $::_vmulf(a, x0, weights, 0);\n' +
                ''.join(f' x{i} = a ^ x{i - 1};\n' for i in range(live - 1, 0, -1)) +
                ' x0 = a;\n } while (--n != 0);\n' +
                ''.join(f' to[{i}] = x{i};\n' for i in range(live)) + '}\n')
    for live in (28, 31):
        text = functions(crowded(live))['crowded']
        assert '$sp)' not in text, text
        assert bool(re.search(loads, loop(text))) == (live == 31), text
    flags.remove('-Werror')
    code = functions('''
static const V weights = { 1, 2, 3, 4, 5, 6, 7, 8 };
global void other(V *p);
global void twice(V *p) { p[0] = p[0] * weights; p[1] = zero(); other(p); p[2] = p[2] * weights; p[3] = zero(); }
global void calls(V *p, i32 n) {''' + each % (product % 'weights' + ' other(p);'))
    for text in code.values():
        assert re.search(loads, text.split('\tjal\t')[text is code['twice']]), text
        assert not re.search(r'[ls]qv\t[^\n]*\$sp', text), text
    assert re.search(loads, loop(code['calls'])) and len(re.findall(zeros, code['twice'], re.M)) == 2, code
    # Vectors that the loop never reads give their registers to its constants
    # where the function needs a stack anyway.
    code = functions('global void resting(V *restrict to, const V *from, V *restrict p, i32 n) {\n' +
                     ''.join(f' V x{i} = from[{i}];\n' for i in range(34)) + ' do {\n' +
                     ''.join(f' p[{i}] *= (V){{ {i + 1}, {i + 3}, {7 * i + 2}, 4, 5, 6, 7, 8 }};\n' for i in range(8)) +
                     ' p += 8;\n } while (--n != 0);\n' + ''.join(f' to[{i}] = x{i};\n' for i in range(34)) + '}\n')
    assert not re.search(loads, loop(code['resting'])) and '$sp)' in code['resting'], code
    flags.append('-Werror')

    # One register of zeros serves both stores. A running sum is live
    # where the last ones read them, so that those come from DMEM.
    code = functions('''
global void both(V *p) { p[0] = zero(); p[1] = zero(); }
global V sum(in V x, in V y) {
    V r;
    $::_vmulf(r, x, y, 0);
    $::_vmacf(r, zero(), x, 8);
    $::_vmacf(r, (V)-1, y, 8);
    return r;
}
global void parts(V *to, const Half *from, i32 n) {
    V a = zero(), b = zero(), r;
    do {
        $::_ldv(a, 4, from[0]);
        $::_ldv(b, 2, from[1]);
        $::_vmulf(r, a, b, 0);
        *to++ = r;
    } while (--n != 0);
}
''')
    assert len(re.findall(zeros, code['both'], re.M)) == 1 and 'lqv' not in code['both'], code['both']
    between = code['sum'].split('\tvmulf\t')[1].split('\tvmacf\t')[1]
    assert not re.search(r'\t(mtc2|vn?xor)\t', between), code['sum']
    assert len(re.findall(zeros, code['parts'], re.M)) == 2 and '\tvor\t' not in code['parts'], code['parts']

    # A broadcast number is a lane of a vector at hand: 5 and 7 of `k`, and
    # all of the vector that is stored. Only 11 needs another load.
    code = functions('''
global void lanes(V *p) { V k = { 5, 6, 7 }; p[0] = p[0] * k + 7; p[1] = p[1] * 5 + p[0]; p[2] = p[2] - 11; }
global void whole(V *p) { p[1] = p[1] * 5; V k = 5; p[0] = k; p[2] ^= 5; }
''')
    for name, count, selectors in [('lanes', 2, {'vmudn': '0 8', 'vaddc': '0 10', 'vsubc': '10'}),
                                   ('whole', 1, {'vmudn': '0', 'vxor': '0'})]:
        text = code[name]
        assert len(re.findall(r'\tlqv\t[^\n]*\(\$(?:at|zero)\)', text)) == count, text
        for op, expect in selectors.items():
            assert sorted(re.findall(rf'\t{op}\t[^\n]*,(\d+)\n', text)) == expect.split(), text

    # Equal constants of several functions and files stand once in DMEM.
    for extra in [[], ['-fdata-sections', '-ffunction-sections']]:
        for name, body in [('one', 'x * k + y'), ('two', 'x ^ (y - k)')]:
            functions(f'global V {name}(in V x, in V y) {{ V k = {{ 4, 3, 2, 1 }}; return {body}; }}\n'
                      f'global V {name}s(in V x) {{ V k = {{ 4, 3, 2, 1 }}; return x + k; }}\n', *extra, name=name)
            run(cc, *flags, '-O2', *extra, '-c', name + '.x', '-o', name + '.o')
        assert image('one.o', 'two.o') == struct.pack('>8h', 4, 3, 2, 1, 0, 0, 0, 0), extra
    sys.exit()


# The same forms on the emulator, against lanes computed here.
def product15(a, b):
    return max(-32768, min(32767, (2 * a * b + 32768) >> 16))


def wrap(n):
    return (n + 32768) % 65536 - 32768


weights, rows = [3, -5, 32767, -32768, 11, 257, -1, 16384], [[7] * 8, [100, -100, 9, 8, -7, 6, 5, -4]]


def braces(lanes):
    return '{ ' + ', '.join(f'(i16){n}' for n in lanes) + ' }'


source = types + f'''
static const V weights = {braces(weights)};
static const struct {{ u32 tag; V row[2]; }} table = {{ 7, {{ {braces(rows[0])}, {braces(rows[1])} }} }};
global const V shared = {braces(rows[1])};
[[noinline]] static void work(V *p, V *q, i32 n) {{
    V a, b = zero(), c = zero(), s = zero();
    do {{
        $::_vmulf(a, *p, weights, 0);
        q[0] = a;
        $::_vmulf(a, *p, table.row[0], 0);
        $::_vmacf(a, zero(), shared, 0);
        $::_vmacf(a, *p, table.row[1], 0);
        q[1] = a;
        $::_ldv(b, 8, *(const Half *)p);
        $::_ldv(c, 0, *(const Half *)p);
        q[2] = b - c;
        s = s + (*p * 13 ^ 77);
        q[3] = -s ^ (s < 0);
        b = zero();
        ++p; q += 4;
    }} while (--n != 0);
}}
[[section(".text.start")]] global void run(void) {{
    work((V *)512, (V *)1024, *(i32 *)496);
    $::_break();
}}
'''
flags.remove('-Werror')
for level in ['-O0', '-O1', '-O2', '-O3', '-Os']:
    Path('run.x').write_text(source)
    run(cc, *flags, level, '-c', 'run.x', '-o', 'run.o')
    pool = image('run.o')
    assert len(pool) <= 496
    rng = random.Random(0x6408)
    for case in range(16):
        data = bytearray(rng.randbytes(4096))
        data[:len(pool)] = pool
        count = case % 6 + 1
        struct.pack_into('>i', data, 496, count)
        if case == 1:
            data[512:768] = b'\x80\0\x7f\xff' * 64
        Path('input').write_bytes(data)
        run(runner, 'imem', 'input', 'output')
        actual = Path('output').read_bytes()
        s = [0] * 8
        for i in range(count):
            x = struct.unpack_from('>8h', data, 512 + 16 * i)
            s = [wrap(t + (wrap(13 * n) ^ 77)) for t, n in zip(s, x)]
            expect = ([product15(a, b) for a, b in zip(x, weights)],
                      [max(-32768, min(32767, (2 * a * (p + q) + 32768) >> 16)) for a, p, q in zip(x, *rows)],
                      [wrap(-n) for n in x[:4]] + list(x[:4]), [wrap(-n) ^ -(n < 0) for n in s])
            got = [list(struct.unpack_from('>8h', actual, 1024 + 64 * i + 16 * j)) for j in range(4)]
            assert got == [list(e) for e in expect], (level, case, i, got, expect)
