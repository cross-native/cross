// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A bool that is the low byte of a copied record joins others.
union view { bool on; i64 whole; };
struct item { i32 kind; union view u; };
static struct item current;

[[noinline]] global bool any_set() {
    bool found = 0;
    for (i32 i = 0; i < 10; ++i) {
        struct item it = current;
        if (it.kind == 0) found = found | 0;
        else if (it.kind == 1) found = found | it.u.on;
        else found = found | 1;
    }
    return found;
}

global i32 test_main() {
    current.kind = 2;
    current.u.whole = -1;
    if (!any_set()) return 1;
    current.kind = 1;
    current.u.on = 0;
    if (any_set()) return 2;
    current.u.on = 1;
    if (!any_set()) return 3;
    current.kind = 0;
    return any_set() ? 4 : 0;
}

global i32 test_entry() { return test_main(); }
