// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Independent live words leave one color for the loop's pointer or bound.
// A cheap loop constant must not displace the state kept across its calls.
struct bounds { i32 count; u32 *data; };
global volatile u32 inputs[32];
global volatile u32 samples[32];
global volatile u32 notice;

[[noinline, runtime_only]] global void observe(in u32 v) { notice = v; }

[[noinline]] global u32 pressure_scan(in const struct bounds *b, in u32 *output, in u32 seed) {
    u32 x0 = inputs[0];
    u32 x1 = inputs[1];
    u32 x2 = inputs[2];
    u32 x3 = inputs[3];
    u32 x4 = inputs[4];
    u32 x5 = inputs[5];
    u32 x6 = inputs[6];
    u32 x7 = inputs[7];
    u32 x8 = inputs[8];
    u32 x9 = inputs[9];
    u32 x10 = inputs[10];
    u32 x11 = inputs[11];
    u32 x12 = inputs[12];
    u32 x13 = inputs[13];
    u32 x14 = inputs[14];
    u32 x15 = inputs[15];
    u32 sum = seed;
    for (i32 i=0; i<b->count; i++) {
        u32 v = b->data[i];
        if (v == 31u32) *output = 3u32;
        sum = (sum ^ x0) * 3u32 + v;
        sum = (sum ^ x1) * 3u32 + v;
        sum = (sum ^ x2) * 3u32 + v;
        sum = (sum ^ x3) * 3u32 + v;
        sum = (sum ^ x4) * 3u32 + v;
        sum = (sum ^ x5) * 3u32 + v;
        sum = (sum ^ x6) * 3u32 + v;
        sum = (sum ^ x7) * 3u32 + v;
        sum = (sum ^ x8) * 3u32 + v;
        sum = (sum ^ x9) * 3u32 + v;
        sum = (sum ^ x10) * 3u32 + v;
        sum = (sum ^ x11) * 3u32 + v;
        sum = (sum ^ x12) * 3u32 + v;
        sum = (sum ^ x13) * 3u32 + v;
        sum = (sum ^ x14) * 3u32 + v;
        sum = (sum ^ x15) * 3u32 + v;
    }
    return sum;
}

[[noinline]] global u32 retain_state(in const u32 *data, in u32 count, in u32 seed) {
    u32 x0 = samples[0];
    u32 x1 = samples[1];
    u32 x2 = samples[2];
    u32 x3 = samples[3];
    u32 x4 = samples[4];
    u32 x5 = samples[5];
    u32 x6 = samples[6];
    u32 x7 = samples[7];
    u32 x8 = samples[8];
    u32 x9 = samples[9];
    u32 x10 = samples[10];
    u32 x11 = samples[11];
    u32 x12 = samples[12];
    u32 x13 = samples[13];
    u32 x14 = samples[14];
    u32 cold = samples[31];
    u32 sum = seed;
    observe(seed);
    for (u32 i = 0u32; i < count; i++) {
        u32 v = data[i];
        if (v == 4294967295u32) {
            observe(sum);
        }
        sum = (sum ^ x0) * 3u32 + v;
        sum = (sum ^ x1) * 3u32 + v;
        sum = (sum ^ x2) * 3u32 + v;
        sum = (sum ^ x3) * 3u32 + v;
        sum = (sum ^ x4) * 3u32 + v;
        sum = (sum ^ x5) * 3u32 + v;
        sum = (sum ^ x6) * 3u32 + v;
        sum = (sum ^ x7) * 3u32 + v;
        sum = (sum ^ x8) * 3u32 + v;
        sum = (sum ^ x9) * 3u32 + v;
        sum = (sum ^ x10) * 3u32 + v;
        sum = (sum ^ x11) * 3u32 + v;
        sum = (sum ^ x12) * 3u32 + v;
        sum = (sum ^ x13) * 3u32 + v;
        sum = (sum ^ x14) * 3u32 + v;
    }
    return sum + cold;
}

[[noinline]] global u32 retain_mask(in const u32 *data, in u32 count, in u32 seed) {
    u32 x0 = samples[0];
    u32 x1 = samples[1];
    u32 x2 = samples[2];
    u32 x3 = samples[3];
    u32 x4 = samples[4];
    u32 x5 = samples[5];
    u32 x6 = samples[6];
    u32 x7 = samples[7];
    u32 x8 = samples[8];
    u32 x9 = samples[9];
    u32 x10 = samples[10];
    u32 x11 = samples[11];
    u32 x12 = samples[12];
    u32 x13 = samples[13];
    u32 cold = samples[31];
    u32 sum = seed;
    observe(seed);
    for (u32 i = 0u32; i < count; i++) {
        u32 v = data[i];
        if (v == 4294967295u32) {
            observe(sum);
        }
        sum = (sum ^ x0) * 3u32 + v;
        sum = (sum ^ x1) * 3u32 + v;
        sum = (sum ^ x2) * 3u32 + v;
        sum = (sum ^ x3) * 3u32 + v;
        sum = (sum ^ x4) * 3u32 + v;
        sum = (sum ^ x5) * 3u32 + v;
        sum = (sum ^ x6) * 3u32 + v;
        sum = (sum ^ x7) * 3u32 + v;
        sum = (sum ^ x8) * 3u32 + v;
        sum = (sum ^ x9) * 3u32 + v;
        sum = (sum ^ x10) * 3u32 + v;
        sum = (sum ^ x11) * 3u32 + v;
        sum = (sum ^ x12) * 3u32 + v;
        sum = (sum ^ x13) * 3u32 + v;
        sum = sum ^ 324508639u32;
    }
    return sum + cold;
}

[[noinline, runtime_only]] global u32 update_word(in u32 a, in u32 b) {
    notice = a;
    return a + b;
}

[[noinline]] global u32 call_budget(in const u32 *data, in u32 count, in u32 bias) {
    u32 h0 = inputs[0];
    u32 h1 = inputs[1];
    u32 h2 = inputs[2];
    u32 h3 = inputs[3];
    u32 sum = 0u32;
    for (u32 i = 0u32; i < count; i++) {
        u32 v = update_word(data[i], sum);
        sum = (v & (bias >> 2u32)) ^ bias;
        sum = (sum ^ h0) + i;
        sum = (sum ^ h1) + i;
        sum = (sum ^ h2) + i;
        sum = (sum ^ h3) + i;
    }
    return sum;
}

// The references walk arrays rather than keeping independent scalar words.
[[noinline, runtime_only]] static u32 scan_reference(in const struct bounds *b,
                                                   in u32 *output, in u32 seed) {
    u32 sum = seed;
    for (i32 i = 0; i < b->count; i++) {
        u32 v = b->data[i];
        if (v == 31u32) *output = 3u32;
        for (u32 j = 0u32; j < 16u32; j++) sum = (sum ^ inputs[j]) * 3u32 + v;
    }
    return sum;
}

[[noinline, runtime_only]] static u32 state_reference(in const u32 *data,
                                                     in u32 count, in u32 seed) {
    u32 sum = seed;
    observe(seed);
    for (u32 i = 0u32; i < count; i++) {
        u32 v = data[i];
        if (v == 4294967295u32) observe(sum);
        for (u32 j = 0u32; j < 15u32; j++) sum = (sum ^ samples[j]) * 3u32 + v;
    }
    return sum + samples[31];
}

[[noinline, runtime_only]] static u32 mask_reference(in const u32 *data,
                                                    in u32 count, in u32 seed) {
    u32 sum = seed;
    observe(seed);
    for (u32 i = 0u32; i < count; i++) {
        u32 v = data[i];
        if (v == 4294967295u32) observe(sum);
        for (u32 j = 0u32; j < 14u32; j++) sum = (sum ^ samples[j]) * 3u32 + v;
        sum = sum ^ 324508639u32;
    }
    return sum + samples[31];
}

[[noinline, runtime_only]] static u32 budget_reference(in const u32 *data,
                                                      in u32 count, in u32 bias) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < count; i++) {
        sum = ((data[i] + sum) & (bias >> 2u32)) ^ bias;
        for (u32 j = 0u32; j < 4u32; j++) sum = (sum ^ inputs[j]) + i;
    }
    return sum;
}

global u32 test_entry() {
    u32 words[8] = {3u32, 31u32, 4294967295u32, 7u32, 11u32, 13u32, 17u32, 19u32};
    for (u32 j = 0u32; j < 32u32; j++) {
        inputs[j] = j * 17u32 + 3u32;
        samples[j] = j * 19u32 + 5u32;
    }
    for (u32 seed = 0u32; seed < 9u32; seed++) {
        for (i32 count = 0; count <= 8; count++) {
            struct bounds b;
            b.count = count;
            b.data = count == 0 ? (u32 *)1uptr : words;
            u32 output = 99u32;
            u32 expected = scan_reference(&b, &output, seed);
            u32 written = output;
            output = 99u32;
            if (pressure_scan(&b, &output, seed) != expected || output != written) return 1u32;
            b.count = count;
            expected = scan_reference(&b, (u32 *)&b.count, seed);
            i32 final_count = b.count;
            b.count = count;
            if (pressure_scan(&b, (u32 *)&b.count, seed) != expected || b.count != final_count) return 2u32;
            expected = state_reference(b.data, (u32)count, seed);
            written = notice;
            if (retain_state(b.data, (u32)count, seed) != expected || notice != written) return 3u32;
            expected = mask_reference(b.data, (u32)count, seed);
            written = notice;
            if (retain_mask(b.data, (u32)count, seed) != expected || notice != written) return 4u32;
            expected = budget_reference(b.data, (u32)count, seed * 17u32 + 7u32);
            notice = 85u32;
            if (call_budget(b.data, (u32)count, seed * 17u32 + 7u32) != expected) return 5u32;
            if (notice != (count == 0 ? 85u32 : words[count - 1])) return 6u32;
        }
    }
    return 0u32;
}
