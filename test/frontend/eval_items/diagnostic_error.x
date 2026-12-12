// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[eval_only]] static void reject() {
    $::meta::error($::meta::span("t.tsv", 67, 1), "bad row");
}

$::eval($::io::write("data", "partial"));
$::eval(reject());
$::eval($::io::write("-", "after\n"));
