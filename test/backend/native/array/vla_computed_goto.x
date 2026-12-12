// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 invalid_jump(in u32 count) {
    label destination = invalid_jump::read;
    goto destination;
    u32 cells[count];
read:
    return cells[0];
}
