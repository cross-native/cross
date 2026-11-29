# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

abi "table-compatible" {
    architecture = "x86-64";
    address_bits = 64;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    call_clobbers = ["rax", "flags", "memory"];

    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["rdi"];
        results = ["rax"];
    }

    rule "integer" {
        match = ["integer"];
        action = "direct";
        bank = "integer";
        max_bits = 64;
    }
}

abi "table-stricter" {
    architecture = "x86-64";
    address_bits = 64;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    call_clobbers = ["rax", "rbx", "flags", "memory"];

    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["rdi"];
        results = ["rax"];
    }

    rule "integer" {
        match = ["integer"];
        action = "direct";
        bank = "integer";
        max_bits = 64;
    }
}
