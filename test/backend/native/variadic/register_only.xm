# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

abi "register-only" {
    architecture = "x86-64";
    address_bits = 64;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    variadic_supported = true;
    variadic_save_banks = ["integer"];
    argument_register_failure = "error";
    call_clobbers = ["rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11",
                     "zmm0", "flags", "memory"];

    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["rdi", "rsi", "rdx"];
        results = ["rax"];
    }
    rule "integer" {
        match = ["integer"];
        action = "direct";
        bank = "integer";
        min_bits = 1;
        max_bits = 64;
    }
    variadic_state "saved" {
        type = "u64*";
        kind = "register_save_address";
        cursor = "integer";
        stride = 8;
    }
}
