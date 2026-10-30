// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Effects run only in $::eval items: not when runtime code requires an
// eval-only call, nor in a static initializer.
[[eval_only]] static u32 noisy() {
    $::io::write("-", "effect\n");
    return 1;
}

global u32 runtime_call() { return noisy(); }
