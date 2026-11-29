// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#if defined(__GNUC__)
#define CROSS_MS_ABI __attribute__((ms_abi))
#else
#define CROSS_MS_ABI
#endif

extern CROSS_MS_ABI unsigned gimple_aggregate_entry(unsigned);

typedef unsigned (__attribute__((sysv_abi)) *map)(unsigned);
struct __attribute__((packed)) reference { unsigned char tag; unsigned *pointer; map transform; };
extern struct reference gimple_reference_table[2];
extern unsigned __int128 gimple_wide_table[2];
extern long double gimple_extended_table[2];
extern __float128 gimple_quad_table[2];

int main(void) {
    if (gimple_reference_table[0].tag != 17 || *gimple_reference_table[0].pointer != 33 ||
        gimple_reference_table[1].tag != 23 || *gimple_reference_table[1].pointer != 22) return 10;
    if (gimple_reference_table[1].transform(91) != 92) return 14;
    if (gimple_wide_table[1] >> 64 != 0xf23456789abcdef0ULL ||
        (unsigned long long)gimple_wide_table[1] != 0x0123456789abcdefULL) return 11;
    if (!__builtin_signbit(gimple_extended_table[0]) ||
        gimple_extended_table[1] != 0x1.0000000000000002p0L) return 12;
    if (gimple_quad_table[0] != 0.5Q || gimple_quad_table[1] != -1.25Q) return 13;
    return (int)gimple_aggregate_entry(2);
}
