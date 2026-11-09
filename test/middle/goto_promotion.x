// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Locals of a function with direct goto labels live in registers: walk's
// loop leaves through a goto, and its sum and counter reach the label from
// the loop and from after it. dispatch takes the addresses of its labels,
// whose blocks a computed goto enters, and keeps its locals in memory.
// test_entry returns zero when every result matches the C reference in
// the comments, or the number of the first that differs; AArch64 calls it
// through test_main.

global u32 values[10] = {4u32, 9u32, 2u32, 7u32, 0u32, 5u32, 1u32, 8u32, 3u32, 6u32};

[[noinline]]
global u32 walk(in const u32 *list, in u32 count) {
    u32 sum = 0u32;
    u32 k = 0u32;
    for (; k < count; ++k) {
        if (list[k] == 0u32) goto done;
        sum = sum * 3u32 + list[k];
    }
    sum = sum ^ 0x55u32;
done:
    return sum + k;
}

[[noinline]]
global u32 dispatch(in const u32 *list, in u32 count) {
    u32 total = 1u32;
    u32 k = 0u32;
next:
    if (k == count) return total;
    label step = (list[k] & 1u32) != 0u32 ? dispatch::odd : dispatch::even;
    k += 1u32;
    goto step;
odd:
    total = total * 5u32 + k;
    goto next;
even:
    total = total + k * 7u32;
    goto next;
}

global u32 test_entry() {
    // walk(values, 10) stops at index 4: ((4*3+9)*3+2)*3+7, plus 4.
    if (walk(values, 10u32) != 206u32) return 1u32;
    // walk(values, 4) runs every pass: 202 ^ 0x55, plus 4.
    if (walk(values, 4u32) != 163u32) return 2u32;
    if (walk(values, 0u32) != 85u32) return 3u32;
    if (dispatch(values, 10u32) != 0x0000aefau32) return 4u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
