// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct pair { u32 first; u32 second; };
struct packed_pair { u16 first; u16 second; };
typedef u32 lanes [[ext_vector_type(4)]];
union vector_bits { lanes value; u32 words[4]; };

[[noinline]] global void mixed(in u32 marker "t4", inout struct pair p,
                              inout u128 wide, out lanes vector) {
    p.first += marker;
    wide += p.second;
    union vector_bits bits;
    bits.words[0] = marker;
    bits.words[1] = p.first;
    bits.words[2] = 3u32;
    bits.words[3] = marker;
    vector = bits.value;
}

typedef void (*edit)(in u32 marker "t4", inout struct pair p,
                      inout u128 wide, out lanes vector);
edit volatile indirect = mixed;

[[noinline]] global struct packed_pair split(inout struct packed_pair p "t4=>stack")
    -> "t5" {
    struct packed_pair result = p;
    p.first += 1u16;
    result.second += 2u16;
    return result;
}

[[noinline]] global u128 stack_wide(in u128 value "stack") -> "*t4" {
    return value + 4u128;
}

global u32 test_entry() {
    struct pair p;
    p.first = 7u32;
    p.second = 29u32;
    u128 wide = 0x112233445566778899aabbccddeeff00u128;
    union vector_bits vector;
    mixed(11u32, p, wide, vector.value);
    if (p.first != 18u32 || wide != 0x112233445566778899aabbccddeeff1du128 ||
        vector.words[0] != 11u32 || vector.words[1] != 18u32 || vector.words[3] != 11u32) return 1u32;
    indirect(13u32, p, wide, vector.value);
    if (p.first != 31u32 || wide != 0x112233445566778899aabbccddeeff3au128 ||
        vector.words[0] != 13u32 || vector.words[1] != 31u32) return 2u32;
    struct packed_pair x;
    x.first = 256u16;
    x.second = 513u16;
    struct packed_pair got = split(x);
    if (x.first != 257u16 || x.second != 513u16 ||
        got.first != 256u16 || got.second != 515u16) return 3u32;
    if (stack_wide(wide) != 0x112233445566778899aabbccddeeff3eu128) return 4u32;
    return 0u32;
}
