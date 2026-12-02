// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifdef TRAP
#include <csignal>
#include <cstdlib>
#endif

extern "C" int test_entry();

extern "C" void clear_status() {
    asm volatile("fnclex");
}

extern "C" unsigned short status() {
    unsigned short result;
    asm volatile("fnstsw %0" : "=a"(result));
    return result;
}

int main() {
#if defined(TRAP)
    std::signal(SIGFPE, [](int) { std::_Exit(0); });
    constexpr unsigned short initial = 0x035f;
#elif defined(_WIN32)
    // Exercise the Win64 entry precision even if the test launcher changed it.
    constexpr unsigned short initial = 0x027f;
#else
    constexpr unsigned short initial = 0x037f;
#endif
    asm volatile("fldcw %0" : : "m"(initial));
    const int result = test_entry();
    unsigned short final;
    asm volatile("fnstcw %0" : "=m"(final));
    return final == initial ? result : 100;
}
