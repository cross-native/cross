# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare random vector programs with a scalar model on a standalone RSP.

Sums, flags, plain operators, calls and transfers in parts compete for the
accumulator, the flags, the registers and one small memory. Each program
runs at several levels on several contents of that memory."""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import random
import struct
import subprocess
import sys

cc, _, ld, layout, mode = sys.argv[1:6]
here = Path(__file__).resolve().parent
runner = os.getenv('CROSS_RSP_RUNNER')
if mode == 'execute' and not runner:
    sys.exit(77)

fraction, whole = ({'vmulf': 0, 'vmulu': 1}, {'vmudl': 4, 'vmudm': 5, 'vmudn': 6, 'vmudh': 7})
add_fraction, add_whole = ({'vmacf': 8, 'vmacu': 9}, {'vmadl': 12, 'vmadm': 13, 'vmadn': 14, 'vmadh': 15})
sums = {'vadd': 16, 'vsub': 17, 'vabs': 19, 'vaddc': 20, 'vsubc': 21}
tests = {'vlt': 32, 'veq': 33, 'vne': 34, 'vge': 35, 'vcl': 36, 'vch': 37, 'vcr': 38, 'vmrg': 39}
logic = {'vand': 40, 'vnand': 41, 'vor': 42, 'vnor': 43, 'vxor': 44, 'vnxor': 45}
functions = {**fraction, **whole, **add_fraction, **add_whole, **sums, **tests, **logic}

# Parameters, the first vectors, memory that loads and stores share, and
# the final state. Constants lie below, the stack above.
PARAMETERS, VECTORS, SHARED, RESULT, STACK = 256, 320, 1024, 2112, 2816

cross_types = '''typedef i16 V [[ext_vector_type(8)]];
typedef i32 Wide [[ext_vector_type(8)]];
typedef V Loose [[aligned(1)]];
typedef u32 Word [[may_alias]];
typedef u16 Half [[may_alias]];
''' + ''.join(f'typedef struct B{n} [[packed, may_alias]] {{ u8 x[{n}]; }} B{n};\n' for n in (2, 4, 8))
model_types = '#include "rsp_vector.h"\ntypedef uint32_t u32;\n'

# Both spellings of an operation on whole vectors.
plain = [
    ('{a} + {b}', 'x + y'), ('{a} - {b}', 'x - y'), ('{a} * {b}', 'x * y'), ('{a} ^ {b}', 'x ^ y'),
    ('~{a} | {b}', '~x | y'), ('{a} < {b} ? {a} : {b}', 'x < y ? x : y'), ('(V)({a} == {b})', '-(x == y)'),
    ('{a} < 0 ? -{a} : {a}', 'x < 0 ? -x : x'), ('(V)(((Wide){a} * (Wide){b}) >> 16)', '(x * y) >> 16'),
    ('{a} << 3', 'x * 8'), ('{a} >> 5', 'x >> 5'), ('{a} + (i16){w}', 'x + (int){w}'), ('{a}', 'x'),
]


class Program:
    def __init__(self, seed):
        self.rng = rng = random.Random(seed)
        self.cross, self.model = [], []
        self.variables = [f'a{i}' for i in range(rng.choice([4, 12, 20, 28, 32]))]
        self.words = [f'w{i}' for i in range(rng.choice([2, 6, 12]))]
        self.local, self.local_words, self.names = [], [], 0
        # How often a sum is disturbed, a transfer covers a part of a
        # vector, plain operators appear, and a value is a recent one.
        self.noise = rng.choice([0, .05, .2])
        self.parts = rng.choice([.1, .4, .7])
        self.plain = rng.choice([0, .1, .4])
        self.recent = rng.choice([.5, .8])
        self.calls = rng.random() < .2
        # Loops with one pointer into the shared memory, or with two that
        # are restrict and have 26 vectors each.
        self.apart = rng.random() < .3
        self.pointers, self.window = (['p', 'q'], 10) if self.apart else (['p'], 20)

    def add(self, cross, model):
        self.cross.append(cross)
        self.model.append(model)

    def name(self, kind):
        self.names += 1
        return f'{kind}{self.names}'

    def value(self):
        recent = self.local and self.rng.random() < self.recent
        return self.rng.choice(self.local[-8:] if recent else self.variables)

    def word(self):
        recent = self.local_words and self.rng.random() < self.recent
        return self.rng.choice(self.local_words[-6:] if recent else self.words)

    def define(self, cross, model):
        """Set a variable or a new local with the result of `cross`, which
        names it {r}."""
        if self.rng.random() < .3:
            r = self.rng.choice(self.variables)
            self.add(cross.format(r=r), model.format(r=r, old=r))
        else:
            r = self.name('t')
            self.add(f'V {r}; ' + cross.format(r=r), f'V {r} = {{{{0}}}}; ' + model.format(r=r, old=r))
            self.local.append(r)
        return r

    def define_word(self, cross, model):
        w = self.name('n')
        self.add(f'u32 {w}; ' + cross.format(w=w), f'u32 {w}; ' + model.format(w=w))
        self.local_words.append(w)

    def operation(self, table):
        op = self.rng.choice(list(table))
        a, b, e = self.value(), self.value(), self.rng.choice([0, 0, *range(2, 16)])
        self.define(f'$::_{op}({{r}}, {a}, {b}, {e});', f'{{r}} = operate({functions[op]}, {{old}}, {a}, {b}, {e}, 0);')

    def sum(self):
        rng = self.rng
        first, rest = rng.choice([(fraction, add_fraction), (whole, add_whole)])
        self.operation(first)
        for _ in range(rng.choice([0, 1, 2, 3, 6])):
            if rng.random() < self.noise:
                self.operation({**logic, **tests, **sums})
            if rng.random() < .35:
                self.other()
            self.operation(rest)
        for e in rng.sample([8, 9, 10], rng.choice([0, 0, 1, 2])):
            self.define(f'$::_vsar({{r}}, {e});', f'{{r}} = slice({e});')

    def compare(self):
        first, second = self.rng.choice([('vaddc', 'vadd'), ('vsubc', 'vsub'), ('vsubc', 'vlt'), ('vlt', 'vmrg'),
                                         ('vch', 'vcl'), ('vcr', 'vmrg'), ('vge', 'vmrg')])
        self.operation([first])
        if self.rng.random() < .4:
            self.other()
        self.operation([second])

    def address(self, align, size):
        """An address in the shared memory: at a pointer of the loop or
        anywhere, but not where the pointers are restrict."""
        if self.rng.random() < .5:
            p, at = self.rng.choice(self.pointers), self.rng.randrange(0, 16*self.window - size, align)
            return f'(uptr){p} + {at}', f'{p} + {at}'
        first, mask = (SHARED + 832, 127) if self.apart else (SHARED, 1023)
        text = f'({self.word()} & {mask & -align}) + {first}'
        return text, text

    def load(self):
        rng = self.rng
        if rng.random() >= self.parts:
            p, at = rng.choice(self.pointers), rng.randrange(self.window)
            self.define(f'{{r}} = {p}[{at}];', f'{{r}} = vector({p} + {16*at});')
        elif rng.random() < .3:
            # Two halves, of which the second may come much later.
            t = self.name('t')
            for i, at in enumerate(rng.sample([0, 8], 2)):
                x, c = self.address(1, 8)
                self.add(('' if i else f'V {t}; ') + f'$::_ldv({t}, {at}, *(const B8 *)({x}));',
                         ('' if i else f'V {t} = {{{{0}}}}; ') + f'load(&{t}, {at}, {c}, 8);')
                if rng.random() < .5:
                    self.other()
            self.local.append(t)
        elif rng.random() < .2:
            r, (x, c) = self.value(), self.address(1, 16)
            self.add(f'$::_lqv({r}, 0, *(const Loose *)({x}));', f'load(&{r}, 0, {c}, 16 - (({c}) & 15));')
        else:
            r, (op, size) = self.value(), rng.choice([('lsv', 2), ('llv', 4), ('ldv', 8)])
            at, (x, c) = rng.randrange(17 - size), self.address(1, size)
            self.add(f'$::_{op}({r}, {at}, *(const B{size} *)({x}));', f'load(&{r}, {at}, {c}, {size});')

    def store(self):
        rng, r = self.rng, self.value()
        if rng.random() >= self.parts:
            p, at = rng.choice(self.pointers), rng.randrange(self.window)
            self.add(f'{p}[{at}] = {r};', f'put_vector({p} + {16*at}, {r});')
        else:
            op, size = rng.choice([('ssv', 2), ('slv', 4), ('sdv', 8)])
            at, (x, c) = rng.randrange(17 - size), self.address(1, size)
            self.add(f'$::_{op}({r}, {at}, *(B{size} *)({x}));', f'save({r}, {at}, {c}, {size});')

    def scalar(self):
        rng, kind = self.rng, self.rng.randrange(7)
        lane, number, a, b = rng.randrange(8), rng.randrange(3), self.word(), self.word()
        if kind == 0:
            x, c = self.address(2, 2)
            self.define_word(f'{{w}} = *(const Half *)({x});', f'{{w}} = half({c});')
        elif kind == 1:
            x, c = self.address(4, 4)
            self.add(f'*(Word *)({x}) = {a};', f'store({c}, {a});')
        elif kind == 2:
            r = self.value()
            self.define_word(f'$::_mfc2({{w}}, {r}, {2*lane});', f'{{w}} = {r}.x[{lane}];')
        elif kind == 3:
            r = self.value()
            self.add(f'$::_mtc2({a}, {r}, {2*lane});', f'{r}.x[{lane}] = sign16({a});')
        elif kind == 4 and rng.random() < .3:
            self.define_word(f'$::_cfc2({{w}}, {number}); {{w}} = (u16){{w}};', f'{{w}} = flags({number});')
        elif kind == 5 and rng.random() < .3:
            self.add(f'$::_ctc2({a}, {number});', f'set_flags({a}, {number});')
        else:
            text = rng.choice([f'{a} + {b}', f'{a} ^ {b} << 3', f'{a} - {b}', f'{a} >> {number + 1}'])
            self.define_word(f'{{w}} = {text};', f'{{w}} = {text};')

    def other(self):
        kind = self.rng.random()
        if kind < self.plain:
            a, b, w = self.value(), self.value(), self.word()
            cross, model = (text.format(a=a, b=b, w=w) for text in self.rng.choice(plain))
            self.define(f'{{r}} = {cross};', f'for (int i = 0; i < 8; i++) {{{{ int x = {a}.x[i], y = {b}.x[i]; (void)y; '
                                             f'tmp.x[i] = sign16({model}); }}}} {{r}} = tmp;')
        elif kind < .6:
            self.load()
        elif kind < .8:
            self.store()
        else:
            self.scalar()

    def call(self):
        """A private function, whose flags and accumulator nothing reads."""
        a, b, w = self.value(), self.value(), self.word()
        clear = ' '.join(f'$::_ctc2({w}, {i});' for i in range(3)), ' '.join(f'set_flags({w}, {i});' for i in range(3))
        self.define(f'{{r}} = helper({a}, {b}, {w}); {clear[0]} $::_vmudh({{r}}, {{r}}, {{r}}, 0);',
                    f'{{r}} = helper({a}, {b}, {w}); {clear[1]} {{r}} = operate(7, {{r}}, {{r}}, {{r}}, 0, 0);')

    def statement(self):
        kind = self.rng.random()
        if kind < .4:
            self.sum()
        elif kind < .5:
            self.compare()
        elif kind < .55:
            self.operation({**logic, **sums})
        elif kind < .6:
            self.add(f'if ({self.word()} & 2) {{', f'if ({self.word()} & 2) {{')
            self.model[-1] = self.cross[-1]
            scope = len(self.local), len(self.local_words)
            self.operation(functions)
            self.other()
            del self.local[scope[0]:], self.local_words[scope[1]:]
            self.add('}', '}')
        elif kind < .65 and self.calls:
            self.call()
        else:
            self.other()

    def text(self):
        rng = self.rng
        for i, a in enumerate(self.variables):
            self.add(f'V {a} = ((const V *){VECTORS})[{i}];', f'V {a} = vector({VECTORS + 16*i});')
        for i, w in enumerate(self.words):
            self.add(f'u32 {w} = ((const u32 *){PARAMETERS})[{i}];', f'u32 {w} = word({PARAMETERS + 4*i});')
        for i in range(3):
            self.add(f'$::_ctc2(w0, {i});', f'set_flags(w0, {i});')
        self.operation(whole)
        for i in range(rng.choice([1, 1, 2])):
            n, step = PARAMETERS + 60, {p: rng.randrange(3) for p in self.pointers}
            self.add(f'{{ u32 n = (*(const u32 *){n} >> {3*i} & 7) + 1;', f'{{ u32 n = (word({n}) >> {3*i} & 7) + 1;')
            for p in self.pointers:
                at = rng.randrange(17 - 8*step[p] if self.apart else 28)
                first = SHARED + 416*(p == 'q') + 16*at
                self.add(f'V *{p} = {p}0 + {at};' if self.apart else f'V *{p} = (V *){first};', f'u32 {p} = {first};')
            self.add('do {', 'do {')
            self.local, self.local_words = [], []
            end = len(self.cross) + rng.choice([6, 20, 45, 70])
            while len(self.cross) < end:
                self.statement()
            for p in self.pointers:
                self.add(f'{p} += {step[p]};', f'{p} += {16*step[p]};')
            self.add('} while (--n != 0); }', '} while (--n != 0); }')
            self.local, self.local_words = [], []
        # A part of the state, so that some of the work is dead.
        for i in range(3):
            if rng.random() < .6:
                self.add(f'u32 f{i}; $::_cfc2(f{i}, {i}); ((u32 *){RESULT})[{i}] = (u16)f{i};',
                         f'store({RESULT + 4*i}, flags({i}));')
                self.add(f'V s{i}; $::_vsar(s{i}, {8 + i}); ((V *){RESULT})[{1 + i}] = s{i};',
                         f'put_vector({RESULT + 16 + 16*i}, slice({8 + i}));')
        for i, a in enumerate(self.variables):
            if rng.random() < .6:
                self.add(f'((V *){RESULT})[{4 + i}] = {a};', f'put_vector({RESULT + 64 + 16*i}, {a});')
        body = self.cross, self.model
        inline = rng.choice(['', '[[noinline]] '])
        self.cross, self.model, self.variables, self.words, self.local = [], [], ['a', 'b'], ['w'], []
        self.noise = self.parts = 0
        for i in range(3):
            self.add(f'$::_ctc2(w, {i});', f'set_flags(w, {i});')
        self.operation(whole)
        for _ in range(4):
            self.operation({**add_whole, **logic, **sums, **tests})
        self.add('return ' + self.local[-1] + ';' if self.local else 'return b;', '')
        self.model[-1] = self.cross[-1]
        helper = '(V a, V b, u32 w) {\n' + '\n'.join(self.cross) + '\n}\n', '(V a, V b, u32 w) {\n' + '\n'.join(self.model) + '\n}\n'
        if not self.calls:
            helper = None
        cross = '\n'.join(body[0]) + '\n', ''
        if self.apart:
            cross = (f'body((V *){SHARED}, (V *){SHARED + 416});\n',
                     inline + 'static void body(V *restrict p0, V *restrict q0) {\n' + cross[0] + '}\n')
        return (cross_types + ('[[noinline]] static V helper' + helper[0] if helper else '') + cross[1] +
                '[[section(".text.start")]] global void run() {\n' + cross[0] + '$::_break();\n}\n',
                model_types + ('static V helper' + helper[1] if helper else '') +
                'int main(void) {\nV tmp;\nif (fread(d, 1, sizeof d, stdin) != sizeof d) return 1;\n' +
                '\n'.join(body[1]) + '\n(void)tmp;\nreturn fwrite(d, 1, sizeof d, stdout) != sizeof d;\n}\n')


def run(*args, cwd, **more):
    result = subprocess.run([str(a) for a in args], cwd=cwd, capture_output=True, timeout=120, **more)
    assert result.returncode == 0, (args, result.stderr.decode(errors='replace')[:2000])
    return result.stdout


def memories(rng):
    yield bytearray(rng.randbytes(4096))
    edges = bytearray(rng.randbytes(4096))
    for at in range(VECTORS, 2048, 2):
        edges[at:at+2] = rng.choice([b'\0\0', b'\0\1', b'\xff\xff', b'\x7f\xff', b'\x80\0', b'\x80\1'])
    yield edges
    small = bytearray(rng.randbytes(4096))
    for at in range(VECTORS, 2048, 2):
        struct.pack_into('>h', small, at, rng.randrange(-300, 300))
    yield small


def check(seed):
    place = Path(f'random-{seed}')
    place.mkdir(exist_ok=True)
    cross, model = Program(seed).text()
    (place / 'unit.x').write_text(cross)
    rng = random.Random(~seed)
    inputs = list(memories(rng))
    if mode == 'execute':
        (place / 'model.c').write_text(model)
        run(os.environ.get('HOST_CC', 'cc'), '-w', '-O0', '-fwrapv', '-I', here, 'model.c', '-o', 'model', cwd=place)
        expected = [run('./model', cwd=place, input=bytes(data)) for data in inputs]
    for level in ('-O2', rng.choice(['-O0', '-Og', '-O1', '-O3', '-Os', '-O2 -fno-schedule-insns'])):
        run(cc, '-mprofile=n64-rsp', *level.split(), '-fcheck-machine-writes', '-c', 'unit.x', '-o', 'unit.o', cwd=place)
        if mode != 'execute':
            continue
        try:
            run(ld, '-T', layout, '-o', 'imem=imem', '-o', 'dmem=dmem', 'unit.o', cwd=place)
        except AssertionError as error:
            if 'exceeds' in str(error):
                continue
            raise
        pool = (place / 'dmem').read_bytes()
        assert len(pool) <= PARAMETERS, (seed, len(pool))
        for i, (data, want) in enumerate(zip(inputs, expected)):
            data[:len(pool)] = pool
            (place / 'input').write_bytes(data)
            run(runner, 'imem', 'input', 'output', cwd=place)
            got = (place / 'output').read_bytes()
            for at in range(PARAMETERS, STACK):
                assert got[at] == want[at], (seed, level, i, at, got[at:at+16].hex(), want[at:at+16].hex())


count = int(os.getenv('CROSS_RSP_PROGRAMS', '40'))
first = int(os.getenv('CROSS_RSP_SEED', '1'))
with ThreadPoolExecutor(4) as pool:
    for _ in pool.map(check, range(first, first + count)):
        pass
print(count, 'programs')
