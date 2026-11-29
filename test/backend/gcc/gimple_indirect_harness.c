// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <stdarg.h>

#if defined(__GNUC__)
#define CROSS_MS_ABI __attribute__((ms_abi))
#else
#define CROSS_MS_ABI
#endif

extern CROSS_MS_ABI unsigned gimple_indirect_entry(unsigned);

typedef unsigned (__attribute__((sysv_abi)) *callback)(unsigned, ...);
extern CROSS_MS_ABI unsigned gimple_variadic_entry(callback, unsigned char, float);

static __attribute__((sysv_abi)) unsigned inspect(unsigned kind, ...) {
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, kind);
    unsigned result = 1;
    if (kind == 1) result = va_arg(args, int) == 193 ? 2 : 0;
    if (kind == 2) {
        const double real = va_arg(args, double);
        result = real == -1.25 && va_arg(args, unsigned long long) == 40000000000ULL ? 4 : 0;
    }
    __builtin_sysv_va_end(args);
    return result;
}

int main(void) {
    // twice(5) + twice(1) + square(3) + 100 and square(4) + 2 + 9 + 100.
    if (gimple_variadic_entry(inspect, 193, -1.25f) != 7) return 2;
    return gimple_indirect_entry(5) == 121 && gimple_indirect_entry(4) == 127
               ? 0
               : 1;
}
