# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Expand ARM DDI 0406C A7.4/A7.5 encoding families into the shipped registry.

Run with Python from the repository root. All register fragments below
use A32 positions. T32 moves the U bit and changes the major opcode.
"""
from pathlib import Path
import json

forms = []


def add(mnemonic, pattern, word, feature='neon', update=False):
    forms.append((mnemonic, pattern.split(), word, feature, update))


def both(mnemonic, pattern, word, **kwargs):
    for bank, q in [('d', 0), ('q', 64)]:
        add(mnemonic, pattern.replace('v', bank), word | q, **kwargs)


def sizes(types):
    for t in types.split():
        for i, width in enumerate([8, 16, 32, 64]):
            if t[1:] and str(width) not in t[1:].split(','):
                continue
            yield ('' if t[0] == '_' else t[0]) + str(width), i, int(t[0] == 'u')


integer = 'i8,16,32'
ordered = 's8,16,32 u8,16,32'
signed = 's8,16,32'
sat = 's16,32'

# Three registers, same length. Bit 24 distinguishes unsigned forms.
for op, code, types in [
    ('vhadd', 0x000, ordered), ('vqadd', 0x010, 's u'), ('vrhadd', 0x100, ordered),
    ('vhsub', 0x200, ordered), ('vqsub', 0x210, 's u'), ('vcgt', 0x300, ordered),
    ('vcge', 0x310, ordered), ('vshl', 0x400, 's u'), ('vqshl', 0x410, 's u'),
    ('vrshl', 0x500, 's u'), ('vqrshl', 0x510, 's u'),
    ('vmax', 0x600, ordered), ('vmin', 0x610, ordered),
    ('vabd', 0x700, ordered), ('vaba', 0x710, ordered),
    ('vadd', 0x800, 'i'), ('vtst', 0x810, '_8,16,32'),
    ('vmla', 0x900, integer), ('vmul', 0x910, integer),
    ('vsub', 0x1000800, 'i'), ('vceq', 0x1000810, integer),
    ('vmls', 0x1000900, integer), ('vmul', 0x1000910, 'p8'),
    ('vpmax', 0xa00, ordered), ('vpmin', 0xa10, ordered),
    ('vqdmulh', 0xb00, sat), ('vqrdmulh', 0x1000b00, sat),
    ('vpadd', 0xb10, integer),
]:
    for suffix, size, u in sizes(types):
        word = 0xf2000000 | u << 24 | size << 20 | code
        name = op + '.' + suffix
        if op.startswith('vp'):
            add(name, 'dd dn dm', word)
        else:
            both(name, 'vd vm vn' if op.endswith('shl') else 'vd vn vm', word,
                 update=op in ('vmla', 'vmls', 'vaba'))

for i, op in enumerate('vand vbic vorr vorn veor vbsl vbit vbif'.split()):
    both(op, 'vd vn vm', 0xf2000110 | (i & 3) << 20 | (i >> 2) << 24, update=i >= 5)

for op, word in [
    ('vadd', 0xf2000d00), ('vsub', 0xf2200d00), ('vmla', 0xf2000d10), ('vmls', 0xf2200d10),
    ('vmul', 0xf3000d10), ('vabd', 0xf3200d00), ('vceq', 0xf2000e00),
    ('vcge', 0xf3000e00), ('vcgt', 0xf3200e00), ('vacge', 0xf3000e10), ('vacgt', 0xf3200e10),
    ('vmax', 0xf2000f00), ('vmin', 0xf2200f00), ('vrecps', 0xf2000f10), ('vrsqrts', 0xf2200f10),
    ('vfma', 0xf2000c10), ('vfms', 0xf2200c10),
]:
    both(op + '.f32', 'vd vn vm', word, feature='neon-vfpv4' if op.startswith('vf') else 'neon',
         update=op in ('vmla', 'vmls', 'vfma', 'vfms'))
for name, base in [('vpadd', 0xf3000d00), ('vpmax', 0xf3000f00), ('vpmin', 0xf3200f00)]:
    add(name + '.f32', 'dd dn dm', base)

# Long, wide and narrowing operations.
for op, code, types in [
    ('vaddl', 0x000, ordered), ('vaddw', 0x100, ordered), ('vsubl', 0x200, ordered),
    ('vsubw', 0x300, ordered), ('vabal', 0x500, ordered), ('vabdl', 0x700, ordered),
    ('vmlal', 0x800, ordered), ('vqdmlal', 0x900, sat), ('vmlsl', 0xa00, ordered),
    ('vqdmlsl', 0xb00, sat), ('vmull', 0xc00, ordered), ('vqdmull', 0xd00, sat),
    ('vmull', 0xe00, 'p8'),
]:
    for suf, size, u in sizes(types):
        add(op + '.' + suf, 'qd qn dm' if op.endswith('w') else 'qd dn dm',
            0xf2800000 | size << 20 | u << 24 | code, update=op.endswith(('mlal', 'mlsl', 'abal')))
for op, code in [('vaddhn', 0x400), ('vraddhn', 0x1000400), ('vsubhn', 0x600), ('vrsubhn', 0x1000600)]:
    for i in range(3):
        add(op + '.i' + str(16 << i), 'dd qn qm', 0xf2800000 | i << 20 | code)

# Two-register miscellaneous.
for op, code, types in [
    ('vrev64', 0, '_8,16,32'), ('vrev32', 0x80, '_8,16'), ('vrev16', 0x100, '_8'),
    ('vpaddl', 0x200, ordered), ('vpadal', 0x600, ordered), ('vcls', 0x400, signed),
    ('vclz', 0x480, integer), ('vcnt', 0x500, '_8'), ('vqabs', 0x700, signed),
    ('vqneg', 0x780, signed), ('vabs', 0x10300, signed), ('vneg', 0x10380, signed),
    ('vtrn', 0x20080, '_8,16,32'), ('vzip', 0x20180, '_8,16,32'), ('vuzp', 0x20100, '_8,16,32'),
]:
    for suf, size, u in sizes(types):
        word = 0xf3b00000 | size << 18 | u << 7 | code
        update = op in ('vzip', 'vuzp', 'vtrn', 'vpadal')
        if op in ('vzip', 'vuzp') and size == 2:
            add(op + '.' + suf, 'qd qm', word | 64, update=True)
        else:
            both(op + '.' + suf, 'vd vm', word, update=update)
both('vmvn', 'vd vm', 0xf3b00580)
both('vswp', 'vd vm', 0xf3b20000, update=True)
for i, op in enumerate(['vcgt', 'vcge', 'vceq', 'vcle', 'vclt']):
    for suf, size, _ in sizes((integer if i == 2 else signed) + ' f32'):
        both(op + '.' + suf, 'vd vm zero', 0xf3b10000 | size << 18 | i << 7 | (0x400 if suf == 'f32' else 0))
for name, code in [('vabs.f32', 0x90700), ('vneg.f32', 0x90780), ('vrecpe.u32', 0xb0400),
                   ('vrsqrte.u32', 0xb0480), ('vrecpe.f32', 0xb0500), ('vrsqrte.f32', 0xb0580),
                   ('vcvt.f32.s32', 0xb0600), ('vcvt.f32.u32', 0xb0680),
                   ('vcvt.s32.f32', 0xb0700), ('vcvt.u32.f32', 0xb0780)]:
    both(name, 'vd vm', 0xf3b00000 | code)
for i in range(3):
    for op, code in [('vmovn.i', 0), ('vqmovun.s', 64), ('vqmovn.s', 128), ('vqmovn.u', 192)]:
        add(op + str(16 << i), 'dd qm', 0xf3b20200 | i << 18 | code)
add('vcvt.f16.f32', 'dd qm', 0xf3b60600, 'neon-fp16')
add('vcvt.f32.f16', 'qd dm', 0xf3b60700, 'neon-fp16')

# Two registers and a shift. The right shift amount is complemented.
for op, code, types in [('vshr', 0, 's u'), ('vsra', 1, 's u'), ('vrshr', 2, 's u'),
                        ('vrsra', 3, 's u'), ('vsri', 4, '_'), ('vshl', 5, 'i'), ('vsli', 5, '_'),
                        ('vqshlu', 6, 's'), ('vqshl', 7, 's u')]:
    for suf, size, u in sizes(types):
        left = code >= 5
        width = 8 << size
        word = 0xf2800010 | (u or op in ('vsri', 'vsli', 'vqshlu')) << 24 | code << 8
        word |= width << 16 if width < 64 else 128
        both(op + '.' + suf, 'vd vm ' + ('left' if left else 'right'), word,
             update=op in ('vsli', 'vsri', 'vsra', 'vrsra'))
for i in range(3):
    base = 0xf2800010 | (8 << i) << 16
    for op, code in [('vshrn.i', 0x800), ('vrshrn.i', 0x840), ('vqshrn.s', 0x900),
                     ('vqshrn.u', 0x1000900), ('vqshrun.s', 0x1000800), ('vqrshrn.s', 0x940),
                     ('vqrshrn.u', 0x1000940), ('vqrshrun.s', 0x1000840)]:
        add(op + str(16 << i), 'dd qm right', base | code)
    for u, kind in enumerate('su'):
        add('vmovl.' + kind + str(8 << i), 'qd dm', base | 0xa00 | u << 24)
        add('vshll.' + kind + str(8 << i), 'qd dm left', base | 0xa00 | u << 24)
    add('vshll.i' + str(8 << i), 'qd dm full', 0xf3b20300 | i << 18)
for u, kind in enumerate('su'):
    for i, suffix in enumerate(['f32.' + kind + '32', kind + '32.f32']):
        both('vcvt.' + suffix, 'vd vm right', 0xf2a00e10 | i << 8 | u << 24)

# Scalar multiply encodes a low-bank D register and lane in the M field.
for op, code, kinds in [('vmla', 0, 'if'), ('vmls', 4, 'if'), ('vmul', 8, 'if'),
                        ('vqdmulh', 12, 's'), ('vqrdmulh', 13, 's')]:
    for kind in kinds:
        for i in ([2] if kind == 'f' else [1, 2]):
            for q in [0, 1]:
                add(op + '.' + kind + str(8 << i), ('qd qn ' if q else 'dd dn ') + 'scalar' + str(8 << i),
                    0xf2800040 | q << 24 | i << 20 | (code + (kind == 'f')) << 8, update=code in (0, 4))
for op, code in [('vmlal', 2), ('vmlsl', 6), ('vmull', 10)]:
    for i in [1, 2]:
        for kind in 'suq':
            name = 'vqd' + op[1:] if kind == 'q' else op
            add(name + '.' + ('u' if kind == 'u' else 's') + str(8 << i), 'qd dn scalar' + str(8 << i),
                0xf2800040 | (kind == 'u') << 24 | i << 20 | (code + (kind == 'q')) << 8, update=code != 10)

# Extract, table lookups, lane and core transfers, immediate forms.
both('vext.8', 'vd vn vm index', 0xf2b00000)
for op in ('vtbl', 'vtbx'):
    add(op + '.8', 'dd table dm', 0xf3b00800 | (op == 'vtbx') << 6, update=op == 'vtbx')
for i, width in enumerate(['8', '16', '32']):
    both('vdup.' + width, 'vd lane', 0xf3b00c00 | 1 << (16+i))
    base = 0xee800b10 | [1 << 22, 1 << 5, 0][i]
    add('vdup.' + width, 'dn rt', base)
    add('vdup.' + width, 'qn rt', base | 1 << 21)
    if i == 2:
        continue
    code = base & ~(1 << 23)
    add('vmov.' + width, 'lane rt', code, update=True)
    for u, kind in enumerate('su'):
        add('vmov.' + kind + width, 'rt lane', code | u << 23 | 1 << 20)
for name in ['vmov.i8', 'vmov.i16', 'vmov.i32', 'vmov.i64', 'vmvn.i16', 'vmvn.i32',
             'vorr.i16', 'vorr.i32', 'vbic.i16', 'vbic.i32']:
    both(name, 'vd const', 0xf2800010, update=name.startswith(('vorr', 'vbic')))
both('vmov.f32', 'vd float', 0xf2800f10)
for n in range(1, 5):
    for width in ([8, 16, 32, 64] if n == 1 else [8, 16, 32]):
        for load in [False, True]:
            add(('vld' if load else 'vst') + str(n) + '.' + str(width), 'struct', 0xf4000000 | load << 21)
for op, word in [('vfma', 0xeea00a00), ('vfms', 0xeea00a40), ('vfnma', 0xee900a40), ('vfnms', 0xee900a00)]:
    for i, bank in enumerate(['s', 'd']):
        add(op + ('.f64' if i else '.f32'), [ 'sd sn sm', 'dd dn dm'][i], word | i << 8, 'neon-vfpv4', True)
for op, word in [('vcvtb.f16.f32', 0xeeb30a40), ('vcvtt.f16.f32', 0xeeb30ac0),
                 ('vcvtb.f32.f16', 0xeeb20a40), ('vcvtt.f32.f16', 0xeeb20ac0)]:
    add(op, 'sd sm', word, 'neon-fp16', '.f16.f32' in op)


def encoding(op, args, word, feature, update, thumb):
    fields = {}
    core = word >> 28 == 14

    def field(start, count, name, low=0):
        nonlocal word
        mask = ((1 << count) - 1) << start
        assert not word & mask, (op, args, hex(word), name, start)
        fields[start + count - 1] = (count, name + (f'[{low}]' if count == 1 else f'[{low+count-1}:{low}]'))

    if thumb:
        if word >> 25 == 0x79:
            word = 0xef000000 | ((word >> 24) & 1) << 28 | (word & 0xffffff)
        elif word >> 24 == 0xf4:
            word ^= 0x0d000000
    else:
        word &= 0xfffffff
        fields[31] = (4, 'cc:4')
    operands = ['cc:' + ('itcond' if thumb else 'cond' if core else 'uncond')]
    reads, writes = [], []

    def register(kind, part, name):
        hi, lo = {'d': (22, 12), 'n': (7, 16), 'm': (5, 0)}[part]
        field(hi, 1, name, {'q': 3, 's': 0, 'd': 4}[kind])
        field(lo + (kind == 'q'), 3 if kind == 'q' else 4, name, int(kind == 's'))

    for i, arg in enumerate(args):
        name = 'op' + str(i)
        ty = arg
        if len(arg) == 2 and arg[0] in 'dqs':
            ty = arg[0] + 'reg'
            register(*arg, name)

        elif arg == 'rt':
            ty = 'gpr'
            field(12, 4, name)
        elif arg == 'lane':
            ty = 'vlane'
            size = int(op[-2:]) if op[-2:].isdigit() else 8
            ty += str(size)
            if core:
                register('d', 'n', name)
                field(21, 1, name, 7 if size == 8 else 6)
                field(5 if size == 8 else 6, 2 if size == 8 else 1, name, 5)
            else:
                register('d', 'm', name)
                shift = size.bit_length() - 4
                field(17 + shift, 3 - shift, name, 5)
        elif arg == 'table':
            ty = 'vtable'
            register('d', 'n', name)
            field(8, 2, name, 5)
        elif arg == 'struct':
            ty = 'vstruct'
            field(22, 2, name, 20)
            field(0, 20, name)
        elif arg in ['scalar16', 'scalar32']:
            register('d', 'm', name)
        elif arg in ['left', 'right']:
            ty = 'v' + arg
            width = int(op[-2:]) if op[-2:].isdigit() else 8
            if 'shrn' in op or 'shrun' in op:
                width //= 2
            ty += str(width)
            field(16, width.bit_length() - 1, name)
        elif arg == 'full':
            ty = 'vfull'
        elif arg == 'index':
            ty = 'vindex' + args[0][0]
            field(8, 3 if ty == 'vindexd' else 4, name)
        elif arg in ('const', 'float'):
            ty = 'vconst' if arg == 'const' else 'vimm'
            field(28 if thumb else 24, 1, name, 7)
            field(16, 3, name, 4)
            field(0, 4, name)
            if arg == 'const':
                field(8, 4, name, 8)
                field(5, 1, name, 12)
        operands.append(name + ':' + ty)
        if arg in ('lane', 'table', 'scalar16', 'scalar32'):
            name = 'registers'
        if arg == 'struct':
            reads += ['registers', 'memory'] if op.startswith('vld') else ['registers']
            writes += ['registers'] if op.startswith('vld') else ['memory', 'registers']
        else:
            if i == 0 or op.split('.')[0] in ('vzip', 'vuzp', 'vtrn', 'vswp'):
                writes.append(name)
            if (i or update) and arg not in ('zero', 'index', 'float', 'const', 'left', 'right', 'full'):
                reads.append(name)
    if core or thumb:
        reads.append('apsr')
    if op.startswith('vq') or '.f' in op:
        reads.append('fpscr')
        writes.append('fpscr')
    parts = []
    bit = 31
    while bit >= 0:
        if bit in fields:
            n, text = fields[bit]
            parts.append(text)
            bit -= n
        else:
            end = max([i for i in fields if i < bit], default=-1)
            parts.append(f'{word:032b}'[31-bit:31-end])
            bit = end
    return operands, ' '.join(parts), reads, writes


def generate():
    yield '# ARMv7-A Advanced SIMD. Generated by src/target/arm/generate_neon.py.'
    for thumb in [False, True]:
        for op, args, word, feature, update in forms:
            operands, bits, reads, writes = encoding(op, args, word, feature, update, thumb)
            key = op + ('/t32/' if thumb else '/') + 'neon-' + '-'.join(args)
            yield f'\ninstruction "{key}" {{'
            yield '    architecture = "arm";'
            if thumb:
                yield '    isa_mode = "thumb";'
            yield f'    mnemonic = "{op}";'
            yield f'    operands = {json.dumps(operands)};'
            yield f'    encoding = "{bits}";'
            features = [feature]
            if thumb and feature == 'neon-vfpv4' and args[0] == 'dd' and op.endswith('.f64'):
                features.append('fpv5-d16')
            if thumb and feature in ('neon-vfpv4', 'neon-fp16') and args[0] == 'sd':
                features.extend(['fpv4-sp-d16', 'fpv5-sp-d16', 'fpv5-d16'])
            yield f'    features = {json.dumps(features)};'
            if reads:
                yield f'    reads = {json.dumps(reads)};'
            yield f'    writes = {json.dumps(writes)};'
            yield '    builtin = false;'
            yield '}'


if __name__ == '__main__':
    Path('model/arm_neon.xm').write_text('\n'.join(generate()) + '\n')
