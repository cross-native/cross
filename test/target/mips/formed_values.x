// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Constants and object addresses that are cheap to form again, live across
// many calls: twelve masks of two instructions each that a loop with calls
// applies to globals under conditions, more than the registers that calls
// preserve; the fields of records read and written through addresses that
// outlive many calls, at several offsets in integer and floating registers,
// beside running values that take those registers; and addresses passed to
// calls. formed_values_failures returns the number of wrong results, which
// test_entry returns; AArch64 calls it through test_main. It runs with
// -fno-eval-calls, and the expected values come from an independent C
// reference.

global u32 noted = 0u32;

// Another definition may replace a weak one, so calls of ask, step, and
// consume change every register that the ABI does not preserve.
[[noinline, runtime_only, weak]]
global u32 ask(in u32 round, in u32 k) {
    noted += k;
    return ((round * 7u32 + k * 13u32) >> 2u32) & 1u32;
}

[[noinline, runtime_only, weak]]
global void step(in u32 k) {
    noted = noted * 3u32 + k;
}

[[noinline, runtime_only, weak]]
global u32 consume(in const u8 *bytes, in u32 k) {
    noted += (u32)bytes[k & 3u32];
    return noted & 0xffu32;
}

global u32 flags = 0x12345678u32;
global u32 mode = 0x9abcdef0u32;

// Each mask takes a LUI and an ORI.
[[noinline, runtime_only]]
global u32 masked(in u32 rounds) {
    u32 round = 0u32;
    for (;;) {
        step(1u32);
        if (ask(round, 1u32) != 0u32) flags &= 0xffdfffffu32;
        step(2u32);
        if (ask(round, 2u32) != 0u32) flags |= 0x00010820u32;
        step(3u32);
        if (ask(round, 3u32) != 0u32) mode &= 0xffff7fffu32;
        step(4u32);
        if (ask(round, 4u32) != 0u32) flags ^= 0x00010800u32;
        step(5u32);
        if (ask(round, 5u32) != 0u32) mode &= 0x7fffffcdu32;
        step(6u32);
        if (ask(round, 6u32) != 0u32) flags &= 0xfff4ffffu32;
        step(7u32);
        if (ask(round, 7u32) != 0u32) mode |= 0x00200200u32;
        step(8u32);
        if (ask(round, 8u32) != 0u32) flags ^= 0x80030001u32;
        step(9u32);
        if (ask(round, 9u32) != 0u32) mode ^= 0x40000003u32;
        step(10u32);
        if (ask(round, 10u32) != 0u32) flags |= 0x00010828u32;
        step(11u32);
        if (ask(round, 11u32) != 0u32) mode += 0x00012345u32;
        step(12u32);
        if (ask(round, 12u32) != 0u32) flags -= 0x00054321u32;
        round += 1u32;
        if (round == rounds) break;
    }
    return flags ^ mode;
}

struct state {
    u32 flags;
    i32 scene;
    u8 volume[4];
    i16 offsets[4];
    f32 weight;
    f64 scale;
    u64 ticks;
    u32 history[32];
};

global struct state game = {6u32, 2, {1u8, 2u8, 3u8, 4u8}, {10, -20, 30, -40},
                            1.5f32, 2.25f64, 7u64, {0u32}};
global u8 options[4] = {3u8, 200u8, 17u8, 9u8};

// A record that the code reads and writes at one offset only.
struct tally {
    u32 skipped[40];
    u32 hits;
};

global struct tally tally;

// Ten running values and the fields of records that calls separate.
[[noinline, runtime_only]]
global u32 driven(in u32 rounds) {
    u32 a = ask(rounds, 1u32);
    u32 b = ask(rounds, 2u32);
    u32 c = ask(rounds, 3u32);
    u32 d = ask(rounds, 4u32);
    u32 e = ask(rounds, 5u32);
    u32 f = ask(rounds, 6u32);
    u32 g = ask(rounds, 7u32);
    u32 h = ask(rounds, 8u32);
    u32 i = ask(rounds, 9u32);
    u32 j = ask(rounds, 10u32);
    for (u32 r = 0u32; r < rounds; ++r) {
        a += consume(options, r);
        if ((game.flags & 4u32) != 0u32) game.scene += (i32)(a & 15u32);
        b += ask(r, 3u32);
        game.volume[1] = (u8)((u32)game.volume[1] + b);
        game.volume[3] = (u8)((u32)game.volume[3] ^ r);
        c += ask(r, 5u32);
        game.offsets[2] = (i16)((i32)game.offsets[2] - (i32)c);
        game.weight = game.weight * 0.5f32 + (f32)(c & 7u32);
        d += ask(r, 6u32);
        game.scale = game.scale * 0.25f64 + (f64)(d & 15u32);
        game.ticks += (u64)d << 33u32;
        game.history[r & 31u32] += a ^ d;
        e += consume(&game.volume[0], r + 1u32);
        tally.hits += e & 3u32;
        f += ask(r, 7u32) + (u32)game.scene;
        step(f & 7u32);
        g += ask(r, 8u32) ^ game.flags;
        if ((r & 3u32) == 2u32) game.flags ^= 5u32;
        h += ask(r, 9u32) + tally.hits;
        i += ask(r, 10u32) * 3u32;
        j += consume(options, r + 2u32) ^ (u32)game.offsets[2];
    }
    return a ^ b * 3u32 ^ c * 5u32 ^ d * 7u32 ^ e * 9u32 ^ f * 11u32 ^
           g * 13u32 ^ h * 15u32 ^ i * 17u32 ^ j * 19u32;
}

// A record and a small array read before and after a loop whose ten
// running values every call reads, which take the registers that calls
// preserve.
[[noinline, runtime_only]]
global u32 settled(in u32 rounds) {
    u32 a = (u32)game.volume[2] + consume(options, 1u32);
    u32 b = 1u32;
    u32 c = 2u32;
    u32 d = 3u32;
    u32 e = 4u32;
    u32 f = 5u32;
    u32 g = 6u32;
    u32 h = 7u32;
    u32 i = 8u32;
    u32 j = 9u32;
    for (u32 r = 0u32; r < rounds; ++r) {
        a += ask(r, b ^ c);
        b += ask(a, c ^ d);
        c += ask(b, d ^ e);
        d += ask(c, e ^ f);
        e += ask(d, f ^ g);
        f += ask(e, g ^ h);
        g += ask(f, h ^ i);
        h += ask(g, i ^ j);
        i += ask(h, j ^ a);
        j += ask(i, a ^ b);
    }
    return a ^ b * 3u32 ^ c * 5u32 ^ d * 7u32 ^ e * 9u32 ^ f * 11u32 ^
           g * 13u32 ^ h * 15u32 ^ i * 17u32 ^ j * 19u32 ^
           (u32)game.offsets[1] ^ (u32)game.volume[0] * 21u32 ^ consume(options, 2u32);
}

// More values across calls than registers, so that some stay in the frame,
// beside a record whose fields of every width are read before the calls
// and written after them.
[[noinline, runtime_only]]
global u32 crowded(in u32 seed) {
    const f64 scale = game.scale;
    const u64 ticks = game.ticks;
    u32 v0 = ask(seed, 1u32);
    u32 v1 = ask(v0 + 1u32, 2u32) + v0;
    u32 v2 = ask(v1 + 2u32, 3u32) + v1;
    u32 v3 = ask(v2 + 3u32, 4u32) + v2;
    u32 v4 = ask(v3 + 4u32, 5u32) + v3;
    u32 v5 = ask(v4 + 5u32, 6u32) + v4;
    u32 v6 = ask(v5 + 6u32, 7u32) + v5;
    u32 v7 = ask(v6 + 7u32, 8u32) + v6;
    u32 v8 = ask(v7 + 8u32, 9u32) + v7;
    u32 v9 = ask(v8 + 9u32, 10u32) + v8;
    u32 v10 = ask(v9 + 10u32, 11u32) + v9;
    u32 v11 = ask(v10 + 11u32, 12u32) + v10;
    u32 v12 = ask(v11 + 12u32, 13u32) + v11;
    u32 v13 = ask(v12 + 13u32, 14u32) + v12;
    u32 v14 = ask(v13 + 14u32, 15u32) + v13;
    u32 v15 = ask(v14 + 15u32, 16u32) + v14;
    u32 v16 = ask(v15 + 16u32, 17u32) + v15;
    u32 v17 = ask(v16 + 17u32, 18u32) + v16;
    u32 v18 = ask(v17 + 18u32, 19u32) + v17;
    u32 v19 = ask(v18 + 19u32, 20u32) + v18;
    u32 v20 = ask(v19 + 20u32, 21u32) + v19;
    u32 v21 = ask(v20 + 21u32, 22u32) + v20;
    u32 v22 = ask(v21 + 22u32, 23u32) + v21;
    u32 v23 = ask(v22 + 23u32, 24u32) + v22;
    u32 v24 = ask(v23 + 24u32, 25u32) + v23;
    u32 v25 = ask(v24 + 25u32, 26u32) + v24;
    u32 v26 = ask(v25 + 26u32, 27u32) + v25;
    u32 v27 = ask(v26 + 27u32, 28u32) + v26;
    game.weight = (f32)(v13 & 15u32) * 0.25f32;
    game.offsets[3] = (i16)v20;
    u32 sum = (scale > 6.0f64 ? 7u32 : 11u32) + (u32)(ticks >> 32u32);
    return sum ^ v0 * 1u32 ^ v1 * 3u32 ^ v2 * 5u32 ^ v3 * 7u32 ^ v4 * 9u32 ^ v5 * 11u32 ^ v6 * 13u32 ^ v7 * 15u32 ^ v8 * 17u32 ^ v9 * 19u32 ^ v10 * 21u32 ^ v11 * 23u32 ^ v12 * 25u32 ^ v13 * 27u32 ^ v14 * 29u32 ^ v15 * 31u32 ^ v16 * 33u32 ^ v17 * 35u32 ^ v18 * 37u32 ^ v19 * 39u32 ^ v20 * 41u32 ^ v21 * 43u32 ^ v22 * 45u32 ^ v23 * 47u32 ^ v24 * 49u32 ^ v25 * 51u32 ^ v26 * 53u32 ^ v27 * 55u32;
}

global u32 formed_values_failures() {
    u32 failed = 0u32;
    if (masked(5u32) != 0x08e77577u32) failed += 1u32;
    if (masked(1u32) != 0x4b1f410eu32) failed += 1u32;
    if (flags != 0x11fed05eu32) failed += 1u32;
    if (driven(9u32) != 0x00004507u32) failed += 1u32;
    if (driven(0u32) != 0x00000019u32) failed += 1u32;
    if (game.flags != 6u32 || game.scene != 37) failed += 1u32;
    if (game.volume[1] != 0x21u8 || game.volume[3] != 0x0cu8) failed += 1u32;
    if (game.offsets[2] != -1 || game.weight != 9.7646484375f32) failed += 1u32;
    if (game.scale != 6.24990177154541015625f64 || game.ticks != 0x0000003600000007u64) failed += 1u32;
    if (game.history[3] != 0x00000235u32 || tally.hits != 15u32) failed += 1u32;
    if (settled(6u32) != 0xffffff66u32) failed += 1u32;
    if (settled(0u32) != 0xffffffc0u32) failed += 1u32;
    if (crowded(4u32) != 0x0000030du32) failed += 1u32;
    if (game.offsets[3] != 11 || game.ticks != 0x0000003600000007u64) failed += 1u32;
    if (game.weight != 1.75f32 || game.scale != 6.24990177154541015625f64) failed += 1u32;
    if (noted != 0xe9081efeu32) failed += 1u32;
    return failed;
}

global u32 test_entry() {
    return formed_values_failures();
}

global u32 test_main() { return test_entry(); }
