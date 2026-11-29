// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 materialization_external[2];
global u32 materialization_label(in u32 which);

global i32 test_entry() {
    if (materialization_label(0u32) != 13u32) return 1;
    if (materialization_label(1u32) != 11u32) return 2;
    return 0;
}
