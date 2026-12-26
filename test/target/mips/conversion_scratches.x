// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Fourteen words and as many converted ones live across a call. With the
// s-registers reserved most of them have frame homes, whose short reloads
// look for registers beside the unsigned conversions, which stage through
// t0 and t1. test_entry compares them with one term at a time.

[[noinline, runtime_only, variadic(void *ap "va_list")]]
global u32 mix(u32 tag, u32 n, ...) {
    for (u32 i = 0; i < n; ++i) tag = (tag ^ $::variadic_next(ap, u32)) * 33 + i;
    return tag;
}

[[noinline, runtime_only]]
global u32 together(u32 a, u32 b, u32 c) {
    u32 x0 = a*35777 + b;  f32 f0 = (f32)((b*4203 ^ a) & 65535);
    u32 x1 = b*50590 + c;  f32 f1 = (f32)((c*2203 ^ b) & 65535);
    u32 x2 = b*31398 + a;  f32 f2 = (f32)((a*44840 ^ b) & 65535);
    u32 x3 = c*40017 + a;  f32 f3 = (f32)((a*4953 ^ c) & 65535);
    u32 x4 = a*12641 + b;  f32 f4 = (f32)((b*38271 ^ a) & 65535);
    u32 x5 = b*59109 + a;  f32 f5 = (f32)((a*18177 ^ b) & 65535);
    u32 x6 = a*51023 + b;  f32 f6 = (f32)((b*57917 ^ a) & 65535);
    u32 x7 = c*23860 + a;  f32 f7 = (f32)((a*38911 ^ c) & 65535);
    u32 x8 = b*60747 + c;  f32 f8 = (f32)((c*16131 ^ b) & 65535);
    u32 x9 = a*7234 + c;   f32 f9 = (f32)((c*60071 ^ a) & 65535);
    u32 x10 = c*4098 + b;  f32 f10 = (f32)((b*29786 ^ c) & 65535);
    u32 x11 = c*55242 + a; f32 f11 = (f32)((a*36846 ^ c) & 65535);
    u32 x12 = a*30229 + b; f32 f12 = (f32)((b*59422 ^ a) & 65535);
    u32 x13 = b*7220 + a;  f32 f13 = (f32)((a*63172 ^ b) & 65535);
    u32 h = mix(c, 6, b, a, b, c, b, c);
    f32 delta = (f32)(h & 255);
    h = (h ^ x3)*31 + (u32)(f3 + delta);
    h = (h ^ x13)*31 + (u32)(f13 + delta);
    h = (h ^ x9)*31 + (u32)(f9 + delta);
    h = (h ^ x5)*31 + (u32)(f5 + delta);
    h = (h ^ x7)*31 + (u32)(f7 + delta);
    h = (h ^ x10)*31 + (u32)(f10 + delta);
    h = (h ^ x11)*31 + (u32)(f11 + delta);
    h = (h ^ x4)*31 + (u32)(f4 + delta);
    h = (h ^ x6)*31 + (u32)(f6 + delta);
    h = (h ^ x2)*31 + (u32)(f2 + delta);
    h = (h ^ x8)*31 + (u32)(f8 + delta);
    h = (h ^ x12)*31 + (u32)(f12 + delta);
    h = (h ^ x0)*31 + (u32)(f0 + delta);
    h = (h ^ x1)*31 + (u32)(f1 + delta);
    return h;
}

[[noinline, runtime_only]]
global u32 term(u32 h, u32 word, u32 value, u32 delta) {
    return (h ^ word)*31 + (value & 65535) + delta;
}

[[noinline, runtime_only]]
global u32 apart(u32 a, u32 b, u32 c) {
    u32 h = mix(c, 6, b, a, b, c, b, c);
    u32 delta = h & 255;
    h = term(h, c*40017 + a, a*4953 ^ c, delta);
    h = term(h, b*7220 + a, a*63172 ^ b, delta);
    h = term(h, a*7234 + c, c*60071 ^ a, delta);
    h = term(h, b*59109 + a, a*18177 ^ b, delta);
    h = term(h, c*23860 + a, a*38911 ^ c, delta);
    h = term(h, c*4098 + b, b*29786 ^ c, delta);
    h = term(h, c*55242 + a, a*36846 ^ c, delta);
    h = term(h, a*12641 + b, b*38271 ^ a, delta);
    h = term(h, a*51023 + b, b*57917 ^ a, delta);
    h = term(h, b*31398 + a, a*44840 ^ b, delta);
    h = term(h, b*60747 + c, c*16131 ^ b, delta);
    h = term(h, a*30229 + b, b*59422 ^ a, delta);
    h = term(h, a*35777 + b, b*4203 ^ a, delta);
    return term(h, b*50590 + c, c*2203 ^ b, delta);
}

global i32 test_entry() {
    u32 a = 1, b = 3, c = 5;
    for (i32 i = 0; i < 16; ++i) {
        if (together(a, b, c) != apart(a, b, c)) return 1;
        u32 next = a*0x19660du32 + 0x3c6ef35fu32;
        a = b ^ (next >> 7);
        b = c + next;
        c = next;
    }
    return 0;
}
