// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
i32 total();
i32 item;
global i32 run() {
    i32 first = total();
    item += 1;
    return first + total() - 49;
}
