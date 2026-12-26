// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#if CASE == 1
global i32 misuse(in i32 n) { return $::variadic_next(n, i32); }
#elif CASE == 2
[[abi("sysv_abi"), variadic(void *area "reg_save_area")]]
global i32 misuse(...) { return $::variadic_next(area, i32); }
#elif CASE == 3
[[abi("sysv_abi"), variadic(void *ap "va_list")]]
global void *misuse(...) { return ap; }
#elif CASE == 4
global void *misuse(in void *ap) { return $::variadic_copy(ap, "sysv_abi"); }
#elif CASE == 5
global i32 misuse(in void *ap) { return $::variadic_next(ap, i32, "missing"); }
#elif CASE == 6
static i32 probe(in void *ap) { return $::variadic_next(ap, i32); }
global const i32 misuse = $::eval(probe((void *)0));
#elif CASE == 7
[[abi("ms_abi")]]
global i32 misuse(in void *const ap) { return $::variadic_next(ap, i32); }
#else
global void misuse(in void *ap) { (void)$::variadic_next(ap, TYPE); }
#endif
