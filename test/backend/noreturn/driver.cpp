// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdint>
#include <cstdlib>

extern "C" std::uint64_t __attribute__((ms_abi)) choose(std::uint64_t, std::uint64_t);
extern "C" void __attribute__((ms_abi)) sink(std::uint64_t value) {
    static unsigned calls;
    if (value != 0x123456789abcdef0ULL) std::exit(1);
    if (++calls == 64) std::exit(0);
}
int main() {
    if (choose(41, 0) != 42) return 2;
    choose(0x123456789abcde00ULL, 0xf0);
    return 3;
}
