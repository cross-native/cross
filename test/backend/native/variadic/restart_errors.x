// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// $::variadic_start names a variadic binding of the enclosing definition and
// runs only at run time; CASE selects the misuse.

#if CASE == 4
static i32 restart(in i32 value) {
    $::variadic_start(value);
    return value;
}
global const i32 evaluated = $::eval(restart(1));
#else
[[abi("sysv_abi"), variadic(void *arguments "va_list")]]
global i32 probe(in const u8 *format, ...) {
    i32 local = 0;
#if CASE == 0
    $::variadic_start(local);
#elif CASE == 1
    {
        void *arguments = (void *)0;
        $::variadic_start(arguments);
    }
#elif CASE == 2
    $::variadic_start(arguments, arguments);
#else
    $::variadic_start(*(void **)&local);
#endif
    return local;
}
#endif
