// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct triple { u8 first; u8 mid; u8 last; };

#ifdef RECORD_X86
#define REGISTER_ABI "record_x86_registers"
#define STACK_ABI "record_x86_stack"
#elif defined(RECORD_ARM)
#define REGISTER_ABI "record_arm_registers"
#define STACK_ABI "record_arm_stack"
#else
#define REGISTER_ABI "record_mips_registers"
#define STACK_ABI "record_mips_stack"
#endif

[[abi(REGISTER_ABI), noinline]] global u32 register_fields(struct triple p) {
    return (u32)p.first + 7u32 * (u32)p.mid + 19u32 * (u32)p.last;
}

[[abi(STACK_ABI), noinline]] global u32 stack_fields(struct triple p) {
    return (u32)p.last + 7u32 * (u32)p.mid + 19u32 * (u32)p.first;
}

[[noinline]] global u32 send_registers(u8 a, u8 b, u8 c) {
    struct triple p = {a, b, c};
    return register_fields(p);
}

[[noinline]] global u32 send_stack(u8 a, u8 b, u8 c) {
    struct triple p = {a, b, c};
    return stack_fields(p);
}

volatile global u8 first = 0xe1u8;
volatile global u8 mid = 0x92u8;
volatile global u8 last = 0xe7u8;

global u32 test_entry() {
    if (send_registers(first, mid, last) != 5636u32) return 1u32;
    if (send_stack(first, mid, last) != 5528u32) return 2u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
