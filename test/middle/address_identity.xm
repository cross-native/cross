# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# A model-defined ABI carries floating bits in one 64-bit GPR.
abi "stored-bits64" {
    architecture = "mips";
    address_bits = 32;
    compilation_selectable = true;
    function_selectable = true;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 0;
    argument_register_failure = "stack";
    result_register_failure = "error";
    stack_order = ["arguments"];
    call_clobbers = [
        "at", "v0", "v1", "a0", "a1", "a2", "a3",
        "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
        "t8", "t9", "ra", "hi", "lo", "memory",
        "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7",
        "f8", "f9", "f10", "f11", "f12", "f13", "f14", "f15",
        "f16", "f17", "f18", "f19"
    ];
    bank "bits" {
        class = "integer";
        register_bits = 64;
        arguments = ["a0", "a1", "a2", "a3"];
        results = ["v0", "v1"];
    }
    rule "scalar" {
        match = ["integer", "pointer", "floating"];
        action = "direct";
        bank = "bits";
        max_bits = 64;
        carrier_bits = 64;
        requires_features = ["mips3"];
    }
    rule "stack" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}
profile "stored-bits64" {
    target = "mips-unknown-elf";
    abi = "stored-bits64";
    m.arch = "vr4300";
    m.risc-cisc-balance = 0;
}
