// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
typedef int (*Function)(int);
typedef Function (*Resolver)(void);
struct Record {
    Function *slot;
    __UINTPTR_TYPE__ info;
#ifndef __arm__
    Resolver resolve;
#endif
};
#ifdef __arm__
extern const struct Record __rel_iplt_start[], __rel_iplt_end[];
#define first __rel_iplt_start
#define limit __rel_iplt_end
#else
extern const struct Record __rela_iplt_start[], __rela_iplt_end[];
#define first __rela_iplt_start
#define limit __rela_iplt_end
#endif
extern const unsigned char __ehdr_start[];
extern void (*__init_array_start[])(void), (*__init_array_end[])(void);
#ifdef SERVICES
extern int state;
__attribute__((section("entries"))) const int element = 22;
static int add(int x) { return state + x; }
static Function choose(void) { return add; }
int calculate(int) __attribute__((ifunc("choose")));
static Function unused(void) { return add; }
int dead(int) __attribute__((ifunc("unused")));
#else
int state;
extern const int __start_entries[] __attribute__((weak)), __stop_entries[];
int calculate(int);
int dead(int);
__attribute__((constructor(120))) static void second(void) { state += 2; }
__attribute__((constructor(110))) static void initial(void) { state = 5; }
Function volatile saved = calculate;

// An optional TLS object can be absent in a static archive.
__thread int anchor = 1;
extern __thread int optional __attribute__((weak));
int *optional_address(void) { return &optional; }

int discarded(void) { return dead(1); }

void _start(void) {
    for (const struct Record *r = first; r < limit; ++r) {
#ifdef __arm__
        Resolver resolve = (Resolver)*r->slot;
#else
        Resolver resolve = r->resolve;
#endif
        *r->slot = resolve();
    }
    for (void (**p)(void) = __init_array_start; p < __init_array_end; ++p) (*p)();
    int status = __stop_entries != __start_entries + 1 || *__start_entries != 22 ||
                 __ehdr_start[0] != 127 || saved != calculate ||
                 saved(2) != 9 || calculate(3) != 10;
#if defined(__arm__)
    __asm__ volatile("mov r0, %0\n mov r7, #1\n svc #0" :: "r"(status) : "r0");
#elif defined(__aarch64__)
    __asm__ volatile("mov w0, %w0\n mov x8, #93\n svc #0" :: "r"(status) : "x0", "x8");
#elif defined(__powerpc__)
    __asm__ volatile("mr 3, %0\n li 0, 1\n sc" :: "r"(status) : "r0", "r3");
#endif
    __builtin_unreachable();
}
#endif
