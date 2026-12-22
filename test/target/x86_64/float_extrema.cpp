// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cassert>
#include <cfenv>
#include <cmath>
#include <cstdint>
#include <cstring>

#define DECLARE(T, S) \
extern "C" T lesser_##S(T, T), greater_##S(T, T), reversed_##S(T, T), tied_##S(T, T); \
extern "C" void low_##S(T*, const T*, uintptr_t), high_##S(T*, const T*, uintptr_t);
DECLARE(float, f32)
DECLARE(double, f64)

template<class T, class U> T bits(U source) {
    static_assert(sizeof(T) == sizeof(U));
    T result;
    std::memcpy(&result, &source, sizeof(T));
    return result;
}

template<class T, class U>
void check(U quiet, U signaling, T (*lesser)(T, T), T (*greater)(T, T),
           T (*reversed)(T, T), T (*tied)(T, T),
           void (*low)(T*, const T*, uintptr_t), void (*high)(T*, const T*, uintptr_t)) {
    const T values[] = {T(-4), T(2), T(-0.0), T(0), bits<T>(quiet), bits<T>(signaling)};
    alignas(64) T a[36], b[36], c[36];
    unsigned i = 0;
    for (T x : values) {
        for (T y : values) {
            a[i] = c[i] = x;
            b[i++] = y;
            std::feclearexcept(FE_ALL_EXCEPT);
            const auto result = lesser(x, y);
            const bool invalid = std::fetestexcept(FE_INVALID) != 0;
            assert(invalid == (std::isnan(x) || std::isnan(y)));
            assert(bits<U>(result) == (x < y ? bits<U>(x) : bits<U>(y)));
            assert(bits<U>(greater(x, y)) == (x > y ? bits<U>(x) : bits<U>(y)));
            assert(bits<U>(reversed(x, y)) == (x < y ? bits<U>(y) : bits<U>(x)));
            assert(bits<U>(tied(x, y)) == (x >= y ? bits<U>(x) : bits<U>(y)));
        }
    }
    low(a, b, 36);
    high(c, b, 36);
    i = 0;
    for (T x : values) {
        for (T y : values) {
            assert(bits<U>(a[i]) == (x < y ? bits<U>(x) : bits<U>(y)));
            assert(bits<U>(c[i]) == (x < y ? bits<U>(y) : bits<U>(x)));
            ++i;
        }
    }
}

int main() {
    check(0x7fc00013u, 0x7f800017u, lesser_f32, greater_f32, reversed_f32, tied_f32, low_f32, high_f32);
    check(0x7ff8000000000013ull, 0x7ff0000000000017ull, lesser_f64, greater_f64, reversed_f64, tied_f64,
          low_f64, high_f64);
}
