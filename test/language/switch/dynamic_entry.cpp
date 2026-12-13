// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef CROSS_ENTRY
#error "CROSS_ENTRY must name the Cross function under test"
#endif

extern "C" int CROSS_ENTRY(int);
extern "C" int dense_unreachable(int);
extern "C" int reordered(int);
extern "C" unsigned long long wide_range(unsigned long long);
extern "C" unsigned roll(unsigned, unsigned, unsigned);
extern "C" int no_default(int);
extern "C" int single_case(int);
extern "C" int selector_once();
extern "C" int evaluated_switch();
extern "C" int conditional_assume(unsigned, unsigned);

int main() {
    constexpr auto base = 0xf000000000000000ULL;
    const unsigned offsets[] = {0, 11, 3, 8, 9, 2, 7, 6, 1, 4, 5, 10, 12, 0};
    for (unsigned i = 0; i < 14; ++i) {
        if (wide_range(base + i) != base + i + offsets[i]) return 12;
        if (wide_range(i) != i) return 13;
    }
    const int values[] = {15, 21, 6, 3, 10, 13, 9, 5, 8, 19, 14, 11, 15};
    for (int op = -8; op <= 12; ++op) {
        const int value = op >= -4 && op <= 8 ? values[op + 4] : 21;
        if (reordered(op) != (value ^ op)) return 8;
    }
    if (reordered(0x7fffffff) != (21 ^ 0x7fffffff)) return 9;
    if (reordered(-2147483647 - 1) != (21 ^ (-2147483647 - 1))) return 10;
    if (roll(1, 5, 3) != 53 || roll(2, 3, 4) != 1875 ||
        roll(8, 6, 5) != 6u - 25u || roll(10, 7, 2) != 9) return 11;
    for (int op = -2; op <= 12; ++op) {
        const int dense = op >= 0 && op < 10
            ? (op % 2 == 0 ? op + 11 : op * 3) : -1;
        const int dispatch = op == 0 ? 13 : op == 1 ? 2 :
            op == 2 ? 12 : op == 3 ? 9 : 40;
        const int assumed = op >= 0 && op < 10 ? dense : 0;
        const int loop = op == 11 ? 0 : 3;
        const int expected = dispatch + dense + assumed + 20 + loop;
        if (CROSS_ENTRY(op) != expected) return 1;
        if (op >= 0 && op < 10 && dense_unreachable(op) != dense) return 2;
        if (no_default(op) != (op == 4 ? 44 : 0)) return 3;
        if (single_case(op) != (op == 1 ? 71 : 0)) return 4;
        if (conditional_assume(static_cast<unsigned>(op), 0) !=
            (op >= 0 && op < 10 ? dense : -3)) return 5;
    }
    if (selector_once() != 10 || selector_once() != 2) return 6;
    if (evaluated_switch() != 58) return 7;
    return 0;
}
