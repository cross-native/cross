// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A static initializer is no item, so the eval-only call it requires runs
// no effect.
[[eval_only]] static u32 noisy() {
    $::io::write("-", "effect\n");
    return 1;
}

global u32 value = noisy();
