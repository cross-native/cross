// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]] static u32 transform(u32 a) {
    return (a >> 1u32) + 5u32;
}

global u32 tick(u32 x);

[[noinline, runtime_only]]
global u32 process(const u32 *stream, u32 *data, u32 *other, u32 seed) {
    static const label steps[4] = {
        process::done, process::read, process::apply, process::step
    };
    u32 word;
    u32 *dest;
    u32 current;
next:
    word = *stream++;
    goto steps[word & 3u32];
read:
    seed ^= data[word >> 2u32];
    goto next;
step:
    seed += other[word >> 2u32];
    goto next;
apply:
    dest = data + (word >> 2u32);
    current = *dest;
    if ($::expect(current < 12u32, 1)) current = transform(current);
    else {
        current = tick(tick(current));
    }
    *dest = current;
    seed += current;
    goto next;
done:
    return seed;
}

// The table is read in each handler. The loads can feed one jump
// through a PHI even though the base is absent from the jump block.
[[noinline, runtime_only]]
global u32 route(const u8 *pc, u32 *sp, u32 a, u32 b, u32 c, u32 d) {
    static const label table[6] = {
        route::done, route::left, route::right, route::add, route::next, route::flip
    };
    goto table[*pc++];
done:
    return *sp + a + b + c + d;
left:
    a = tick(a);
    goto table[*pc++];
right:
    b = tick(b);
    goto table[*pc++];
add:
    *sp += a;
    goto table[*pc++];
next:
    ++sp;
    goto table[*pc++];
flip:
    *sp ^= b;
    goto table[*pc++];
}

global u32 test_main() {
    u8 code[6] = {1, 3, 4, 2, 5, 0};
    u32 values[2] = {10, 15};
    if (route(code, values, 8, 6, 1, 2) != 22 || values[0] != 14) return 2;
    u32 stream[6] = {2, 6, 1, 7, 5, 0};
    u32 a[2] = {8, 15};
    u32 b[2] = {3, 4};
    u32 result = process(stream, a, b, 7);
    if (a[0] != 9 || a[1] != 3) return 1;
    return result == ((((7u32 + 9u32 + 3u32) ^ 9u32) + 4u32) ^ 3u32) ? 0u32 : 2u32;
}
