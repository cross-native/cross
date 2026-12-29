// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <emmintrin.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cstdint>
#include <cstring>
#include <initializer_list>

// Pass full registers so the unspecified halves of the two-lane
// arguments contain known values, including signaling NaNs.
extern "C" __m128i divide_pair(__m128i, __m128i);
extern "C" __m128i multiply_pair(__m128i, __m128i);
extern "C" __m128i truncate_pair(__m128i);
extern "C" __m128i convert_pair(__m128i);
extern "C" void sum_two(void*, void*);
extern "C" void sum_four(void*, void*);
extern "C" void sum_eight(void*, void*);
extern "C" __m128i fill_words(unsigned);
extern "C" __m128i set_word(__m128i, unsigned);
extern "C" unsigned get_word(__m128i);
extern "C" void quotient_bytes(void*, const void*, unsigned char);

static void* guarded(unsigned bytes) {
    const auto size = sysconf(_SC_PAGESIZE);
    const auto page = static_cast<char*>(mmap(nullptr, 2 * size, PROT_READ | PROT_WRITE,
                                              MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (page == MAP_FAILED || mprotect(page + size, size, PROT_NONE)) return nullptr;
    return page + size - bytes;
}

int main() {
    for (auto extra : {0u, 0x7f800001u, 0x7f7fffffu, 0x7f800000u}) {
        const auto a = _mm_set_epi32(extra, extra, 0x40800000, 0x40000000);
        const auto b = _mm_set_epi32(extra, extra, 0x40000000, 0x40000000);
        _mm_setcsr(0x1f80);
        if (_mm_cvtsi128_si64(divide_pair(a, b)) != 0x400000003f800000LL) return 1;
        if (_mm_cvtsi128_si64(multiply_pair(a, b)) != 0x4100000040800000LL) return 2;
        if (_mm_cvtsi128_si64(truncate_pair(a)) != 0x400000002LL) return 3;
        if (_mm_cvtsi128_si64(convert_pair(_mm_set_epi32(extra, extra, 4, 2))) != _mm_cvtsi128_si64(a)) return 4;
        if (_mm_getcsr() & 63) return 5;
    }
    // The scalar indefinite i64 has zero low bits. A direct CVTTPS2DQ
    // would instead leave 0x80000000 in each lane.
    if (_mm_cvtsi128_si64(truncate_pair(_mm_set1_epi32(0x7fc00000))) != 0) return 10;
    if (_mm_cvtsi128_si64(truncate_pair(_mm_set1_epi32(0x4f800000))) != 0) return 11;
    unsigned bytes = 2;
    for (auto add : {sum_two, sum_four, sum_eight}) {
        const auto p = static_cast<unsigned char*>(guarded(bytes));
        const auto q = guarded(bytes);
        if (!p || !q) return 6;
        std::memset(p, 10, bytes);
        std::memset(q, 32, bytes);
        add(p, q);
        for (unsigned i = 0; i < bytes; ++i)
            if (p[i] != 42) return 7;
        bytes *= 2;
    }
    alignas(4) unsigned char numerator[] = {14, 15, 30, 44};
    alignas(4) const unsigned char denominator[] = {2, 3, 6, 11};
    quotient_bytes(numerator, denominator, 37);
    if (numerator[0] != 7 || numerator[1] != 37 || numerator[2] != 5 || numerator[3] != 4) return 9;
    const auto result = set_word(fill_words(42), 17);
    if (get_word(result) != 42 || _mm_cvtsi128_si64(result) != 0x110000002aLL) return 8;
}
