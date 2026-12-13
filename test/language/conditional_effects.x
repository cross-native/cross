// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static u32 history;
[[noinline]] static void record(u32 digit) { history = history * 10u32 + digit; }
[[noreturn, noinline]] static void fail() { $::trap(); }
[[noreturn, noinline]] static i32 stop() { $::trap(); }

[[noinline]] static void choose(u32 index) {
    index ? index > 1u32 ? record(2) : (void)0 : record(1);
    (void)(index == 1u32 ? record(3) : (void)(index + 1u32));
    return index < 3u32 ? (index ? record(4) : (void)0) : fail();
}

[[noinline]] static void checked(u32 index, out u32 result) {
    index ? fail() : (void)(result = 5u32);
    index ? $::trap() : (void)0;
    (void)(index ? (void)stop() : (void)0);
}

[[noinline]] static i64 value(i32 x) {
    return (x ? 21i64 : stop()) + (x ? 7 : stop() + 1);
}

global void both_stop(i32 x) {
    x ? fail() : $::unreachable();
}
global i32 both_values(i32 x) {
    return x ? stop() : stop();
}

global u32 test_entry() {
    history = 0;
    choose(0);
    choose(1);
    choose(2);
    if (history != 13424u32) return 1;
    u32 result;
    checked(0, result);
    if (result != 5u32) return 2;
    if (value(1) != 28i64) return 3;
    for (result ? record(6) : fail(), result = 0; result < 2u32;
         ++result, result == 1u32 ? record(7) : record(8)) {}
    if (history != 13424678u32) return 4;
    if (!(result || stop()) || (!result && stop())) return 5;
    result ? result + 1u32 : (u32)stop();
    return 0;
}

global u32 test_main() { return test_entry(); }
