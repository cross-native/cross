// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cassert>
#include <cfenv>
#include <cstdint>
#include <cstring>

using F = long double;
extern "C" {
F poly(F, const F*);
F norm(const F*, unsigned);
F choose(F, F, F);
F swap_loop(F, F, unsigned);
F through_call(F, F);
F pressure(const F*, unsigned);
F signs(F, F);
F self(F);
F scaled(F, int);
F tiny(F);
F reciprocal(F);
F adjusted(F);
F external(F x, F y) {
    unsigned short sw;
    asm volatile("fnstsw %0" : "=m"(sw));
    assert((sw & 0x3800) == 0);
    return x - y;
}
}

int main() {
    F a[60], sum = 0;
    for (unsigned i = 0; i < 60; ++i) {
        assert(norm(a, i) == sum);
        a[i] = i + 1;
        sum += a[i] * a[i];
        assert(swap_loop(7, 3, i) == (i % 2 ? -4 : 4));
        assert(through_call(i + 7, i + 2) == 2 * i + 4);
    }
    assert(poly(2, a) == 57);
    assert(self(-2) == -2);
    assert(adjusted(3) == 1);
    assert(reciprocal(-4) == -0.25L);
    assert(scaled(1, -3) == -3.375L + 0x1.00000001p0L);
    asm volatile("fnclex");
    const auto small = tiny(1);
    unsigned short status;
    asm volatile("fnstsw %0" : "=m"(status));
    assert(!(status & 0x3f));
    assert(small == 0x1p-140L);
    assert(choose(7, 3, 2) == 6);
    assert(choose(4, 3, 5) == 6);
    assert(pressure(a, 0) == (2 + 12) - (30 - 56) + 0.9L);
    assert(pressure(a, 1) == (-14 + 12) - (30 - 400) + 0.9L);
    assert(signs(0.0L, -0.0L) == 0);
    // Extended transfers preserve even a signaling NaN payload.
    const std::uint64_t bits[] = {0x8000000000000001ULL, 0x7fff};
    F x;
    std::memcpy(&x, bits, 10);
    std::feclearexcept(FE_ALL_EXCEPT);
    F y = signs(x, 1);
    assert(std::fetestexcept(FE_INVALID));
    assert(std::memcmp(&y, bits, 9) == 0);
    assert(reinterpret_cast<const unsigned char*>(&y)[9] == 0xff);
    std::feclearexcept(FE_ALL_EXCEPT);
    assert(choose(1, 1, 1) > 1);
    assert(std::fetestexcept(FE_DIVBYZERO));
}
