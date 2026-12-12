// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static $::meta::span row(uptr line) {
    return $::meta::span("in//./data.tsv", line, 0);
}

static void report($::meta::span position) {
    $::meta::warning(position, "missing value");
}

[[eval_only]] static void check() {
    $::meta::span here = row(9);
    report(here);
    here = row(10);
    report(here);
}

$::eval(check());
#line 44 "generated//reader.x"
$::eval($::meta::note($::meta::span($::source::file, $::source::line, 8), "reading table"));
$::eval($::io::write("data", "complete"));
