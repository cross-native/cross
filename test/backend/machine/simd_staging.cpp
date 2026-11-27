// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdint>
#include <cstdio>
#include <limits>

#if TEST_MS_ABI
#define ABI __attribute__((ms_abi))
#else
#define ABI __attribute__((sysv_abi))
#endif

extern "C" {
extern std::uint32_t simd_words[2][16];
extern std::uint64_t simd_quads[2][2];
extern float simd_singles[2][16];
extern double simd_doubles[8];
extern std::uint16_t simd_halfwords[2][16];
extern std::uint32_t simd_word_octet[8];
extern std::int32_t simd_masks[3][16];
extern std::int64_t simd_mask_quad[2];
extern float simd_octets[2][8];
extern double simd_pairs[2][2];
extern float simd_table[8];
extern float simd_lane_output[8];

ABI void simd_compare();
ABI void simd_shuffle();
ABI float simd_lanes(std::uintptr_t, float);
ABI void simd_insert_pair(double);
ABI void simd_broadcast_lane(std::uintptr_t);
ABI std::uint32_t simd_reduce_words(std::uint32_t);
ABI double simd_reduce_doubles(double);
ABI std::uint32_t simd_reduce_octet(std::uint32_t);
}

int main() {
    const auto require = [](bool condition, const char* operation, unsigned lane) {
        if (!condition) std::fprintf(stderr, "%s failed at lane %u\n", operation, lane);
        return condition;
    };
    bool correct = true;
    std::uint32_t xor_expected = 12;
    for (unsigned lane = 0; lane < 16; ++lane) {
        simd_words[0][lane] = (lane % 3 == 0 ? 0x80000000u : 0u) + 7 * lane;
        simd_words[1][lane] = (lane % 3 == 1 ? 0x80000000u : 0u) + 7 * lane;
        xor_expected ^= simd_words[0][lane];
        simd_singles[0][lane] = lane % 5 == 0
            ? std::numeric_limits<float>::quiet_NaN() : 12.0f - lane;
        simd_singles[1][lane] = lane - 3.0f;
        simd_halfwords[0][lane] = static_cast<std::uint16_t>(0xf12du - 0x807u * lane);
    }
    simd_quads[0][0] = 0x8000000000000000ULL;
    simd_quads[1][0] = 7;
    simd_quads[0][1] = 3;
    simd_quads[1][1] = 0xffffffffffffffffULL;
    simd_compare();
    simd_shuffle();
    for (unsigned lane = 0; lane < 16; ++lane) {
        correct &= require(simd_masks[0][lane] == -(simd_words[0][lane] <= simd_words[1][lane]),
                           "unsigned comparison", lane);
        correct &= require(simd_masks[1][lane] == -(simd_words[0][lane] != simd_words[1][lane]),
                           "inequality", lane);
        correct &= require(simd_masks[2][lane] == -(simd_singles[0][lane] > simd_singles[1][lane]),
                           "floating comparison", lane);
        const auto word = simd_halfwords[0][lane];
        correct &= require(simd_halfwords[1][lane] == static_cast<std::uint16_t>((word >> 8) | (word << 8)),
                           "byte shuffle", lane);
    }
    correct &= require(simd_mask_quad[0] == 0 && simd_mask_quad[1] == -1, "qword comparison", 0);
    correct &= require(simd_reduce_words(12) == xor_expected, "integer reduction", 0);

    double sum = 0.5;
    std::uint32_t octet_xor = 91;
    for (unsigned lane = 0; lane < 8; ++lane) {
        simd_word_octet[lane] = simd_words[0][lane];
        octet_xor ^= simd_word_octet[lane];
        simd_octets[0][lane] = 2.0f * lane - 3.0f;
        simd_table[lane] = lane - 0.5f;
        simd_doubles[lane] = lane % 3 == 0 ? 0x1p52 : lane % 3 == 1 ? 1.0 : -0x1p52;
        sum += simd_doubles[lane];
    }
    for (unsigned lane = 0; lane < 8; ++lane) {
        const auto element = -7.25f * (lane + 1);
        const auto expected = element + (lane == 6 ? element : simd_octets[0][6]);
        correct &= require(simd_lanes(lane, element) == expected, "lane extraction", lane);
        for (unsigned other = 0; other < 8; ++other)
            correct &= require(simd_octets[1][other] == (lane == other ? element : simd_octets[0][other]),
                               "lane insertion", other);
        simd_broadcast_lane(lane);
        correct &= require(simd_lane_output[lane] == simd_octets[0][1] + simd_table[lane],
                           "memory broadcast and lane store", lane);
    }
    correct &= require(simd_reduce_octet(91) == octet_xor, "AVX2-width reduction", 0);
    simd_pairs[0][0] = 2.5;
    simd_pairs[0][1] = -3.25;
    simd_insert_pair(5.75);
    correct &= require(simd_pairs[1][0] == 2.5 && simd_pairs[1][1] == 5.75, "constant lane insertion", 1);
    correct &= require(simd_reduce_doubles(0.5) == sum, "ordered reduction", 0);
    return correct ? 0 : 1;
}
