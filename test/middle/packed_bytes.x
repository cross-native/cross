// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u8 Bytes [[vector_size(16)]];

[[noinline]] global Bytes shift_uniform(in Bytes input, in u32 amount) {
    return input >> amount;
}

[[noinline]] global Bytes shift_lanes(in Bytes input, in Bytes amounts) {
    return input >> amounts;
}

[[noinline]] global Bytes divide_lanes(in Bytes input, in Bytes divisors) {
    return input / divisors;
}

global u32 test_main() {
    for (u32 start = 0; start != 256; start += 16) {
        Bytes numbers = 0;
        for (u32 lane = 0; lane != 16; ++lane) numbers[lane] = (u8)(start + lane);
        for (u32 shift = 0; shift != 32; ++shift) {
            Bytes amounts = 0;
            for (u32 lane = 0; lane != 16; ++lane) amounts[lane] = (u8)((shift + lane) & 31);
            Bytes uniform = shift_uniform(numbers, shift);
            Bytes varying = shift_lanes(numbers, amounts);
            for (u32 lane = 0; lane != 16; ++lane) {
                if (uniform[lane] != (start + lane) >> shift) return 1;
                if (varying[lane] != (start + lane) >> ((shift + lane) & 31)) return 2;
            }
        }
        for (u32 denominator = 1; denominator != 256; ++denominator) {
            Bytes divisors = 0;
            for (u32 lane = 0; lane != 16; ++lane) {
                const u32 divisor = (denominator + lane - 1) % 255 + 1;
                divisors[lane] = (u8)divisor;
            }
            Bytes quotients = divide_lanes(numbers, divisors);
            for (u32 lane = 0; lane != 16; ++lane) {
                const u32 divisor = (denominator + lane - 1) % 255 + 1;
                if (quotients[lane] != (start + lane) / divisor) return 3;
            }
        }
    }
    return 0;
}
