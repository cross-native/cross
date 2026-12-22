// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Searches whose match is the last element that can be read: a search stops
// there, however large its bound is. search_page.cpp supplies the memory.

[[noinline]] global uptr page_less(in const u32 *values, in uptr count,
                                   in u32 limit) {
    uptr index = 0;
    while (index < count && values[index] < limit) ++index;
    return index;
}

[[noinline]] global uptr page_not_equal(in const u8 *values, in uptr count,
                                        in u8 sought) {
    uptr index = 0;
    while (index < count && values[index] != sought) ++index;
    return index;
}

[[noinline]] global uptr page_above(in const i64 *values, in uptr count,
                                    in i64 floor) {
    uptr index = 0;
    while (index < count && values[index] > floor) ++index;
    return index;
}
