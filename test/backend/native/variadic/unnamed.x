// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "unnamed.xh"

// One integer slot, with the low word holding a promoted i32.
#if O32 || X32 || EABI
typedef u32 word;
#else
typedef u64 word;
#endif

#if SYSV
struct list { u32 gp; u32 fp; void *overflow; u8 *save; };
#define STATE void *args "va_list"
#define LIST ((struct list *)args)
#define GP ((word *)(LIST->save + LIST->gp))
#define FP ((f64 *)(LIST->save + LIST->fp))
#define STACK ((word *)LIST->overflow)
#elif AAPCS
struct list { void *overflow; u8 *gr_top; u8 *vr_top; i32 gr_offs; i32 vr_offs; };
#define STATE void *args "va_list"
#define LIST ((struct list *)args)
#define GP ((word *)(LIST->gr_top + LIST->gr_offs))
#define FP ((f64 *)(LIST->vr_top + LIST->vr_offs))
#define STACK ((word *)LIST->overflow)
#elif EABI
#define STATE void *args "arg_area", void *top "fpr_top", void *overflow "overflow_arg_area"
#define GP ((word *)args)
#define FP ((f64 *)top - 4)
#define STACK ((word *)overflow)
#elif GP_REGS
#define STATE word *args "gp_arg_area", f64 *floating "fp_arg_area", void *overflow "overflow_arg_area"
#define GP args
#define FP floating
#define STACK ((word *)overflow)
#else
// Win64, Apple arm64, o32 and n64 have a single sequence of slots.
#define STATE void *args "va_list"
#define GP ((word *)args)
#endif

[[variadic(STATE)]]
global i32 count(...) {
    // Damage the cursor and check that a restart goes back to position zero.
#if SYSV
    LIST->gp = 48;
#elif AAPCS
    LIST->gr_offs = 0;
#else
    args = 0;
#endif
    $::variadic_start(args);
#if SYSV
    if (LIST->gp != 0 || LIST->fp != 48) return -1;
#elif AAPCS
    if (LIST->gr_offs != -64 || LIST->vr_offs != -128) return -1;
#endif
    for (i32 i = 0; i <= 27; ++i) {
#if GP_REGS
        word slot = i < GP_REGS ? GP[i] : STACK[i - GP_REGS];
#else
        word slot = GP[i];
#endif
        if ((i32)slot == 0) return i;
        if ((i32)slot != i + 1) return -1;
    }
    return -1;
}

// A promoted float, a record, a promoted integer, then eight doubles.
[[variadic(STATE)]]
global i32 sum(...) {
#if GP_REGS
#if EABI
    struct pair p = **(struct pair **)GP;
    i32 value = (i32)GP[1];
#else
    struct pair p = *(struct pair *)GP;
    i32 value = (i32)GP[sizeof(struct pair) / sizeof(word)];
#endif
    f64 total = 0.0;
    for (i32 i = 0; i < 9; ++i) {
        total += i < FP_REGS ? FP[i * FP_STEP] : ((f64 *)STACK)[i - FP_REGS];
    }
#else
    u8 *base = (u8 *)args;
    f64 total = *(f64 *)base;
    struct pair p = *(struct pair *)(base + 8);
    i32 value = (i32)*(word *)(base + 16);
    for (i32 i = 0; i < 8; ++i) total += ((f64 *)(base + 24))[i];
#endif
    return (i32)(2.0 * total) + 2 * (p.left + 2 * p.right + value);
}

// A hidden result address may use the first integer argument register.
[[variadic(STATE)]]
global struct large pack(...) {
    i32 value = (i32)GP[0];
    struct large result = {value, 0, 0, 0, value + 1};
    return result;
}

global i32 ignore(...) { return 7; }

#if O32
[[naked, clobber()]]
global void err(...) {
    register u32 link "ra";
    $::_jr(link);
}
#endif
