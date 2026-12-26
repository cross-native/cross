// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global void update(u32 *p, u32 v) { *p = v + 17; }
global void adjust(u32 *p, u32 v) { *p = v + 19; }

u32 observed;
global u32 maybe_write(u32 x) {
    observed = x + 17;
    return x;
}
