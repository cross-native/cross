#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate a forty-value pressure kernel and an independent C reference."""
import pathlib
import sys
out = pathlib.Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)
width = 40
x = ['global volatile u32 ra_data[64];',
     '[[abi("aapcs64")]] global u32 ra_tick(in u32 x);',
     '[[abi("aapcs64")]] global u32 ra_pair(in u32 a, in u32 b);',
     '[[abi("aapcs64")]] global u32 ra_reference(in u32 seed, in u32 count);',
     '[[abi("aapcs64")]] global u32 ra_save_probe();',
     '[[abi("aapcs64")]] global u32 ra_fp_probe();',
     '[[abi("ra-fp-volatile")]] global u32 ra_fp_tick(in u32 x);',
     '[[abi("aapcs64"), noinline]] global u32 ra_pressure(in u32 seed, in u32 count) {']
x += [f'    u32 s{i} = ra_data[{i}] ^ seed;' for i in range(width)]
x += ['    for (u32 i = 0u32; i < count; i = i + 1u32) {',
      '        const u32 t = ra_tick(seed + i * 3u32);']
x += [f'        s{i} = s{i} * {i * 2 + 3}u32 + (s{(i + 1) % width} ^ t);' for i in range(width)]
x += ['    }', '    return ' + ' ^ '.join(f'(s{i} * {i + 1}u32)' for i in range(width)) + ';', '}',
      '[[noinline]] global u32 ra_rotate(in u32 count) {',
      '    u32 a = 3u32; u32 b = 7u32; u32 c = 11u32;',
      '    for (u32 i = 0u32; i < count; i = i + 1u32) {',
      '        const u32 t = a; a = b; b = c; c = t;',
      '    }', '    return a * 10000u32 + b * 100u32 + c;', '}',
      '[[abi("ra-narrow"), noinline]] global u32 ra_narrow(in u32 x) {',
      '    const u32 a = x + 3u32; const u32 b = x + 5u32;',
      '    const u32 c = x + 7u32; const u32 d = x + 11u32;',
      '    const u32 t = ra_tick(x); return (a ^ t) + b + c + d;', '}',
      '[[noinline]] global u32 ra_call_cycle(in u32 a, in u32 b) { return ra_pair(b, a); }',
      '[[abi("aapcs64"), noinline]] global u32 ra_fp_bridge(in u32 x) { return ra_fp_tick(x) + 1u32; }',
      '[[abi("aapcs64"), noinline]] global u64 ra_keep64(in u64 x) { const u64 v = x ^ 0x5a5a5a5au64; const u32 r = ra_narrow(4u32); return v + r; }',
      'global u32 test_main() {',
      '    for (u32 i = 0u32; i < 64u32; i = i + 1u32) ra_data[i] = i * 2654435761u32 + 17u32;',
      '    for (u32 i = 0u32; i < 6u32; i = i + 1u32) {',
      '        const u32 seed = ra_data[i];',
      '        if (ra_pressure(seed, i + 1u32) != ra_reference(seed, i + 1u32)) return 1u32;',
      '        const u32 r = i % 3u32;',
      '        const u32 expected = r == 0u32 ? 30711u32 : r == 1u32 ? 71103u32 : 110307u32;',
      '        if (ra_rotate(i) != expected) return 2u32;',
      '        if (ra_call_cycle(seed, i) != i * 2u32 + seed) return 3u32;',
      '    }',
      '    if (ra_narrow(4u32) != ((7u32 ^ 19u32) + 9u32 + 11u32 + 15u32)) return 4u32;',
      '    if (ra_save_probe() != 0u32) return 5u32;',
      '    if (ra_fp_probe() != 0u32) return 6u32;',
      '    const u64 wide = ((u64)ra_data[1] << 32) | (u64)ra_data[2];',
      '    if (ra_keep64(wide) != (wide ^ 0x5a5a5a5au64) + 55u64) return 7u32;',
      '    return 0u32;', '}']
(out / 'pressure.x').write_text('\n'.join(x) + '\n')
c = ['#include <stdint.h>', 'extern volatile uint32_t ra_data[64];',
     'uint32_t ra_reference(uint32_t seed, uint32_t count) {',
     f'    uint32_t s[{width}];',
     f'    for (unsigned j = 0; j < {width}; ++j) s[j] = ra_data[j] ^ seed;',
     '    for (uint32_t i = 0; i < count; ++i) {',
     '        uint32_t t = (seed + i * 3u) * 3u + 7u;',
     f'        for (unsigned j = 0; j < {width}; ++j) s[j] = s[j] * (j * 2u + 3u) + (s[(j + 1) % {width}] ^ t);',
     '    }', '    uint32_t result = 0;',
     f'    for (unsigned j = 0; j < {width}; ++j) result ^= s[j] * (j + 1u);',
     '    return result;', '}']
(out / 'reference.c').write_text('\n'.join(c) + '\n')
