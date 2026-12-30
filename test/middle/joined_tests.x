// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// `&` and `|` compute both comparisons, but the branch needs neither as an integer.
[[noinline, runtime_only]] global u32 both(u32 a, u32 b, u32 c, u32 d) { return (a > b) & (c > d) ? 5u32 : a; }
[[noinline, runtime_only]] global u32 either(u32 a, u32 b, u32 c, u32 d) { return (a > b) | (c > d) ? 5u32 : a; }
[[noinline, runtime_only]] global u32 neither(u32 a, u32 b, u32 c, u32 d) { return !((a > b) | (c > d)) ? 5u32 : a; }
[[noinline, runtime_only]] global u32 three(u32 a, u32 b, u32 c, u32 d) { return (a > b) & (c > d) & (a != d) ? 5u32 : a; }
[[noinline, runtime_only]] global u32 named(u32 a, u32 b, u32 c, u32 d) {
    const bool first = a > b, second = c > d;
    const i32 mode = (i32)first & (i32)second;
    return mode == 1 ? 5u32 : a;
}
// Exactly one holds.
[[noinline, runtime_only]] global u32 differ(u32 a, u32 b, u32 c, u32 d) { return (a > b) ^ (c > d) ? 5u32 : a; }
[[noinline, runtime_only]] global u32 value(u32 a, u32 b, u32 c, u32 d) { return (u32)((a > b) & (c > d)); }
[[noinline, runtime_only]] global u32 union_value(u32 a, u32 b, u32 c, u32 d) { return (u32)((a > b) | (c > d)); }
// Never 2; both read the same bit.
[[noinline, runtime_only]] global u32 impossible(u32 a, u32 b, u32 c, u32 d) { return ((a > b) & (c > d)) == 2 ? 5u32 : a; }
// The loops do not change LIMIT or MODE, so their tests take branches of their own.
[[noinline, runtime_only]] global u32 fixed_part(u32* p, u32* q, u32 count, u32 limit) {
    for (u32 i = 0; i < count; i++)
        if ((limit > 0) & (p[i] == q[i])) return i;
    return count;
}
[[noinline, runtime_only]] global u32 inner_part(u32* p, u32* q, u32 count, u32 mode) {
    for (u32 i = 0; i < count; i++)
        if ((p[i] == q[i]) | (((mode & 0x20000) != 0) & (p[i] > 5))) return i;
    return count;
}
[[noinline, runtime_only]] global u32 ending(u32* p, u32* q, u32 count, u32 limit) {
    u32 i = 0, sum = 0;
    do sum = sum * 3 + p[i++]; while ((i < count) & (limit != 7));
    return sum + q[0];
}
// The conversion has a second reader.
[[noinline, runtime_only]] global u32 shared(u32 a, u32 b, u32 c, u32 d) {
    const u32 mode = (u32)(a > b) & (u32)(c > d);
    if (mode != 0) return mode + d;
    return a;
}

i32 loops() {
    u32 p[] = { 3, 1, 4, 1, 5, 9, 2, 6 }, q[] = { 2, 7, 1, 8, 2, 8, 2, 8 };
    if (fixed_part(p, q, 8, 1) != 6 || fixed_part(p, q, 8, 0) != 8 || fixed_part(p, q, 6, 1) != 6) return 21;
    if (inner_part(p, q, 8, 0x20000) != 5 || inner_part(p, q, 8, 0x10000) != 6 || inner_part(p, q, 5, 0x20000) != 5) return 22;
    if (ending(p, q, 3, 1) != 36 || ending(p, q, 3, 7) != 5) return 23;
    return 0;
}

global i32 test_main() {
    const u32 values[] = { 0, 1, 2, 0x7fffffff, 0x80000000, 0xffffffff };
    const u32 count = sizeof(values) / sizeof(values[0]);
    for (u32 i = 0; i < count; i++)
        for (u32 j = 0; j < count; j++)
            for (u32 k = 0; k < count; k++)
                for (u32 l = 0; l < count; l++) {
                    const u32 a = values[i], b = values[j], c = values[k], d = values[l];
                    const u32 first = i > j ? 1u32 : 0u32, second = k > l ? 1u32 : 0u32;
                    if (both(a, b, c, d) != (first + second == 2u32 ? 5u32 : a)) return 1;
                    if (either(a, b, c, d) != (first + second != 0u32 ? 5u32 : a)) return 2;
                    if (neither(a, b, c, d) != (first + second == 0u32 ? 5u32 : a)) return 3;
                    if (three(a, b, c, d) != (first + second == 2u32 && i != l ? 5u32 : a)) return 4;
                    if (named(a, b, c, d) != (first + second == 2u32 ? 5u32 : a)) return 5;
                    if (differ(a, b, c, d) != (first + second == 1u32 ? 5u32 : a)) return 6;
                    if (value(a, b, c, d) != (first + second == 2u32 ? 1u32 : 0u32)) return 7;
                    if (union_value(a, b, c, d) != (first + second != 0u32 ? 1u32 : 0u32)) return 8;
                    if (impossible(a, b, c, d) != a) return 9;
                    if (shared(a, b, c, d) != (first + second == 2u32 ? 1u32 + d : a)) return 10;
                }
    return loops();
}

global i32 test_entry() { return test_main(); }
