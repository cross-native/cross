// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Compiled into two groups: each gets its own counter and bump.
static u32 count;
u32 bump() {
    count = count + 1;
    return count;
}
