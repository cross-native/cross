// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <cstdint>

extern "C" [[gnu::ms_abi]] std::uint64_t many_exits(double, std::uint64_t);
extern "C" [[gnu::ms_abi]] std::uint64_t one_exit(double, std::uint64_t);

extern "C" [[gnu::ms_abi]] std::uint64_t simd_save_pulse(std::uint64_t input) {
    asm volatile(
        "pxor %%xmm0, %%xmm0\n\t"
        "pxor %%xmm1, %%xmm1\n\t"
        "pxor %%xmm2, %%xmm2\n\t"
        "pxor %%xmm3, %%xmm3\n\t"
        "pxor %%xmm4, %%xmm4\n\t"
        "pxor %%xmm5, %%xmm5"
        ::: "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5");
    return input * 2 + 7;
}

int main() {
    for (std::uint64_t mode = 0; mode < 5; ++mode) {
        const auto expected = mode * 2 + 7 + (mode < 4 ? mode + 1 : 15);
        if (many_exits(5.0, mode) != expected) return 1;
    }

    const std::array<std::uint64_t, 2> expected = {
        UINT64_C(0x1020304050607080), UINT64_C(0xf1e2d3c4b5a69788)};
    std::array<std::uint64_t, 2> actual{};
    // The MS ABI callee uses XMM6 for a value live across simd_save_pulse.
    // The caller's two distinct halves must both survive.
    asm volatile("movdqu %0, %%xmm6" :: "m"(expected) : "xmm6");
    const auto value = one_exit(5.0, 8);
    asm volatile("movdqu %%xmm6, %0" : "=m"(actual));
    return value == 38 && actual == expected ? 0 : 2;
}
