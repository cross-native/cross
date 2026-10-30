// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Bytes reach a declared output unchanged, in the order of the writes.
[[eval_only]] static $::meta::bytes binary() {
    $::meta::buffer data = $::meta::alloc(6);
    u8 *bytes = $::meta::data(data);
    bytes[0] = 0;
    bytes[1] = 255;
    bytes[2] = 13;
    bytes[3] = 10;
    bytes[4] = 'x';
    bytes[5] = 0;
    return $::meta::freeze(data, 6);
}

$::eval($::io::write("data", binary()));
$::eval($::io::write("data", "tail"));
$::eval($::io::write("-", "stdout\n"));

global u32 kept() { return 5; }
