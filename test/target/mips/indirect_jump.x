// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Keep all four accumulators live at each dispatch. Under pressure
// the jump itself can be the only user of a spilled label.
[[noinline, abi("o32")]] global u32 interpret(u32 a, u32 b, u32 c) {
    static const label routes[4] = {zero, one, two, three};
    u32 steps = (a & 31u32) + 1u32;
    u32 x = a, y = a + b, z = a + 2u32 * b, w = a + 3u32 * b;
    goto routes[c % 4u32];
zero:
    x ^= a > b ? y : c;
    a += x;
    b ^= (a + c) * 109u32;
    if (--steps == 0) goto done;
    goto routes[(b ^ y) % 4u32];
one:
    y ^= a > b ? x : c;
    a += y;
    b ^= (a + c) * 6u32;
    if (--steps == 0) goto done;
    goto routes[(b ^ x) % 4u32];
two:
    z ^= a > b ? x : c;
    a += z;
    b ^= (a + c) * 36u32;
    if (--steps == 0) goto done;
    goto routes[(b ^ x) % 4u32];
three:
    w ^= a > b ? x : c;
    a += w;
    b ^= (a + c) * 119u32;
    if (--steps == 0) goto done;
    goto routes[(b ^ x) % 4u32];
done:
    return b + x + y + z + w;
}

global i32 test_entry() {
    if (interpret(31, 5, 0) != 29667u32) return 1;
    if (interpret(31, 6, 1) != 15776u32) return 2;
    if (interpret(31, 7, 2) != 37907u32) return 3;
    if (interpret(31, 8, 3) != 33949u32) return 4;
    return 0;
}
