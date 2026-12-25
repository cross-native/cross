// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdint>
#include <cstdio>

#if defined(__GNUC__) || defined(__clang__)
#define CROSS_SYSV __attribute__((sysv_abi))
#define CROSS_MS __attribute__((ms_abi))
#define CROSS_GCC_STRUCT __attribute__((gcc_struct))
#else
#define CROSS_SYSV
#define CROSS_MS
#define CROSS_GCC_STRUCT
#endif

// LLVM returns an x87 value through a hidden pointer on Win64 even for a
// sysv_abi function, where the SysV psABI (and GCC) use st0.
#if defined(_WIN64) && defined(__clang__)
#define CROSS_HOST_SYSV_X87_RESULT 0
#else
#define CROSS_HOST_SYSV_X87_RESULT 1
#endif

struct pair_i32 { std::int32_t left, right; };
struct pair_f32 { float left, right; };
struct pair_f64 { double left, right; };
struct mixed32 { float floating; std::int32_t integer; };
struct split_mixed { std::uint64_t integer; double floating; };
struct triple_i64 { std::int64_t first, second, third; };

#pragma pack(push, 1)
struct packed_i64 { std::uint8_t tag; std::uint64_t value; };
#pragma pack(pop)
struct inner_bits { std::uint32_t low : 5; std::uint32_t high : 27; };
#pragma pack(push, 1)
struct odd_bits { std::uint8_t tag; inner_bits inner; std::uint8_t end; };
#pragma pack(pop)
#pragma pack(push, 2)
struct low_i64 { std::uint64_t value; };
struct odd_nested { std::uint16_t tag; low_i64 inner; std::uint16_t end; };
#pragma pack(pop)

struct three_bytes { std::uint8_t first, second, third; };
struct wrapped_f80 { long double value; };
struct bitfield_u32 { std::uint32_t ready : 1; std::uint32_t mode : 3; };
struct bitfield_mixed {
    std::uint32_t a : 3;
    std::int32_t b : 5;
    std::uint32_t c : 6;
};
struct CROSS_GCC_STRUCT bitfield_after_u8 {
    std::uint8_t x;
    std::uint32_t a : 3;
    std::uint32_t b : 5;
};
struct CROSS_GCC_STRUCT bitfield_after_u16 {
    std::uint16_t x;
    std::uint32_t a : 3;
    std::uint32_t b : 5;
};
struct CROSS_GCC_STRUCT bitfield_after_u32 {
    std::uint32_t x;
    std::uint32_t a : 3;
    std::uint32_t b : 5;
};
struct CROSS_GCC_STRUCT bitfield_with_tail {
    std::uint8_t x;
    std::uint32_t a : 3;
    std::uint8_t y;
};
union integer_or_float { std::uint64_t integer; double floating; };

extern "C" CROSS_SYSV pair_i32 cross_sysv_pair_i32(pair_i32);
extern "C" CROSS_SYSV pair_f32 cross_sysv_pair_f32(pair_f32);
extern "C" CROSS_SYSV pair_f64 cross_sysv_pair_f64(pair_f64);
extern "C" CROSS_SYSV mixed32 cross_sysv_mixed32(mixed32);
extern "C" CROSS_SYSV split_mixed cross_sysv_split_mixed(split_mixed);
extern "C" CROSS_SYSV triple_i64 cross_sysv_triple_i64(triple_i64);
extern "C" CROSS_SYSV packed_i64 cross_sysv_packed_i64(packed_i64);
extern "C" CROSS_SYSV odd_nested cross_sysv_odd_nested(odd_nested, unsigned);
extern "C" CROSS_SYSV odd_bits cross_sysv_odd_bits(odd_bits, unsigned);
extern "C" CROSS_SYSV wrapped_f80 cross_sysv_wrapped_f80(wrapped_f80);
extern "C" CROSS_SYSV integer_or_float cross_sysv_union(integer_or_float);
extern "C" CROSS_SYSV bitfield_u32 cross_sysv_bitfield_u32(bitfield_u32);
extern "C" CROSS_SYSV int cross_bitfield_mixed_size();
extern "C" CROSS_SYSV int cross_bitfield_mixed_sizes();
extern "C" CROSS_SYSV int cross_sysv_bitfield_mixed(bitfield_mixed);
extern "C" CROSS_SYSV int cross_sysv_bitfield_after_u8(bitfield_after_u8);
extern "C" CROSS_SYSV int cross_sysv_bitfield_after_u16(bitfield_after_u16);
extern "C" CROSS_SYSV bitfield_with_tail
    cross_sysv_bitfield_with_tail(bitfield_with_tail);
extern "C" CROSS_MS pair_i32 cross_ms_pair_i32(pair_i32);
extern "C" CROSS_MS three_bytes cross_ms_three_bytes(three_bytes);
extern "C" CROSS_MS triple_i64 cross_ms_triple_i64(triple_i64);
extern "C" CROSS_MS bitfield_u32 cross_ms_bitfield_u32(bitfield_u32);
extern "C" CROSS_MS int cross_ms_bitfield_mixed(bitfield_mixed);
extern "C" int cross_aggregate_calls();

int main() {
    static_assert(sizeof(bitfield_u32) == 4);
    static_assert(sizeof(bitfield_mixed) == 4);
    static_assert(sizeof(bitfield_after_u8) == 4);
    static_assert(sizeof(bitfield_after_u16) == 4);
    static_assert(sizeof(bitfield_after_u32) == 8);
    static_assert(sizeof(bitfield_with_tail) == 4);
    const auto sysv_bitfields = cross_sysv_bitfield_u32({1, 3});
    const auto ms_bitfields = cross_ms_bitfield_u32({1, 3});
    const auto sysv_mixed_bits = cross_sysv_bitfield_mixed({5, -3, 33});
    const auto ms_mixed_bits = cross_ms_bitfield_mixed({5, -3, 33});
    const auto after_u8 = cross_sysv_bitfield_after_u8({7, 5, 17});
    const auto after_u16 = cross_sysv_bitfield_after_u16({0x1234, 5, 17});
    const auto with_tail = cross_sysv_bitfield_with_tail({7, 5, 9});
    const auto i32 = cross_sysv_pair_i32({10, 20});
    const auto f32 = cross_sysv_pair_f32({1.5f, 2.5f});
    const auto f64 = cross_sysv_pair_f64({3.5, 4.5});
    const auto mixed = cross_sysv_mixed32({5.5f, 6});
    const auto split = cross_sysv_split_mixed({7, 8.5});
    const auto large = cross_sysv_triple_i64({7, 8, 9});
    const auto packed = cross_sysv_packed_i64({10, 11});
    const auto nested = cross_sysv_odd_nested({12, {0x123456789abull}, 13}, 5);
    const auto bits = cross_sysv_odd_bits({12, {9, 0x7123456}, 13}, 5);
#if CROSS_HOST_SYSV_X87_RESULT
    const auto f80 = cross_sysv_wrapped_f80({1.25L});
#endif
    integer_or_float union_input{};
    union_input.integer = 12;
    const auto union_value = cross_sysv_union(union_input);
    const auto ms_i32 = cross_ms_pair_i32({12, 13});
    const auto ms_odd = cross_ms_three_bytes({14, 15, 16});
    const auto ms_large = cross_ms_triple_i64({17, 18, 19});
    const auto internal_calls = cross_aggregate_calls();

    unsigned failures = 0;
    const auto check = [&](bool condition, const char* name) {
        if (!condition) {
            std::fprintf(stderr, "aggregate ABI mismatch: %s\n", name);
            ++failures;
        }
    };
    check(sysv_bitfields.ready == 0 && sysv_bitfields.mode == 5,
          "SysV u32 bit-field carrier");
    check(ms_bitfields.ready == 0 && ms_bitfields.mode == 5,
          "Win64 u32 bit-field carrier");
    check(sysv_mixed_bits == 1, "SysV mixed-sign bit-field carrier");
    check(ms_mixed_bits == 1, "Win64 mixed-sign bit-field carrier");
    check(cross_bitfield_mixed_size() == sizeof(bitfield_mixed),
          "mixed-sign bit-field size");
    check(cross_bitfield_mixed_sizes() == 1, "mixed-member bit-field sizes");
    check(after_u8 == 1, "SysV bit-field after u8");
    check(after_u16 == 1, "SysV bit-field after u16");
    check(with_tail.x == 7 && with_tail.a == 6 && with_tail.y == 23,
          "SysV bit-field with following member");
    check(i32.left == 11 && i32.right == 22, "SysV two i32");
    check(f32.left == 2.5f && f32.right == 4.5f, "SysV two f32");
    check(f64.left == 4.5 && f64.right == 6.5, "SysV two f64");
    check(mixed.floating == 6.5f && mixed.integer == 8, "SysV mixed");
    check(split.integer == 9 && split.floating == 11.5,
          "SysV split integer/SSE");
    check(large.first == 8 && large.second == 10 && large.third == 12,
          "SysV memory");
    check(packed.tag == 11 && packed.value == 13, "SysV packed");
    check(nested.tag == 12 && nested.inner.value == 0x123456789b0ull && nested.end == 12,
          "SysV member misaligned by its structure's place");
    check(bits.tag == 12 && bits.inner.low == 9 && bits.inner.high == 0x712345b && bits.end == 12,
          "SysV bit-fields at an odd byte");
#if CROSS_HOST_SYSV_X87_RESULT
    check(f80.value == 2.25L, "SysV x87 aggregate in st0");
#endif
    check(union_value.integer == 16, "SysV union merge");
    check(ms_i32.left == 15 && ms_i32.right == 17, "Win64 eight-byte");
    check(ms_odd.first == 15 && ms_odd.second == 17 && ms_odd.third == 19,
          "Win64 odd-size indirect");
    check(ms_large.first == 21 && ms_large.second == 23 &&
              ms_large.third == 25,
          "Win64 large indirect");
    check(internal_calls == 12, "Cross call sites");
    return failures != 0;
}
