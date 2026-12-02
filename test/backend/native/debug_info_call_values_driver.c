// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef unsigned int u32;
extern volatile u32 seed, observed, escaped;
extern u32 exercise(u32), exercise_spill(u32);

#ifdef HOST
#include <stdio.h>
int main(void)
#elif defined(__aarch64__)
int test_main(void)
#else
int entry(void)
#endif
{
    seed = 0xfffffff5u;
    u32 first = exercise(4);
    const u32 actual = observed;
    seed = 13;
    u32 second = exercise_spill(6);
    const u32 spill = observed;
#ifdef HOST
    printf("outputs %u %u %u %u\n", actual, spill, first, second);
#endif
    return actual != ((0xfffffff5u ^ 0u) + 23u) || spill != 413u ||
           first != 0u || second != 58u;
}
