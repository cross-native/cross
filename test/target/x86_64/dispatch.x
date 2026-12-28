// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
typedef u32 block [[vector_size(64)]];
typedef void (*adder)(block *a, block *b);

static void basic(block *a, block *b) { *a = *a + *b; }
[[target("avx2")]]
static void wide(block *a, block *b) { *a = *a + *b; }
[[target("avx512f")]]
static void widest(block *a, block *b) { *a = *a + *b; }

[[naked, clobber("rax", "rbx", "rcx", "rdx")]]
static u32 max_leaf() -> "eax" {
    register u32 a "eax" = 0;
    register u32 b "ebx";
    register u32 c "ecx" = 0;
    register u32 d "edx";
    $::_cpuid();
    $::_ret();
}

[[naked, clobber("rax", "rbx", "rcx", "rdx")]]
static u32 cpuid(u32 leaf "eax") -> "ecx" {
    register u32 b "ebx";
    register u32 c "ecx" = 0;
    register u32 d "edx";
    $::_cpuid();
    $::_ret();
}

[[naked, clobber("rax", "rbx", "rcx", "rdx")]]
static u32 extensions() -> "ebx" {
    register u32 a "eax" = 7;
    register u32 b "ebx";
    register u32 c "ecx" = 0;
    register u32 d "edx";
    $::_cpuid();
    $::_ret();
}

[[target("xsave"), naked, clobber("rax", "rcx", "rdx")]]
static u32 xcr0() -> "eax" {
    register u32 a "eax";
    register u32 c "ecx" = 0;
    register u32 d "edx";
    $::_xgetbv();
    $::_ret();
}

global adder choose() {
    if (max_leaf() < 7) return basic;
    if ((cpuid(1) & 0x18000000) != 0x18000000) return basic;
    u32 state = xcr0();
    u32 flags = extensions();
    if ((state & 0xe6) == 0xe6 && (flags & 0x10000)) return widest;
    if ((state & 6) == 6 && (flags & 32)) return wide;
    return basic;
}
