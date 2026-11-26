# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

abi "cross_bank" {
    architecture = "x86-64";
    address_bits = 64;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    call_clobbers = [
        "rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11",
        "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7",
        "memory", "flags"
    ];

    bank "general" {
        class = "integer";
        register_bits = 64;
        arguments = ["r9", "r8"];
        results = ["r11"];
    }

    bank "vector" {
        class = "simd";
        register_bits = 128;
        arguments = ["xmm3", "xmm4"];
        results = ["xmm1"];
    }

    rule "integer-in-sse" {
        match = ["integer"];
        action = "direct";
        bank = "vector";
        min_bits = 32;
        max_bits = 64;
    }

    rule "float-in-general" {
        match = ["floating"];
        action = "direct";
        bank = "general";
        min_bits = 32;
        max_bits = 64;
    }
}
