// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 sample_word = 17u32;
global u32 sample_other = 29u32;
global u8 sample_byte = 3u8;
global u32 observed = 0u32;

[[noinline, runtime_only, weak]]
global u32 sample_call(in u32 value) {
    observed += value;
    return value * 3u32 + 1u32;
}

[[noinline, runtime_only]]
global u32 sample_slots(in u32 n) {
    u32 a = sample_call(n + 1u32);
    u32 b = sample_call(n + 2u32);
    u32 c = sample_call(n + 3u32);
    u32 d = sample_call(n + 4u32);
    u32 e = sample_call(n + 5u32);
    u32 f = sample_call(n + 6u32);
    u32 g = sample_call(n + 7u32);
    u32 h = sample_call(n + 8u32);
    u32 i = sample_call(n + 9u32);
    u32 j = sample_call(n + 10u32);
    for (u32 k = 0u32; k < n; ++k) {
        a += sample_call(sample_byte);
        b += sample_word;
        c += sample_word;
        d += sample_other;
        e += sample_call(sample_byte);
        f += sample_word;
        g += sample_word;
        h += sample_other;
        i += sample_call(k);
        j += k;
    }
    return a + b + c + d + e + f + g + h + i + j;
}

global u32 slot_word_0 = 1u32;
global u32 slot_word_1 = 2u32;
global u32 slot_word_2 = 3u32;
global u32 slot_word_3 = 4u32;
global u32 slot_word_4 = 5u32;
global u32 slot_word_5 = 6u32;
global u32 slot_word_6 = 7u32;
global u32 slot_word_7 = 8u32;
global u32 slot_word_8 = 9u32;
global u32 slot_word_9 = 10u32;
global u32 slot_word_10 = 11u32;
global u32 slot_word_11 = 12u32;
global u32 slot_word_12 = 13u32;
global u32 slot_word_13 = 14u32;
global u32 slot_word_14 = 15u32;
global u32 slot_word_15 = 16u32;
global u32 slot_word_16 = 17u32;
global u32 slot_word_17 = 18u32;
global u32 slot_word_18 = 19u32;
global u32 slot_word_19 = 20u32;
global u32 slot_word_20 = 21u32;
global u32 slot_word_21 = 22u32;
global u32 slot_word_22 = 23u32;
global u32 slot_word_23 = 24u32;
global u32 slot_word_24 = 25u32;
global u32 slot_word_25 = 26u32;
global u32 slot_word_26 = 27u32;
global u32 slot_word_27 = 28u32;
global u32 slot_word_28 = 29u32;
global u32 slot_word_29 = 30u32;
global u32 slot_word_30 = 31u32;
global u32 slot_word_31 = 32u32;

[[noinline, runtime_only]]
global u32 repeated_slots() {
    u32 total = 0u32;
    total += sample_call(slot_word_0);
    total += sample_call(slot_word_1);
    total += sample_call(slot_word_2);
    total += sample_call(slot_word_3);
    total += sample_call(slot_word_4);
    total += sample_call(slot_word_5);
    total += sample_call(slot_word_6);
    total += sample_call(slot_word_7);
    total += sample_call(slot_word_8);
    total += sample_call(slot_word_9);
    total += sample_call(slot_word_10);
    total += sample_call(slot_word_11);
    total += sample_call(slot_word_12);
    total += sample_call(slot_word_13);
    total += sample_call(slot_word_14);
    total += sample_call(slot_word_15);
    total += sample_call(slot_word_16);
    total += sample_call(slot_word_17);
    total += sample_call(slot_word_18);
    total += sample_call(slot_word_19);
    total += sample_call(slot_word_20);
    total += sample_call(slot_word_21);
    total += sample_call(slot_word_22);
    total += sample_call(slot_word_23);
    total += sample_call(slot_word_24);
    total += sample_call(slot_word_25);
    total += sample_call(slot_word_26);
    total += sample_call(slot_word_27);
    total += sample_call(slot_word_28);
    total += sample_call(slot_word_29);
    total += sample_call(slot_word_30);
    total += sample_call(slot_word_31);
    total += sample_call(slot_word_0);
    total += sample_call(slot_word_1);
    total += sample_call(slot_word_2);
    total += sample_call(slot_word_3);
    total += sample_call(slot_word_4);
    total += sample_call(slot_word_5);
    total += sample_call(slot_word_6);
    total += sample_call(slot_word_7);
    total += sample_call(slot_word_8);
    total += sample_call(slot_word_9);
    total += sample_call(slot_word_10);
    total += sample_call(slot_word_11);
    total += sample_call(slot_word_12);
    total += sample_call(slot_word_13);
    total += sample_call(slot_word_14);
    total += sample_call(slot_word_15);
    total += sample_call(slot_word_16);
    total += sample_call(slot_word_17);
    total += sample_call(slot_word_18);
    total += sample_call(slot_word_19);
    total += sample_call(slot_word_20);
    total += sample_call(slot_word_21);
    total += sample_call(slot_word_22);
    total += sample_call(slot_word_23);
    total += sample_call(slot_word_24);
    total += sample_call(slot_word_25);
    total += sample_call(slot_word_26);
    total += sample_call(slot_word_27);
    total += sample_call(slot_word_28);
    total += sample_call(slot_word_29);
    total += sample_call(slot_word_30);
    total += sample_call(slot_word_31);
    return total;
}

global u32 test_entry() {
    // C reference: sum(3*(n+i)+1, i=1..10) +
    // sum(10+17+17+29+10+17+17+29+3*k+1+k, k=0..n-1).
    if (sample_slots(4u32) != 907u32) return 1u32;
    if (sample_slots(0u32) != 175u32) return 2u32;
    if (observed != 180u32) return 3u32;
    if (repeated_slots() != 3232u32) return 4u32;
    if (observed != 1236u32) return 5u32;
    return 0u32;
}
global u32 test_main() { return test_entry(); }
