# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
abi "counted" {
    architecture = "aarch64";
    address_bits = 64;
    argument_register_failure = "error";
    result_register_failure = "error";
    stack_layout = "packed";
    stack_alignment = 16;
    stack_slot_bytes = 8;
    stack_order = ["arguments"];
    variadic_supported = true;
    variadic_count_cursor = "integer";
    variadic_count_register = "x8";
    variadic_count_bits = 32;
    call_clobbers = ["x0", "x1", "x2", "x3", "x8", "x9", "x10", "x11", "x12", "x30", "nzcv", "memory"];
    bank "integer" {
        class = "integer";
        cursor = "integer";
        register_bits = 64;
        arguments = ["x0", "x1", "x2", "x3"];
        results = ["x0"];
    }
    bank "mirror" {
        class = "integer";
        cursor = "integer";
        register_bits = 64;
        arguments = ["x9", "x10", "x11", "x12"];
    }
    variadic_shadow "integer-mirror" {
        source_bank = "integer";
        target_bank = "mirror";
        fixed_arguments = true;
        unnamed_arguments = true;
    }
    rule "integer" {
        match = ["integer", "pointer"];
        action = "direct";
        bank = "integer";
        max_bits = 64;
        carrier_bits = 64;
    }
}
