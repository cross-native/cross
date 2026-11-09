// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Static functions whose addresses are taken: a table of them, a call
// through a conditional choice of two, and a pointer of another ABI, which
// goes through an adapter: OTHER_X32 (MIPS o32 profiles) or OTHER_AAPCS64
// (AArch64) selects a registered ABI other than the default one, sysv_abi
// otherwise (x86-64). test_entry returns zero when every call gives
// its expected value, or the number of the first that does not; AArch64
// calls it through test_main. It runs with -fno-eval-calls, so that the
// calls run.

struct unit;
struct handlers { i32 (*hit)(in struct unit *u, in i32 damage); i32 (*heal)(in struct unit *u, in i32 amount); };
struct unit { const struct handlers *table; i32 health; };

static i32 hit_unit(in struct unit *u, in i32 damage) { u->health -= damage; return u->health; }
static i32 heal_unit(in struct unit *u, in i32 amount) { u->health += amount; return u->health; }
global const struct handlers unit_handlers = { .hit = hit_unit, .heal = heal_unit };

[[noinline]] static i32 near(in i32 a, in i32 b, in i32 c, in i32 d, in i32 e, in i32 f, in i32 *sum) {
    *sum += a + b; return c * d + e - f;
}
[[noinline]] static i32 far(in i32 a, in i32 b, in i32 c, in i32 d, in i32 e, in i32 f, in i32 *sum) {
    *sum -= a - b; return c - d * e + f;
}

#if defined(OTHER_X32)
typedef i32 (*other_fn)(in i32 x) [[abi("x32")]];
#elif defined(OTHER_AAPCS64)
typedef i32 (*other_fn)(in i32 x) [[abi("aapcs64")]];
#else
typedef i32 (*other_fn)(in i32 x) [[abi("sysv_abi")]];
#endif
static i32 triple(in i32 x) { return x * 3; }
[[noinline]] static i32 call_other(in other_fn f, in i32 x) { return f(x); }

[[noinline]] static u32 opaque(in u32 x) { return x; }

global u32 test_entry() {
    struct unit u = { &unit_handlers, 50 };
    if (u.table->hit(&u, 8) != 42) return 1u32;
    if (u.table->heal(&u, 5) != 47) return 2u32;
    i32 total = 0;
    for (u32 k = 0u32; k < 4u32; ++k) {
        const i32 i = (i32)opaque(k);
        const i32 r = ((opaque(k) & 1u32) != 0u32 ? near : far)(i, 2, i + 1, 3, i, 1, &total);
        if (r != ((k & 1u32) != 0u32 ? (i + 1) * 3 + i - 1 : i + 1 - 3 * i + 1)) return 3u32;
    }
    if (total != -(0 - 2) + (1 + 2) - (2 - 2) + (3 + 2)) return 4u32;
    if (call_other(triple, (i32)opaque(7u32)) != 21) return 5u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
