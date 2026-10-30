// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// An ordinary function cannot call an effectful built-in.
u32 logged(u32 value) {
    $::io::write("-", "called\n");
    return value;
}
