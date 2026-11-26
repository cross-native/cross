// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "register_transport.x"

// Both GCC ABIs expose their va_list cursor as arg_area.
global u32 c_walk_varargs(void *cursor);
[[runtime_only, noinline, variadic(void *cursor "arg_area")]]
global u32 x_varargs(f64 first, ...) {
    return first == 2.25 ? c_walk_varargs(cursor) : 0u32;
}
