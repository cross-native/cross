// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global i32 slot_calls;
global i32 slot_data[8];

[[noinline]] static void touch(i32 x) { slot_calls += x; }

// Only the positive arm has a frame. A blocking multiply is expensive
// on the early return, while an independent subtraction costs one issue.
[[noinline]] global i32 framed_product(i32 a, i32 b, i32 flag) {
    i32 product = a * b + 7;
    i32 mixed = product ^ (a - b);
    if (flag > 0) {
        touch(1);
        return mixed;
    }
    return flag;
}

// The move preparing the call path can pass the frame adjustment.
// The pointer load may fault and must stay on that path.
[[noinline]] global i32 guarded_shift(const i32* p, i32 a, i32 b, i32 flag) {
    if (flag > 0) {
        i32 v = *p;
        i32 k = b ^ 7;
        touch(k);
        return (v + a) << k;
    }
    return b;
}

// The same move would overwrite the flag that the bypass reads.
[[noinline]] global i32 guarded_live(const i32* p, i32 a, i32 b, i32 flag) {
    if (flag > 0) {
        i32 v = *p;
        i32 k = b ^ 7;
        touch(k);
        return (v + a) << k;
    }
    return b ^ flag;
}

// The slot cannot pull the multiply ahead of its input load or the
// load ahead of its guard.
[[noinline]] global i32 guarded_mix(const i32* p, i32 a, i32 b, i32 flag) {
    if (flag > 0) {
        i32 product = p[0] * a;
        return (product + b) ^ (a - 3);
    }
    return a - b;
}

[[noinline]] global i32 write_read(i32 *p, i32 value, i32 flag) {
    if (flag <= 0) return value;
    *p = value;
    return slot_data[2] ^ (value + 9);
}

// The second store's value can pass the first store.
[[noinline]] global i32 guarded_two_writes(i32 *p, i32 a, i32 b, i32 flag) {
    if (flag > 0) {
        p[0] = a;
        p[1] = b + 12;
        return a ^ flag;
    }
    return b ^ flag;
}

// The independent subtraction separates the load from its reader.
[[noinline]] global i32 load_spacing(i32 *p, i32 a, i32 b, i32 flag) {
    if (flag > 0) {
        p[0] = a;
        return (p[1] ^ b) + (a - 9);
    }
    return b ^ flag;
}

global u32 test_entry() {
    i32 cell = 5;
    slot_calls = 0;
    if (framed_product(6, 5, 1) != 36 || slot_calls != 1) return 1u32;
    if (framed_product(6, 5, -3) != -3 || slot_calls != 1) return 2u32;
    if (guarded_shift(&cell, 3, 6, 1) != 16 || slot_calls != 2) return 3u32;
    if (guarded_shift((const i32*)0, 7, 6, -1) != 6 || slot_calls != 2) return 4u32;
    if (guarded_mix(&cell, 5, 2, 1) != 25) return 5u32;
    if (guarded_mix((const i32*)0, 5, 2, 0) != 3) return 6u32;
    slot_data[2] = 10;
    if (write_read((i32*)0, 6, 0) != 6 || slot_data[2] != 10) return 7u32;
    if (write_read(&slot_data[2], 6, 1) != 9 || slot_data[2] != 6) return 8u32;
    if (guarded_live(&cell, 3, 6, 1) != 16 || slot_calls != 3) return 9u32;
    if (guarded_live((const i32*)0, 7, 6, -1) != -7 || slot_calls != 3) return 10u32;
    i32 pair[2] = {3, 4};
    if (guarded_two_writes((i32*)0, 5, 6, -1) != -7) return 11u32;
    if (guarded_two_writes(pair, 5, 6, 1) != 4 || pair[0] != 5 || pair[1] != 18) return 12u32;
    if (load_spacing((i32*)0, 5, 6, -1) != -7) return 13u32;
    if (load_spacing(pair, 5, 6, 1) != 16 || pair[0] != 5 || pair[1] != 18) return 14u32;
    return 0u32;
}
