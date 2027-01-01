// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u32 pair [[vector_size(8)]];
global pair reverse_pair(pair x);

global pair add_pair(pair x, pair y) {
    return reverse_pair(x + y);
}

[[abi("high_bytes"), link_name("high_impl"), noinline]]
global u8 high_impl(in u8 a, in u8 b) { return a ^ b; }

[[link_name("call_high"), noinline]]
global i32 call_high(in u8 a, in u8 b) { return (i32)high_impl(a, b); }

[[abi("high_bytes"), noinline]]
static u8 shared_bytes(in u8 x, in u8 y, in u8 z) {
    return (u8)(x * 17 + y * 7 + z);
}

[[link_name("call_shared_bytes"), noinline]]
global u32 call_shared_bytes(in u8 a, in u8 b) {
    return shared_bytes(a, 0, b);
}

[[link_name("call_zero_byte"), noinline]]
global u32 call_zero_byte(in u8 a, in u8 b) {
    return shared_bytes(a, b, 0);
}

struct ByteTriple { u8 x; u8 y; u8 z; };

[[abi("high_bytes"), noinline]]
static u8 combine_bytes(in struct ByteTriple p) {
    return (u8)(p.x * 17 + p.y * 7 + p.z);
}

[[link_name("call_byte_triple"), noinline]]
global u32 call_byte_triple(in u8 a, in u8 b) {
    struct ByteTriple p = {a, 0, b};
    return combine_bytes(p);
}

struct mixed { f64 fp; u64 integer; };
[[abi("flatten_shadow"), link_name("check_shadow")]]
global i32 check_shadow(in u64 tag, in struct mixed m, ...);

[[abi("flatten_shadow"), noinline]]
static u64 check_bound_entry(in u64 tag, in struct mixed m) {
    register u64 bound "rcx" = tag + 2u64;
    return bound + m.integer + (u64)m.fp;
}

[[link_name("shadow"), noinline]]
global i32 shadow(in f64 fp, in u64 n) {
    struct mixed m = {fp, n};
    if (check_bound_entry(11u64, m) != 13u64 + n + (u64)fp)
        return 0;
    return check_shadow(11u64, m, 12u64);
}

struct wide { u64 low; u64 high; };
[[abi("indirect32"), link_name("copy32"), noinline]]
global struct wide copy32(in struct wide source) {
    struct wide result = {source.high + 1u64, source.low + 2u64};
    return result;
}

struct tri { u8 a; u8 b; u8 c; };

[[abi("signed24"), link_name("read_signed24")]]
global void read_signed24(in struct tri v);

[[abi("signed24"), link_name("return_signed24")]]
global struct tri return_signed24(in struct tri v) {
    v.b = 128u8;
    return v;
}

[[link_name("call_signed24")]]
global void call_signed24() {
    struct tri v = {1u8, 128u8, 144u8};
    read_signed24(v);
}

#ifdef MASK_CHANNELS
[[abi("mask32"), link_name("mask_impl"), noinline]]
global u32 mask_impl(in u32 a, in u32 b) { return a ^ b; }

[[link_name("call_mask"), noinline]]
global u32 call_mask(in u32 a, in u32 b) { return mask_impl(a, b); }
#endif

struct Extended { f80 first; f80 second; };

[[abi("pair87"), noinline, link_name("give")]]
global struct Extended give() {
    return (struct Extended){1.0, 2.0};
}

[[abi("bytes"), noinline, link_name("twice")]]
global u8 twice(u8 x) { return x + x; }

[[link_name("consume")]]
global u32 consume(u8 x) {
    struct Extended value = give();
    return (u32)value.first * 1000u32 + (u32)value.second * 100u32 + twice(x);
}
