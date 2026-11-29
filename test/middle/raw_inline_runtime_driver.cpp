// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdint>
#include <cstring>
#include <limits>
#include <initializer_list>

#if defined(_WIN32)
#define CROSS_ABI __attribute__((ms_abi))
#else
#define CROSS_ABI __attribute__((sysv_abi))
#endif

extern "C" CROSS_ABI std::uint64_t raw_inline_mix_entry(std::uint64_t);
extern "C" CROSS_ABI std::uint64_t raw_inline_copyin_entry(std::uint64_t);
extern "C" CROSS_ABI std::uint64_t raw_inline_structured_entry(std::uint64_t);
extern "C" CROSS_ABI std::uint64_t raw_inline_load_entry(std::uint64_t*);
extern "C" CROSS_ABI void raw_inline_store_entry(std::uint64_t, std::uint64_t*);
extern "C" CROSS_ABI std::uint64_t raw_inline_bump_memory_entry(
    std::uint64_t*, std::uint64_t);
extern "C" CROSS_ABI double raw_inline_bump_float_memory_entry(double*, double);
extern "C" CROSS_ABI std::uint64_t raw_inline_divide_entry(std::uint64_t,
                                                            std::uint64_t);
extern "C" CROSS_ABI double raw_inline_affine_entry(double, double*);
extern "C" CROSS_ABI float raw_inline_scale_entry(float);
extern "C" CROSS_ABI void raw_inline_store_float_entry(double, double*);
extern "C" CROSS_ABI std::uint64_t raw_inline_floating_mask_entry(double);
extern "C" CROSS_ABI std::uint64_t raw_inline_reverse_difference_entry(
    std::uint64_t, std::uint64_t);
extern "C" CROSS_ABI double raw_inline_reverse_float_entry(double, double*);
extern "C" CROSS_ABI std::uint64_t raw_inline_floating_truth_entry(double);
extern "C" CROSS_ABI std::uint64_t raw_inline_double_integer_entry(
    std::uint64_t);
extern "C" CROSS_ABI double raw_inline_double_float_entry(double);
extern "C" CROSS_ABI std::uint64_t raw_inline_f32_is_less_entry(float);

constexpr std::uint64_t mix(std::uint64_t value) {
    value ^= value >> 17;
    return value * UINT64_C(0x9e3779b97f4a7c15);
}

constexpr std::uint64_t structured(std::uint64_t value) {
    value = value < 4 ? value + 10 : value ^ 3;
    for (std::uint64_t iteration = 0; iteration < 3; ++iteration) {
        value += iteration;
    }
    return value + 20;
}

std::uint64_t floating_mask(double value) {
    std::uint64_t mask = 0;
    if (value == 0.0) mask |= 1;
    if (value != value) mask |= 2;
    if (value < 1.0) mask |= 4;
    if (value <= 1.0) mask |= 8;
    if (value > 1.0) mask |= 16;
    if (value >= 1.0) mask |= 32;
    return mask;
}

extern "C" CROSS_ABI std::uint64_t raw_jump_entry();

extern "C" CROSS_ABI double entry_u32_to_f64(std::uint32_t);
extern "C" CROSS_ABI float entry_u64_to_f32(std::uint64_t);
extern "C" CROSS_ABI std::uint64_t entry_f64_to_u64(double);
extern "C" CROSS_ABI std::int32_t entry_f32_to_i32(float);
extern "C" CROSS_ABI double entry_f32_to_f64(float);
extern "C" CROSS_ABI float entry_f64_to_f32(double);
extern "C" CROSS_ABI float entry_i8_to_f32(std::int8_t);

extern "C" CROSS_ABI double raw_math_entry(double, double);
extern "C" CROSS_ABI std::uint32_t raw_count_entry(std::uint32_t, std::uint32_t);

extern "C" CROSS_ABI double raw_mixed_entry(std::uint32_t, float);

extern "C" CROSS_ABI std::uint8_t* raw_move_entry(std::uint8_t*, std::uint8_t*, std::uintptr_t);
extern "C" CROSS_ABI std::uint8_t* raw_fill_copy_entry(std::uint8_t*, std::uint8_t*, std::uintptr_t);

int main() {
    std::uint8_t bytes[]{0, 1, 2, 3, 4, 5, 6, 7};
    std::uint8_t expected[sizeof(bytes)];
    std::memcpy(expected, bytes, sizeof(bytes));
    for (auto offset : {2, -1, 0}) {
        auto dst = offset > 0 ? offset : 0;
        auto src = offset < 0 ? -offset : 0;
        std::memmove(expected + dst, expected + src, 6);
        if (raw_move_entry(bytes + dst, bytes + src, 6) != bytes + dst ||
            std::memcmp(bytes, expected, sizeof(bytes))) return 76;
    }
    if (raw_move_entry(nullptr, nullptr, 0) != nullptr) return 77;
    if (raw_fill_copy_entry(bytes, bytes + 4, 3) != bytes) return 78;
    for (unsigned i = 0; i < 3; ++i)
        if (bytes[i] != 0xa7 || bytes[i + 4] != 0xa7) return 79;
    if (raw_mixed_entry(0xffffffffu, 0.5f) != 4294967295.5 || raw_mixed_entry(0, 1.0f) != 0) return 75;
    if (raw_math_entry(-9.0, 7.0) != 3.0 || raw_math_entry(-9.0, -2.0) != -3.0) return 73;
    if (raw_count_entry(0, 7) != 5 || raw_count_entry(1, 4) != 0) return 74;
    if (entry_u32_to_f64(0xffffffffu) != static_cast<double>(0xffffffffu)) return 72;
    if (entry_u64_to_f32(UINT64_C(0xc000000000123455)) != static_cast<float>(UINT64_C(0xc000000000123455))) return 72;
    if (entry_f64_to_u64(0x1.fffffffffffp63) != static_cast<std::uint64_t>(0x1.fffffffffffp63)) return 72;
    if (entry_f32_to_i32(-123.75f) != static_cast<std::int32_t>(-123.75f)) return 72;
    if (entry_f32_to_f64(-0.125f) != static_cast<double>(-0.125f)) return 72;
    if (entry_f64_to_f32(1.000000199) != static_cast<float>(1.000000199)) return 72;
    if (entry_i8_to_f32(-119) != static_cast<float>(-119)) return 72;
    if (raw_jump_entry() != 142) return 71;
    constexpr std::uint64_t input = UINT64_C(0xfedcba9876543210);
    if (raw_inline_mix_entry(input) != mix(input) ||
        raw_inline_structured_entry(2) != structured(2) ||
        raw_inline_structured_entry(20) != structured(20)) {
        return 1;
    }
    if (raw_inline_copyin_entry(7) != 23) return 18;
    std::uint64_t memory = 37;
    if (raw_inline_load_entry(&memory) != 42) return 2;
    raw_inline_store_entry(input, &memory);
    if (memory != mix(input)) return 3;
    if (raw_inline_bump_memory_entry(&memory, 7) != mix(input) + 7 ||
        memory != mix(input) + 7) return 16;
    double float_memory = 2.5;
    if (raw_inline_bump_float_memory_entry(&float_memory, 1.25) != 3.75 ||
        float_memory != 3.75) return 17;
    if (raw_inline_divide_entry(100, 9) != 12) return 4;
    double bias = 0.75;
    if (raw_inline_affine_entry(4.0, &bias) != 4.0 * 1.5 + bias) return 5;
    if (raw_inline_scale_entry(8.0f) != 8.0f * 1.25f) return 6;
    raw_inline_store_float_entry(3.0, &bias);
    if (bias != 3.0 + 2.25) return 7;
    const double values[]{-2.0, 0.0, 1.0, 2.0,
                          std::numeric_limits<double>::quiet_NaN()};
    for (double value : values) {
        if (raw_inline_floating_mask_entry(value) != floating_mask(value)) {
            return 8;
        }
    }
    if (raw_inline_reverse_difference_entry(11, 37) != 26) return 9;
    double source = 17.5;
    if (raw_inline_reverse_float_entry(2.25, &source) != source - 2.25) {
        return 10;
    }
    for (double value : values) {
        const auto expected = value != 0.0 ? UINT64_C(3) : UINT64_C(0);
        if (raw_inline_floating_truth_entry(value) != expected) return 11;
    }
    if (raw_inline_floating_truth_entry(-0.0) != 0) return 12;
    if (raw_inline_double_integer_entry(23) != 46) return 13;
    if (raw_inline_double_float_entry(2.75) != 5.5) return 14;
    const float f32_values[]{-2.0f, 0.0f, 1.0f, 2.0f,
                             std::numeric_limits<float>::quiet_NaN()};
    for (float value : f32_values) {
        if (raw_inline_f32_is_less_entry(value) !=
            static_cast<std::uint64_t>(value < 1.0f)) {
            return 15;
        }
    }
    return 0;
}
