// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct byte_record { u8 first; u8 second; u8 third; };
global struct byte_record c_make_three(u8 first, u8 second, u8 third);
global u32 c_three(struct byte_record r);
global void c_touch_three(struct byte_record *r);
global u32 c_three_calls();
global u32 byte_seed = 0x89abcdefu32;

global u32 x_three(struct byte_record r) {
    return ((u32)r.first << 16u32) | ((u32)r.second << 8u32) | (u32)r.third;
}
global u32 x_addressed_three(struct byte_record r) {
    c_touch_three(&r);
    return ((u32)r.first << 16u32) | ((u32)r.second << 8u32) | (u32)r.third;
}
global struct byte_record x_make_three(u8 first, u8 second, u8 third) {
    struct byte_record r = { first, second, third };
    return r;
}
global u32 send_three(u8 first, u8 second, u8 third) {
    struct byte_record r = { first, second, third };
    return c_three(r);
}
global u32 send_three_memory(const struct byte_record *r) { return c_three(*r); }
global u32 send_three_addressed(u8 first, u8 second, u8 third) {
    struct byte_record r = { first, second, third };
    c_touch_three(&r);
    return c_three(r);
}
global u32 c_stack_three(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h, struct byte_record r);
global u32 x_stack_three(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h, struct byte_record r) {
    return x_three(r) + a + h;
}
global u32 test_entry() {
    const u32 s = byte_seed;
    const u8 a = (u8)s;
    const u8 b = (u8)(s >> 8u32);
    const u8 c = (u8)(s >> 16u32);
    const u32 expected = ((u32)a << 16u32) | ((u32)b << 8u32) | (u32)c;
    if (send_three(a, b, c) != expected) return 1u32;
    struct byte_record r = { a, b, c };
    if (c_stack_three(1, 2, 3, 4, 5, 6, 7, 8, r) != expected + 9) return 8;
    if (send_three_memory(&r) != expected) return 2u32;
    if (send_three_addressed(a, b, c) != expected + 1u32) return 3u32;
    struct byte_record result = c_make_three(a, b, c);
    if (x_three(result) != expected) return 6u32;
    return c_three_calls();
}
