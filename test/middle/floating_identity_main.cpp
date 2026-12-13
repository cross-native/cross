// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <csignal>
#include <cstdlib>
#include <xmmintrin.h>

extern "C" unsigned apply(unsigned, unsigned);
extern "C" unsigned test_entry();

int main(int argc, char** argv) {
    // Mode 0 keeps subnormals, 1 flushes, 2 also traps on a denormal
    // operand or an invalid operation. Exercise each trap separately.
    const auto mode = std::atoi(argv[1]);
    const unsigned control = mode == 0 ? 0x1f80 : mode == 1 ? 0x9f80 : 0x9e00;
    if (argc == 4) {
        std::signal(SIGFPE, [](int) { std::_Exit(0); });
        _mm_setcsr(control);
        apply(std::atoi(argv[2]), std::atoi(argv[3]) ? 1U : 0xff800023U);
        return 100;
    }
    _mm_setcsr(control);
    if (mode == 0 && test_entry()) return 101;
    constexpr unsigned inputs[] = {0, 0x80000000, 1, 0x80000001, 0x7f800000,
                                   0xff800000, 0x7fc00023, 0xff800023};
    for (unsigned op = 0; op < 10; ++op) {
        for (auto word : inputs) {
            const bool tiny = (word & 0x7fffffff) == 1;
            const bool signaling = word == 0xff800023;
            if (mode == 2 && (tiny || signaling)) continue;
            auto expected = word;
            if (mode == 1 && tiny) expected &= 0x80000000;
            if (mode == 1 && signaling) expected |= 0x00400000;
            if (apply(op, word) != expected) return op + 1;
        }
    }
    return 0;
}
