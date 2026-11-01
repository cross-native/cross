// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u64 [[atomic]] wide_cell;

global u64 load_wide() {
    return $::atomic_load(&wide_cell, $::memory::seq_cst);
}
