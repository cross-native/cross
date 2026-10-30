// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[macro]]
static $::meta::tokens announce($::meta::tokens text) {
    return $::quote { $::eval($::io::write("-", $::unquote(text))); };
}

$::eval($::io::write("-", "two: first\n"));
namespace inner {
    $::eval($::io::write("-", "two: namespace\n"));
}
announce!("two: macro\n")
