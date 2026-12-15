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

global u32 test_main() {
    u32 stream[6] = {2, 6, 1, 7, 5, 0};
    u32 a[2] = {8, 15};
    u32 b[2] = {3, 4};
    u32 result = process(stream, a, b, 7);
    if (a[0] != 9 || a[1] != 3) return 1;
    return result == ((((7u32 + 9u32 + 3u32) ^ 9u32) + 4u32) ^ 3u32) ? 0u32 : 2u32;
}
