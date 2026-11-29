// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef f32 unaligned_single [[aligned(1)]];
typedef i16 unaligned_half [[aligned(1)]];

struct payload [[packed]] {
    u8 lead;
    f64 value;
    u8 tail;
};

[[noinline, runtime_only]] global f32 load_single(in const unaligned_single *p) {
    return *p;
}

[[noinline, runtime_only]] global void store_single(in unaligned_single *p, in f32 x) {
    *p = x;
}

[[noinline, runtime_only]] global f64 load_double(in const struct payload *p) {
    return p->value;
}

[[noinline, runtime_only]] global void store_double(in struct payload *p, in f64 x) {
    p->value = x;
}

[[noinline, runtime_only]] global i64 load_half(in const unaligned_half *p) {
    return (i64)*p;
}

global u32 test_entry() {
    u8 bytes[24];
    bytes[0] = 0x19u8;
    bytes[5] = 0x23u8;
    unaligned_single *single = (unaligned_single *)(void *)(bytes + 1);
    store_single(single, -1.625f32);
    if (load_single(single) != -1.625f32 ||
        bytes[0] != 0x19u8 || bytes[5] != 0x23u8) return 1u32;
#if $::target::byte_order == $::target::order_big
    if (bytes[1] != 0xbfu8 || bytes[2] != 0xd0u8 ||
        bytes[3] != 0u8 || bytes[4] != 0u8) return 2u32;
    bytes[1] = 0x80u8;
    bytes[2] = 0x19u8;
#else
    if (bytes[1] != 0u8 || bytes[2] != 0u8 ||
        bytes[3] != 0xd0u8 || bytes[4] != 0xbfu8) return 2u32;
    bytes[1] = 0x19u8;
    bytes[2] = 0x80u8;
#endif
    if (load_half((const unaligned_half *)(const void *)(bytes + 1)) !=
        -32743i64) return 3u32;
    struct payload *packet = (struct payload *)(void *)(bytes + 8);
    packet->lead = 0x15u8;
    packet->tail = 0x2fu8;
    store_double(packet, -1.001953125f64);
    if (load_double(packet) != -1.001953125f64 ||
        packet->lead != 0x15u8 || packet->tail != 0x2fu8) return 4u32;
#if $::target::byte_order == $::target::order_big
    if (bytes[9] != 0xbfu8 || bytes[10] != 0xf0u8 || bytes[11] != 0x08u8)
        return 5u32;
#else
    if (bytes[16] != 0xbfu8 || bytes[15] != 0xf0u8 || bytes[14] != 0x08u8)
        return 5u32;
#endif
    return 0u32;
}
