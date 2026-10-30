// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// An item may call an ordinary function that runtime code also calls; the
// function's evaluation has no effect of its own.
static u32 twice(u32 value) { return value * 2; }

[[eval_only]] static void report(u32 value) {
    $::meta::buffer text = $::meta::alloc(2);
    u8 *bytes = $::meta::data(text);
    bytes[0] = '0' + (u8)value;
    bytes[1] = '\n';
    $::io::write("-", $::meta::freeze(text, 2));
}

$::eval(report(twice(3)));

global u32 runtime(u32 value) { return twice(value) + twice(4); }
