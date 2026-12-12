// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[returns_twice]] global u32 checkpoint(u32 *slot);

#if defined(WRONG_REGISTER)
[[noreturn]] global void resume_at(u32 *slot "a2");
#elif defined(WRONG_RESOURCE)
[[noreturn, clobber("missing")]] global void resume_at(u32 *slot);
#else
[[noreturn]] global void resume_at(u32 *slot);
[[naked, noreturn, clobber("v0")]] global void resume_at(u32 *slot);
#endif
[[naked, noreturn, clobber("ra", "s2", "s5", "f20", "v0")]]
global void resume_at(in u32 *slot "a0") {
    register uptr stack_top "sp";
    register uptr link "ra";
    register u32 first "s2";
    register u32 second "s5";
    register f32 real "f20";
    register u32 result "v0";
    stack_top = slot[0];
    link = (uptr)slot[1];
    first = slot[2];
    second = slot[3];
    real = *(f32 *)&slot[4];
    result = 9u32;
    goto (label)link;
}

[[noinline]] global u32 select_path(u32 *slot, u32 key) {
    if (key > 4u32) resume_at(slot);
    return key + 7u32;
}

static u32 saved[5];
global u32 test_entry() {
    register volatile u32 first "s2" = 87u32;
    register volatile u32 second "s5" = 213u32;
    register volatile f32 real "f20" = 6.5f32;
    if (select_path(saved, 3u32) != 10u32) return 1u32;
    if (first != 87u32 || second != 213u32 || real != 6.5f32) return 2u32;
    const u32 tag = checkpoint(saved);
    if (tag == 0u32) {
        first = 10u32;
        second = 19u32;
        real = 0.5f32;
        select_path(saved, 5u32);
        return 3u32;
    }
    if (tag != 9u32 || first != 87u32 || second != 213u32 || real != 6.5f32) return 4u32;
    return 0u32;
}
