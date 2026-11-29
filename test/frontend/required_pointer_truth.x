// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static i32 cell;
static i32 *const present = &cell;
static i32 *const absent = 0;
static i32 read_cell() { return cell; }
static i32 (*const reader)() = read_cell;

$::static_assert(present, "object address");
$::static_assert(reader && present, "function and object addresses");
$::static_assert(absent || reader, "right operand");
$::static_assert(present || *absent, "short circuit");

global bool object_truth = &cell;
global bool table[] = { reader, absent, (i32 *)0x1000, (bool)&cell };
$::static_assert(&read_cell != 0 && 0 != read_cell, "function differs from null");

static i32 *volatile runtime_present = &cell;
static i32 *volatile runtime_absent;

global i32 test_entry() {
    i32 *p = runtime_present;
    i32 *q = runtime_absent;
    if (!object_truth || !table[0] || table[1] || !table[2] || !table[3]) return 1;
    return !(reader && p) || !(q || reader) || !(p || *q);
}

global i32 test_main() { return test_entry(); }
