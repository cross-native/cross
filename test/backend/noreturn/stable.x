// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifdef BAD_OUTPUT
[[returns_twice]] global void invalid(out u32 x);
#endif

[[returns_twice]] static T local<T>(T x);
static T local<T>(T x) { return x; }

global u32 visible(u32 x) { return x; }
[[returns_twice]] global u32 visible(u32 x);

[[used]] global u32 test_entry(u32 x) {
    return local<u32>(x) + visible(x);
}
