// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u32 big_u32 [[byte_order("big")]];
typedef u32 little_u32 [[byte_order("little")]];
typedef f64 big_f64 [[byte_order("big")]];
typedef f64 little_f64 [[byte_order("little")]];

struct child { u32 word[2]; };
struct own [[byte_order("little")]] { u32 word; };
struct packet [[byte_order("big")]] {
    struct child child;
    struct own own;
    u32 first : 4;
    u32 second : 4;
    big_f64 floating;
};

global struct packet header = {{ {0x12345678u32, 0} }, {0x124578ABu32}, 7, 10, 1.25f64};
global volatile little_u32 device = 0x34215678u32;
global volatile big_u32 [[atomic]] counter = 0xFFu32;
global little_u32 [[atomic]] reverse_counter = 0xFFu32;
global little_f64 sample = -2.5f64;

[[noinline]] global big_u32 *word_address(in struct packet *p) {
    return &p->child.word[0];
}

[[noinline]] global u32 read_device(in volatile little_u32 *p) {
    return *p;
}

[[noinline]] global void write_device(in volatile little_u32 *p, in u32 value) {
    *p = value;
}

[[noinline]] global i32 compile_time_check() {
    struct packet value = {{ {0x12345678u32, 0} }, {0x124578ABu32}, 7, 10, 1.25f64};
    const u8 *bytes = (const u8 *)&value;
    big_u32 *scalar = &value.child.word[0];
    return bytes[0] == 0x12 && bytes[8] == 0xAB &&
           bytes[12] == 0x7A && *scalar == 0x12345678u32 &&
           value.first == 7 && value.floating == 1.25f64;
}

$::static_assert(compile_time_check(), "translation-time ordered representation");

[[noinline]] global void copy_child(in struct packet *to, in const struct packet *from) {
    to->child = from->child;
}

global i32 test_entry() {
    if (!compile_time_check()) return 10;
    struct packet second = {{ {0u32, 0u32} }, {0u32}, 0, 0, 0.0f64};
    copy_child(&second, &header);
    if (second.child.word[0] != 0x12345678u32) return 11;
    const volatile u8 *bytes = (const volatile u8 *)&header;
    if (bytes[0] != 0x12 || bytes[3] != 0x78 ||
        bytes[8] != 0xAB || bytes[11] != 0x12 || bytes[12] != 0x7A ||
        bytes[16] != 0x3F || bytes[17] != 0xF4) return 1;
    big_u32 *p = word_address(&header);
    if (*p != 0x12345678u32 || header.first != 7 || header.second != 10 ||
        header.floating != 1.25f64 || sample != -2.5f64) return 2;
    header.second = 2;
    header.child.word[1] = *p;
    header.floating += 0.25f64;
    if (bytes[12] != 0x72 || bytes[4] != 0x12 || bytes[17] != 0xF8) return 3;
    if (read_device(&device) != 0x34215678u32) return 4;
    write_device(&device, 0x11223344u32);
    const volatile u8 *device_bytes = (const volatile u8 *)&device;
    if (device_bytes[0] != 0x44 || device_bytes[3] != 0x11) return 5;
    if (++counter != 0x100u32 || counter++ != 0x100u32 ||
        $::atomic_fetch_add(&reverse_counter, 2u32, $::memory::relaxed) != 0xFFu32) return 6;
    big_u32 expected = 0x100u32;
    if ($::atomic_compare_exchange(&counter, &expected, 0x200u32,
            $::memory::seq_cst, $::memory::acquire) || expected != 0x101u32) return 7;
    const volatile u8 *atomic_bytes = (const volatile u8 *)&counter;
    const volatile u8 *reverse_bytes = (const volatile u8 *)&reverse_counter;
    if (atomic_bytes[1] != 0u8 || atomic_bytes[2] != 1u8 || atomic_bytes[3] != 1u8 ||
        reverse_bytes[0] != 1u8 || reverse_bytes[1] != 1u8 || reverse_bytes[2] != 0u8) return 8;
    return 0;
}

global i32 test_main() { return test_entry(); }
