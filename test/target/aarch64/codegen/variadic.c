// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <stdarg.h>

struct pair { unsigned long long a, b; };
extern unsigned cross_forward(unsigned, ...);
extern unsigned cross_stack(unsigned long long, unsigned long long, unsigned long long,
                            unsigned long long, unsigned long long, unsigned long long,
                            unsigned long long, unsigned long long, unsigned long long, ...);
extern unsigned cross_pair(struct pair, unsigned, ...);
extern unsigned long long cross_first(unsigned, ...);

unsigned c_vcheck(unsigned count, va_list ap) {
    va_list copy;
    va_copy(copy, ap);
    for (unsigned pass = 0; pass < 2; ++pass) {
        va_list *args = pass ? &copy : &ap;
        if (count == 3) {
            if (va_arg(*args, int) != -77) return 11;
            if (va_arg(*args, unsigned long long) != 0xfedcba9876543210ULL) return 12;
            if (va_arg(*args, __int128) != -(__int128)123456789) return 13;
        } else if (count == 20) {
            for (unsigned i = 0; i < 10; ++i) {
                if (va_arg(*args, double) != (double)i + 0.5) return 21 + i;
                if (va_arg(*args, unsigned long long) != i + 1) return 31 + i;
            }
        } else if (count == 30) {
            struct pair p = va_arg(*args, struct pair);
            if (p.a != 51 || p.b != 79) return 41;
        } else {
            for (unsigned i = 1; i <= count; ++i)
                if (va_arg(*args, unsigned long long) != i) return 50 + i;
        }
    }
    va_end(copy);
    return 0;
}
unsigned c_check(unsigned count, ...) {
    va_list ap;
    va_start(ap, count);
    unsigned result = c_vcheck(count, ap);
    va_end(ap);
    return result;
}
unsigned c_calls(void) {
    if (cross_forward(3, -77, 0xfedcba9876543210ULL, -(__int128)123456789)) return 1;
    if (cross_stack(1, 2, 3, 4, 5, 6, 7, 8, 9,
                    -77, 0xfedcba9876543210ULL, -(__int128)123456789)) return 2;
    if (cross_pair((struct pair){12, 34}, 3,
                   -77, 0xfedcba9876543210ULL, -(__int128)123456789)) return 3;
    if (cross_forward(20, 0.5, 1ULL, 1.5, 2ULL, 2.5, 3ULL, 3.5, 4ULL,
                      4.5, 5ULL, 5.5, 6ULL, 6.5, 7ULL, 7.5, 8ULL,
                      8.5, 9ULL, 9.5, 10ULL)) return 4;
    if (cross_forward(30, (struct pair){51, 79})) return 5;
    if (cross_first(71, 0x87654321abcdef01ULL) != 0x87654321abcdef01ULL) return 6;
    return 0;
}
