// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u32 (*operation)(u32, u32, u32);
struct dispatch { operation apply; };
struct dispatch_table { const struct dispatch *iface; };
struct work { const struct dispatch_table *table; };

[[noinline, runtime_only]]
global u32 dispatch_words(in const struct work *w, in u32 x, in u32 y) {
    return w->table->iface->apply(x, y, 0u32);
}

[[noinline, runtime_only]]
global u32 mix_arguments(in u32 a, in u32 b, in u32 c) {
    return a + 3u32 * b + 7u32 * c;
}

// The fifth incoming argument is on the stack in o32. The call writes
// its fifth argument to the outgoing area while rotating the registers.
[[noinline, runtime_only]]
global u32 five_words(in u32 a, in u32 b, in u32 c, in u32 d, in u32 e) {
    return a + 2u32 * b + 4u32 * c + 8u32 * d + 16u32 * e;
}

[[noinline, runtime_only]]
global u32 rotate_words(in u32 a, in u32 b, in u32 c, in u32 d, in u32 e) {
    return five_words(e, d, a, b, c) + b;
}

// Each handler supplies a new jump address and a different accumulator.
[[noinline, runtime_only]]
global u32 route_words(in u32 x, in u32 steps) {
    static const label table[4] = {
        route_words::done, route_words::add, route_words::sub, route_words::scale
    };
    goto table[steps & 3u32];
add:
    x += 17u32;
    steps >>= 2u32;
    goto table[steps & 3u32];
sub:
    x -= 3u32;
    steps >>= 2u32;
    goto table[steps & 3u32];
scale:
    x *= 5u32;
    steps >>= 2u32;
    goto table[steps & 3u32];
done:
    return x;
}

global i32 test_entry() {
    const struct dispatch iface = { mix_arguments };
    const struct dispatch_table table = { &iface };
    const struct work w = { &table };
    if (dispatch_words(&w, 5u32, 7u32) != 26u32) return 1;
    if (rotate_words(1u32, 2u32, 3u32, 4u32, 5u32) != 83u32) return 2;
    // Low two bits first. Add, subtract, scale, done.
    if (route_words(5u32, 57u32) != 95u32) return 3;
    return 0;
}
