// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct pair { unsigned long long lo, hi; };

#if defined(_MSC_VER) || defined(__MINGW64__)
#define ABI
#elif defined(TEST_WIN64)
#define ABI __attribute__((ms_abi))
#else
#define ABI
#endif

ABI struct pair c_tail_target(struct pair p, double f, unsigned a, unsigned b,
    unsigned c, unsigned d, unsigned e, unsigned g, unsigned h, unsigned i) {
    return (struct pair){p.lo + (unsigned)f + a * 2u + b + c + d + e + g + h + i,
                        p.hi + i};
}

#ifdef TEST_HOST
extern ABI int test_entry(void);
int main(void) { return test_entry(); }
#endif
