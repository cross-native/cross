// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Loops that a constant bound never enters, with labels in their bodies.

static const i32 bounds[2] = { 8, 9 };
static i16 shorts[33] = { 5, 6, 7 };
static i32 words[20] = { 1, 2, 3, 4 };
static u8 byte;
static const u32 masks[25] = { 1, 137, 2, 3, 3, 1, 0, 1 };

[[noinline]] global u32 label_only(u32 a) {
    i32 n = (bounds[0] & 7) + 2;
    for (i32 i = 2; i < n; i++) { skip: ; }
    return a;
}

[[noinline]] static u32 add_words(i32 *to, const i32 *from, u32 n, u32 x) {
    for (u32 i = 0; i < n; i++) to[i] += from[i] + (i32)x;
    return x;
}

[[noinline]] global u32 calls(u32 a, u32 c) {
    i16 *p = (masks[4] > 7) ? &shorts[10] : &shorts[9];
    u16 n = (u16)(bounds[0] & 7);
    for (u16 i = 0; i != n; i++) {
        if (a <= (a | 1)) c = add_words(&words[14], &words[6], 4, (u32)(p[i + 1] + byte));
        skip: ;
        a += (shorts[i] | masks[i]);
    }
    return a + c;
}

// The label's address keeps its block, which nothing reaches.
[[noinline]] global u32 address_taken(u32 a) {
    static const label kept = address_taken::inside;
    i32 n = (bounds[0] & 7) + 2;
    for (i32 i = 2; i < n; i++) { inside: ; }
    return a + (kept != (label)0);
}

// One pass runs, and its jump leaves two loops.
[[noinline]] global u32 entered(u32 a) {
    i32 n = bounds[1] & 7;
    for (i32 i = 0; i < n; i++) {
        for (i32 k = 0; k < 4; k++) {
            if (words[k] == 3) goto found;
            a += words[k];
        }
    }
    a = 0;
found:
    return a;
}

static u32 cells[16];
// Only the computed jump of its own block could enter `unused`.
[[noinline]] global u32 unentered(u32 a, u32 b) {
    static const label routes[8] = {
        unentered::again, unentered::unused, unentered::again, unentered::update,
        unentered::count, unentered::store, unentered::count, unentered::unused,
    };
    u32 sum = a + b, total = 0, index = b, seen = a, flags = b, fuel = 61;
    switch (b) { case 1: goto test; default: goto again; }
unused:
    goto (routes[0]);
next:
    cells[8] -= 1;
    switch (seen) { case 0: goto again; case 1: goto test; case 2: flags ^= 1; goto count; default: break; }
again:
    goto next;
store:
    cells[index & 15] ^= seen | sum;
update:
    goto next;
count:
    if (--fuel == 0) goto leave;
    total += index - (b ^ a);
    if (cells[1]) goto again;
test:
    if (--fuel == 0) goto leave;
    switch (flags) { case 0: goto test; case 1: goto again; case 2: index -= cells[0]; goto store; default: break; }
leave:
    return a + total * 3 + cells[8] + index + fuel;
}

// The table keeps the addresses, but every jump is direct.
[[noinline]] global u32 resolved(u32 a, u32 b) {
    static const label routes[2] = { resolved::sum, resolved::product };
    u32 x = a + b, y = 0, z = b;
    for (u32 i = 0; i < b; ++i) { y += cells[i & 15] ^ z; x ^= y; }
    if (a == 0) goto product;
sum:
    return x + y;
product:
    return x * z;
}

static const u32 inputs[7][3] = {
    {1, 0, 8}, {2, 0, 4294966885}, {2, 1, 4294966893}, {1, 2, 4294967246}, {2, 2, 311}, {2, 3, 312}, {1, 5, 73},
};

global i32 test_entry() {
    if (label_only(7) != 7) return 1;
    if (calls(11, 4) != 15) return 2;
    if (address_taken(5) != 6) return 3;
    if (entered(10) != 13) return 4;
    for (u32 i = 0; i < 7; ++i) {
        for (u32 k = 0; k < 16; ++k) cells[k] = k;
        if (unentered(inputs[i][0], inputs[i][1]) != inputs[i][2]) return 5;
    }
    for (u32 k = 0; k < 16; ++k) cells[k] = k;
    if (resolved(0, 3) != 9 || resolved(5, 2) != 5) return 6;
    return 0;
}
global u32 test_main() { return (u32)test_entry(); }
