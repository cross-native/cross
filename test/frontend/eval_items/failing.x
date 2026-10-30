// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A failing item stops the items after it; no declared output is written.
$::eval($::io::write("data", "partial"));
$::eval($::io::write("-", "before\n"));
$::static_assert(1 == 1, "fine");
[[eval_only]] static u32 fail() { return 1 / 0; }
$::eval(fail());
$::eval($::io::write("-", "after\n"));
