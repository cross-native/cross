// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global void record_notice(i32 *cell, i32 code);
global i32 scale_code(i32 code);
global i32 sum_codes(i32 a, i32 b, i32 c, i32 d, i32 e,
                     i32 f, i32 g, i32 h, i32 i, i32 j);
struct Record { i32 words[6]; };
global i32 store_code(i32 *cell, i32 code);
global struct Record record_code(i32 *cell, i32 code);

// Several exits share the return reached after the final call.
[[noinline]] global void guarded_notice(i32 *cell, i32 code) {
    if (code < 0) return;
    if (code == 0) return;
    *cell = 0;
    if (code < 10) record_notice(cell, code);
}

// The return PHI chooses either a constant or the call's result.
[[noinline]] global i32 guarded_value(i32 code) {
    i32 result = 17;
    if (code > 0) result = scale_code(code);
    return result;
}

// The call's result is discarded, so this return cannot become a tail call.
[[noinline]] global i32 ignored_value(i32 code) {
    if (code > 0) scale_code(code);
    return 29;
}

// A single incoming argument cannot provide this callee's stack arguments.
[[noinline]] global i32 crowded_value(i32 code) {
    i32 result = 31;
    if (code > 0) result = sum_codes(code, 2, 3, 4, 5, 6, 7, 8, 9, 10);
    return result;
}

// A function without a result drops the call's.
[[noinline]] global void guarded_drop(i32 *cell, i32 code) {
    if (code < 0) return;
    *cell = 5;
    if (code > 3) store_code(cell, code);
}

// The callee writes its result to this function's frame.
[[noinline]] global void dropped_record(i32 *cell, i32 code) {
    if (code > 0) record_code(cell, code);
}

global i32 test_entry() {
    for (i32 code = -2; code < 13; ++code) {
        i32 cell = 91;
        guarded_notice(&cell, code);
        i32 expected = code <= 0 ? 91 : code < 10 ? code * 3 + 1 : 0;
        if (cell != expected) return 1;
        if (guarded_value(code) != (code > 0 ? code * 7 + 3 : 17)) return 2;
        if (ignored_value(code) != 29) return 3;
        if (crowded_value(code) != (code > 0 ? code + 54 : 31)) return 4;
        cell = 91;
        guarded_drop(&cell, code);
        if (cell != (code < 0 ? 91 : code > 3 ? code * 11 : 5)) return 5;
        cell = 91;
        dropped_record(&cell, code);
        if (cell != (code > 0 ? code * 13 : 91)) return 6;
    }
    return 0;
}

global i32 test_main() { return test_entry(); }
