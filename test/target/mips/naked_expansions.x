// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// None of the scratch registers reserved by the managed expansions are
// available here. The retry loop must keep both operands intact.
global u32 [[atomic]] state = 19u32;

[[naked, clobber("t4", "t5", "t6", "t7")]]
global u32 toggle(in u32 mask "a0") -> "v0" {
    register u32 old "v0";
    register label done "ra";
    old = $::atomic_fetch_xor(&state, mask, $::memory::seq_cst);
    goto done;
}

[[naked, clobber("t4", "t5", "t6", "t7", "a2", "a3")]]
global u32 replace(in u32 *expected "a0", in u32 next "a1") -> "v0" {
    register u32 changed "v0";
    register label done "ra";
    changed = (u32)$::atomic_compare_exchange(&state, expected, next,
        $::memory::seq_cst, $::memory::acquire);
    goto done;
}

[[naked, clobber("t4", "t5", "f10", "f11")]]
global f64 widen(in u32 value "a0") -> "f8" {
    register f64 answer "f8";
    register label done "ra";
    answer = (f64)value;
    goto done;
}

[[naked, clobber("t4", "t5", "t6", "t7", "f10", "f11", "f12", "f13", "f14", "f15", "fcsr")]]
global u32 narrow(in f64 value "f8") -> "v0" {
    register u32 answer "v0";
    register label done "ra";
    answer = (u32)value;
    goto done;
}

[[naked, clobber("t4", "t5", "t6")]]
global u32 update(in u32 base "a0", in u32 part "a1") -> "v0" {
    register u32 answer "v0";
    register label done "ra";
    // The field and result overlap, so ins must stage the base.
    answer = part;
    answer = (base & ~0xff00u32) | ((answer & 255u32) << 8);
    goto done;
}

// A two-word patch on a 32-bit GPR target uses a third register
// for the address, even when either half of the result is unused.
[[naked, clobber("t4", "t5", "t6")]]
global u32 upper() -> "v0" {
    register u32 answer "v0";
    register label done "ra";
    answer = (u32)($::patch(0x4455667711223344u64) >> 32);
    goto done;
}

global u32 test_entry() {
    if (toggle(5u32) != 19u32 || state != 22u32) return 1u32;
    u32 expected = 21u32;
    if (replace(&expected, 7u32) || expected != 22u32 || state != 22u32) return 2u32;
    if (!replace(&expected, 7u32) || state != 7u32) return 3u32;
    if (widen(0xfffffffeu32) != 4294967294.0f64 || widen(17u32) != 17.0f64) return 4u32;
    if (narrow(4294967294.0f64) != 0xfffffffeu32 || narrow(17.5f64) != 17u32) return 5u32;
    if (update(0x12345678u32, 0xabcdu32) != 0x1234cd78u32) return 6u32;
    if (upper() != 0x44556677u32) return 7u32;
    return 0u32;
}
