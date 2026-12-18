// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

namespace a::b {
global i32 v;
global void f(i32 x) { v = x; }
}

global i32 report(i32 x);

global i32 entry(i32 x) {
    a::b::f(x);
    return report(a::b::v) + 1;
}
