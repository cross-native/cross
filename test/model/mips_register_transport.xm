# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# A software-float calling convention on a CPU with an FPU. Nonstandard
# endpoints test that transport follows the model, including reversed results.
abi "word_carriers" {
    architecture = "mips";
    address_bits = 32;
    compilation_selectable = true;
    function_selectable = true;
    argument_register_failure = "partial";
    result_register_failure = "error";
    stack_layout = "packed";
    argument_stack_base = 0;
    stack_alignment = 8;
    stack_slot_bytes = 4;
    return_address_bytes = 0;
    stack_order = ["arguments"];
    call_clobbers = [
        "at", "v0", "v1", "a0", "a1", "a2", "a3",
        "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
        "t8", "t9", "ra", "hi", "lo",
        "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7",
        "f8", "f9", "f10", "f11", "f12", "f13", "f14", "f15",
        "f16", "f17", "f18", "f19", "memory"
    ];
    bank "integer" {
        class = "integer";
        register_bits = 32;
        arguments = ["a0", "a1", "a2", "a3", "t4", "t5"];
        results = ["v1", "v0"];
    }
    rule "scalars" {
        match = ["integer", "pointer", "floating"];
        action = "split";
        bank = "integer";
        max_bits = 64;
        unit_bits = 32;
        carrier_bits = 32;
        extension = "sign";
    }
    rule "records" {
        stack_low_bytes = true;
        match = ["pair", "aggregate", "array"];
        action = "coerce";
        bank = "integer";
        unit_bits = 32;
        carrier_bits = 32;
        extension = "zero";
        applies_to = ["arguments"];
    }
    rule "memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}

# The o32 software-float wire convention used by the GCC transport unit.
abi "soft_o32" {
    architecture = "mips";
    address_bits = 32;
    compilation_selectable = true;
    function_selectable = true;
    argument_register_failure = "partial";
    result_register_failure = "error";
    stack_layout = "slots";
    argument_stack_base = 16;
    stack_alignment = 8;
    stack_slot_bytes = 4;
    return_address_bytes = 0;
    stack_order = ["arguments"];
    call_clobbers = [
        "at", "v0", "v1", "a0", "a1", "a2", "a3",
        "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
        "t8", "t9", "ra", "hi", "lo",
        "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7",
        "f8", "f9", "f10", "f11", "f12", "f13", "f14", "f15",
        "f16", "f17", "f18", "f19", "memory"
    ];
    bank "integer" {
        class = "integer";
        register_bits = 32;
        arguments = ["a0", "a1", "a2", "a3"];
        results = ["v0", "v1"];
    }
    rule "scalars" {
        match = ["integer", "pointer", "floating"];
        action = "split";
        bank = "integer";
        max_bits = 64;
        unit_bits = 32;
        carrier_bits = 32;
        extension = "sign";
        cursor_alignment = "value";
    }
    rule "records" {
        match = ["pair", "aggregate", "array"];
        action = "coerce";
        bank = "integer";
        unit_bits = 32;
        carrier_bits = 32;
        extension = "zero";
        applies_to = ["arguments"];
    }
    rule "memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}

# A word result lives on the stack. A doubleword uses one ordinary scratch
# GPR as a fixed result register and returns the remaining word in memory.
abi "mixed_results" {
    architecture = "mips";
    address_bits = 32;
    compilation_selectable = true;
    function_selectable = true;
    argument_register_failure = "stack";
    result_register_failure = "partial";
    stack_layout = "packed";
    argument_stack_base = 0;
    stack_alignment = 8;
    stack_slot_bytes = 4;
    return_address_bytes = 0;
    stack_order = ["arguments", "results"];
    call_clobbers = [
        "at", "v0", "v1", "a0", "a1", "a2", "a3",
        "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
        "t8", "t9", "ra", "hi", "lo", "memory"
    ];
    bank "words" {
        class = "integer";
        register_bits = 32;
        arguments = ["a0", "a1", "a2", "a3"];
        results = ["t0"];
    }
    rule "stack-floating" {
        match = ["floating"];
        applies_to = ["results"];
        action = "stack";
    }
    rule "stack-word" {
        match = ["integer"];
        max_bits = 32;
        applies_to = ["results"];
        action = "stack";
    }
    rule "words" {
        match = ["integer", "pointer"];
        action = "split";
        bank = "words";
        unit_bits = 32;
        carrier_bits = 32;
        extension = "sign";
    }
}
