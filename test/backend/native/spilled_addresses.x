// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Symbol addresses that get no register, in loops with calls of functions
// that the compiler does not know.

static i32 script[16] = {1, 2, 3, 11, 4, 12, 13, 5, 14, 15, 16, 17, 6, 18, 19, 0};
static u32 reports;

[[noinline]] static i32 step(in u32 *position) {
    return script[(*position)++];
}

[[noinline]] static void report(in const u8 *text, in u32 code) {
    reports = reports * 31 + text[0] * 7u32 + text[2] + code;
}

static i32 (*volatile next)(in u32 *) = step;
static void (*volatile tell)(in const u8 *, in u32) = report;

// Each message is read on a path of its own that seldom runs.
[[noinline, runtime_only]] global u32 retry(in u32 *position, in u32 n) {
    i32 rc = 0;
    u32 a = n, b = n * 3, c = n ^ 5, d = n + 9, e = n - 2, f = n * 7, g = n >> 1, h = n | 8, k = n + 77, l = ~n;
    while ((rc = next(position)) > 0) {
        a += b; b ^= c; c += d; d ^= e; e += f; f ^= g; g += h; h ^= k; k += l; l ^= a;
        if (rc == 11) tell("first message", a);
        if (rc == 12) tell("second message", b);
        if (rc == 13) tell("third message", c);
        if (rc == 14) tell("fourth message", d);
        if (rc == 15) tell("fifth message", e);
        if (rc == 16) tell("sixth message", f);
        if (rc == 17) tell("seventh message", g);
        if (rc == 18) tell("eighth message", h);
        if (rc == 19) tell("ninth message", k);
    }
    return a + b + c + d + e + f + g + h + k + l;
}

// Registers are free here, but a preserved one costs a save and a restore.
[[noinline, runtime_only]] global u32 watch(in u32 *position) {
    i32 rc = 0;
    u32 sum = 0;
    while ((rc = next(position)) > 0) {
        if ($::expect(rc == 19, 0)) tell("rare message", sum);
        sum += (u32)rc;
    }
    return sum;
}

static u32 weights[16] = {3, 1, 4, 1, 5, 9, 2, 6, 5, 3, 5, 8, 9, 7, 9, 3};

[[noinline]] static u32 mix(in u32 value) {
    return value * 5 + 1;
}

static u32 (*volatile mixed)(in u32) = mix;

// Every round reads the address of `weights`.
[[noinline, runtime_only]] global u32 weigh(in u32 n) {
    u32 a = n, b = n * 3, c = n ^ 5, d = n + 9, e = n - 2, f = n * 7, g = n >> 1, h = n | 8, k = n + 77, l = ~n;
    u32 m = n * 11, o = n ^ 99;
    for (u32 i = 0; i < n; ++i) {
        a += b; b ^= c; c += d; d ^= e; e += f; f ^= g; g += h; h ^= k; k += l; l ^= m; m += o; o ^= a;
        a += weights[mixed(a) & 15];
    }
    return a + b + c + d + e + f + g + h + k + l + m + o;
}

global u32 test_entry() {
    u32 position = 0;
    if (retry(&position, 21) != 4294912090u32 || position != 16 || reports != 1850072799u32) return 1;
    position = 0;
    reports = 0;
    if (watch(&position) != 156 || reports != 1049) return 3;
    if (weigh(40) != 44936173u32) return 2;
    return 0;
}

global u32 test_main() { return test_entry(); }
