// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
[[abi("o32")]] typedef u32 (*callback)(in u32 x);
[[abi("x64"), noinline]]
global u32 bridge(in callback cb, in u32 x) {
    return cb(x) + 1u32;
}
