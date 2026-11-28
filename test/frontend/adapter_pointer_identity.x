// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef i32 (*plain)(in i32);
typedef i32 (*callback)(in i32) [[clobber("memory")]];
static i32 step(in i32 x) { return x + 1; }
static const plain original = step;
static const callback adapted = step;
static const callback recast = (callback)original;
static const callback copy = recast;
static bool different(in plain p, in callback q) { return (callback)p != q; }
enum identity {
    distinct = recast != adapted,
    restored = (plain)copy == (plain)original
};

$::static_assert(distinct && restored, "an explicit cast preserves the entry address");
global i32 test_entry() {
    return !$::runtime(different(original, adapted)) || recast == adapted ||
           (plain)copy != (plain)original || adapted(6) != 7;
}
global i32 test_main() { return test_entry(); }
