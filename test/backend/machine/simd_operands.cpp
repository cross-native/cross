// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdio>

extern "C" {
#if TEST_MS_ABI
[[gnu::ms_abi]]
#endif
void simd_pressure();
extern double simd_input[4][8];
extern double simd_output[4][8];
extern unsigned simd_iterations;

void simd_tick() {
    asm volatile("pxor %%xmm6, %%xmm6" : : : "xmm6");
}
#if CHECK_XMM
int check_ms(void (*callee)() __attribute__((ms_abi)));
#endif
}

int main() {
    simd_iterations = 5;
    for (int row = 0; row != 4; ++row)
        for (int lane = 0; lane != 8; ++lane)
            simd_input[row][lane] = 10 * row + lane;

#if CHECK_XMM
    if (!check_ms(simd_pressure)) return 1;
#else
    simd_pressure();
#endif
    for (int row = 0; row != 4; ++row) {
        for (int lane = 0; lane != 8; ++lane) {
            // Five rotations leave c, a, b. The updated b's were c, a, b, c, a.
            const auto expected = row < 3 ? simd_input[(row + 2) % 3][lane]
                                          : 130 + 11 * lane;
            if (simd_output[row][lane] != expected) {
                std::fprintf(stderr, "row %d lane %d: %.17g != %.17g\n",
                             row, lane, simd_output[row][lane], expected);
                return 2;
            }
        }
    }
    return 0;
}
