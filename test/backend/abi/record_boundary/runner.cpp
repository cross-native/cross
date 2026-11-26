// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdarg>
#include <cstdint>

struct Mixed {
    std::uint64_t integer;
    double floating;
};

extern "C" [[gnu::sysv_abi]] Mixed cross_mixed(Mixed item, Mixed other);

extern "C" [[gnu::sysv_abi]] Mixed host_mixed(Mixed item, Mixed other) {
    return {item.integer * 3 + other.integer, item.floating - other.floating};
}

#define SMALL_RECORD(BITS)                                                \
struct Small##BITS { std::uint##BITS##_t value; };                          \
extern "C" [[gnu::ms_abi]] Small##BITS cross_small_##BITS(Small##BITS);      \
extern "C" [[gnu::ms_abi]] Small##BITS host_small_##BITS(Small##BITS item) { \
    return {static_cast<std::uint##BITS##_t>(item.value + 7)};              \
}

SMALL_RECORD(8)
SMALL_RECORD(16)
SMALL_RECORD(32)
SMALL_RECORD(64)

struct Large {
    std::uint64_t first;
    double second;
    std::uint64_t third;
};

#define MEMORY_RECORD(ABI, NAME)                                          \
extern "C" [[gnu::ABI]] Large cross_memory_##NAME(Large, Large);            \
extern "C" [[gnu::ABI]] Large host_memory_##NAME(Large a, Large b) {        \
    return {a.first * 5 + b.first, a.second + b.second, a.third - b.third}; \
}

MEMORY_RECORD(sysv_abi, sysv)
MEMORY_RECORD(ms_abi, ms)

extern "C" [[gnu::sysv_abi]] double cross_variadic_sysv(double tag, ...);
extern "C" [[gnu::ms_abi]] double cross_variadic_ms(double tag, ...);
extern "C" [[gnu::sysv_abi]] double cross_variadic_caller(double seed);

extern "C" [[gnu::sysv_abi]] double host_variadic_sysv(double tag, ...) {
    std::va_list arguments;
    va_start(arguments, tag);
    const auto a = va_arg(arguments, double);
    const auto b = va_arg(arguments, double);
    const auto c = va_arg(arguments, double);
    const auto d = va_arg(arguments, std::uint64_t);
    va_end(arguments);
    return tag + a + 2 * b + 3 * c + 5 * d;
}

extern "C" [[gnu::ms_abi]] double host_variadic_ms(double tag, ...) {
    __builtin_ms_va_list arguments;
    __builtin_ms_va_start(arguments, tag);
    const auto a = __builtin_va_arg(arguments, double);
    const auto b = __builtin_va_arg(arguments, double);
    const auto c = __builtin_va_arg(arguments, double);
    const auto d = __builtin_va_arg(arguments, std::uint64_t);
    __builtin_ms_va_end(arguments);
    return tag + a + 2 * b + 3 * c + 5 * d;
}

extern "C" [[gnu::sysv_abi]] std::uint64_t cross_caller_copies(std::uint64_t);
extern "C" [[gnu::ms_abi]] std::uint64_t host_caller_copies(Large a, Large b) {
    volatile auto* first = &a.first;
    *first = a.first + 9;
    return a.first + b.first;
}

int main() {
    const auto mixed = cross_mixed({UINT64_C(0xDEADBEEF00000040), 0.25},
                                   {10, 3.5});
    if (mixed.integer != UINT64_C(0xDEADBEEF00000060) ||
        mixed.floating != 4.25) return 1;
    if (cross_small_8({0xA2}).value != 0xAE) return 2;
    if (cross_small_16({0xABC2}).value != 0xABCE) return 3;
    if (cross_small_32({0xFEDCABC2}).value != 0xFEDCABCE) return 4;
    if (cross_small_64({UINT64_C(0xFEDCBA98FEDCABC2)}).value !=
        UINT64_C(0xFEDCBA98FEDCABCE)) return 5;
    const Large left{100, 0.5, 7};
    const Large right{8, 2.25, 15};
    const auto sysv = cross_memory_sysv(left, right);
    const auto ms = cross_memory_ms(left, right);
    if (sysv.first != 143 || sysv.second != 5.0 || sysv.third != 8) return 6;
    if (ms.first != 143 || ms.second != 5.0 || ms.third != 8) return 7;
    if (cross_variadic_sysv(0.5, 1.25, 2.5, 3.75, UINT64_C(7)) != 53.0) return 8;
    if (cross_variadic_ms(0.5, 4.25, 5.5, 6.75, UINT64_C(11)) != 91.0) return 9;
    if (cross_variadic_caller(0.5) != 144.0) return 10;
    if (cross_caller_copies(13) != 74) return 11;
}
