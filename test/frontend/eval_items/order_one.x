// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[eval_only]] static void say(const u8 *text) {
    $::io::write("-", text);
}

$::eval(say("one: first\n"));
$::eval($::io::write("-", later()));

[[eval_only]] static $::meta::bytes later() {
    return $::embed("later.txt");
}
