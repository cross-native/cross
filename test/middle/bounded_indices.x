// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// An index plus a constant, zero-extended to address width, adds the
// constant after the extension where a mask, a dominating branch, or a
// loop's header test keeps the narrow sum from wrapping; where it may wrap,
// the wrapped index stays. test_entry returns zero when every element read
// matches, and AArch64 calls it through test_main; it runs with
// -fno-eval-calls, so that the calls run.

static u32 table[300];

// The expected values read through a volatile view, which no loop
// transformation rewrites.
static u32 element(in u32 k) {
    return ((volatile u32 *)table)[k];
}

// A zero-based index that the header keeps below a bound fixed before the
// loop stays a step below it in every pass, so the index plus up to one
// step does not wrap either.
[[noinline]] global u32 pair_sum(in const u32 *data, in u32 count) {
    u32 sum = 0u32;
    for (u32 k = 0u32; k < count; ++k) sum += data[k] ^ data[k + 1u32];
    return sum;
}

[[noinline]] global u32 pair_differences(in const u32 *data, in u32 count) {
    u32 sum = 0u32;
    for (u32 k = 0u32; k != count; ++k) {
        sum = sum * 3u32 + (data[k + 1u32] - data[k]);
    }
    return sum;
}

[[noinline]] global u32 stride_pairs(in const u32 *data, in u32 count) {
    u32 sum = 0u32;
    for (u32 k = 0u32; k < (count & ~1u32); k += 2u32) {
        sum += data[k] * data[k + 2u32];
    }
    return sum;
}

// Even when the increment may wrap, a strict comparison excludes the
// maximum index from the body, so the neighboring access cannot wrap.
[[noinline]] global u32 unmasked_stride_pairs(in const u32 *data, in u32 count) {
    u32 sum = 0u32;
    for (u32 k = 0u32; k < count; k += 2u32) sum += data[k] ^ data[k + 1u32];
    return sum;
}

// Two steps past an index below 0xffffffff wraps to zero or one.
[[noinline]] global u32 skip_pairs(in const u32 *data, in u32 count) {
    u32 sum = 0u32;
    for (u32 k = 0u32; k < count; ++k) sum += data[k + 2u32];
    return sum;
}

[[noinline]] global u32 wrapping_pair_tail(in const u32 *data, in u32 start, in u32 count) {
    u32 sum = 0u32;
    for (u32 k = start; k < count; ++k) sum += data[k + 2u32];
    return sum;
}

// A guard on a different index supplies no range for the access.
[[noinline]] global u32 unrelated_guard(in u32 selector, in const u32 *data, in u32 index) {
    if (selector < 64u32) return data[index + 1u32];
    return 0u32;
}

[[noinline]] global u32 next_after(in u32 i) {
    const u32 low = table[i];
    return i < 64u32 ? table[i + 1u32] - low : low;
}

[[noinline]] global u32 masked_next(in u32 i) {
    const u32 k = i & 127u32;
    return table[k + 3u32] ^ table[k];
}

[[noinline]] global u32 byte_next(in u8 i) {
    return i < 255u8 ? table[(u8)(i + 1u8)] : table[0];
}

// The sum may wrap to zero: the u8 index wraps as written.
[[noinline]] global u32 byte_wrapping(in u8 i) {
    return table[(u8)(i + 1u8)];
}

[[noinline]] global u32 short_next(in u16 i) {
    return i <= 200u16 ? table[(u16)(i + 99u16)] : 0u32;
}

// Rows based at different origins share a signed runtime index.
[[noinline]] global i32 advance_row(u8 *outp, const u8 *inrow, i32 start, i32 stop) {
    i32 i;
    for (i = start; i < stop; ++i)
        outp[i] = (u8)(inrow[i] + outp[i - start]);
    return i;
}

global u32 test_entry() {
    for (u32 k = 0u32; k < 300u32; ++k) table[k] = k * 2654435761u32;
    for (u32 i = 0u32; i < 130u32; ++i) {
        const u32 low = table[i];
        const u32 expected = i < 64u32 ? table[i + 1u32] - low : low;
        if (next_after(i) != expected) return 1u32;
    }
    for (u32 i = 0u32; i < 600u32; i += 7u32) {
        const u32 k = i & 127u32;
        if (masked_next(i) != (table[k + 3u32] ^ table[k])) return 2u32;
    }
    for (u32 i = 0u32; i < 256u32; ++i) {
        const u8 narrow = (u8)i;
        const u32 next = i < 255u32 ? table[i + 1u32] : table[0];
        if (byte_next(narrow) != next) return 3u32;
        if (byte_wrapping(narrow) != table[(i + 1u32) & 255u32]) return 4u32;
    }
    for (u32 i = 0u32; i < 220u32; ++i) {
        const u32 expected = i <= 200u32 ? table[i + 99u32] : 0u32;
        if (short_next((u16)i) != expected) return 5u32;
    }
    for (u32 count = 0u32; count < 70u32; ++count) {
        u32 pairs = 0u32;
        u32 differences = 0u32;
        u32 strides = 0u32;
        u32 skips = 0u32;
        u32 unmasked = 0u32;
        for (u32 k = 0u32; k < count; ++k) {
            pairs += element(k) ^ element(k + 1u32);
            differences = differences * 3u32 + (element(k + 1u32) - element(k));
            skips += element(k + 2u32);
            if ((k & 1u32) == 0u32) unmasked += element(k) ^ element(k + 1u32);
            if ((k & 1u32) == 0u32 && k + 1u32 < count) {
                strides += element(k) * element(k + 2u32);
            }
        }
        if (pair_sum(table, count) != pairs) return 6u32;
        if (pair_differences(table, count) != differences) return 7u32;
        if (stride_pairs(table, count) != strides) return 8u32;
        if (skip_pairs(table, count) != skips) return 9u32;
        if (unmasked_stride_pairs(table, count) != unmasked) return 11u32;
    }
    if (wrapping_pair_tail(table, 0xfffffffeu32, 0xffffffffu32) != element(0u32)) return 10u32;
    if (unrelated_guard(33u32, table + 1, 0xffffffffu32) != element(1u32) ||
        unrelated_guard(64u32, table + 1, 0xffffffffu32) != 0u32) return 12u32;
    u8 row[6] = { 10, 20, 30, 40, 50, 60 };
    u8 delta[6] = { 1, 2, 3, 4, 5, 6 };
    if (advance_row(row, delta, 2, 6) != 6 || row[4] != 18 || row[5] != 30)
        return 13u32;
    if (advance_row(row + 2, delta + 2, -2, 2) != 2 || row[0] != 14 || row[3] != 34)
        return 14u32;
    if (advance_row(row, delta, -2147483647 - 1, -2147483647 - 1) != -2147483647 - 1)
        return 15u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
