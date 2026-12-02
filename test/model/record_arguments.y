# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Exercise deliberately different automatic record channels on the three ISAs.
abi "record_x86_registers" {
    architecture = "x86-64";
    address_bits = 64;
    function_selectable = true;
    argument_register_failure = "stack";
    result_register_failure = "error";
    stack_layout = "packed";
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    stack_order = ["arguments"];
    call_clobbers = ["r10", "r9", "memory", "flags"];

    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["r10"];
        results = ["r9"];
    }
    rule "record-argument" {
        match = ["pair", "aggregate"];
        action = "direct";
        bank = "integer";
        carrier_bits = 32;
        promotion = "sign";
        extension = "zero";
        max_bits = 24;
        applies_to = ["arguments"];
    }
    rule "integer" {
        match = ["integer"];
        action = "direct";
        bank = "integer";
        max_bits = 32;
    }
}

abi "record_x86_stack" {
    architecture = "x86-64";
    address_bits = 64;
    function_selectable = true;
    argument_register_failure = "stack";
    result_register_failure = "error";
    stack_layout = "packed";
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    stack_order = ["arguments"];
    call_clobbers = ["r10", "r9", "memory", "flags"];

    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["r10"];
        results = ["r9"];
    }
    rule "record-argument" {
        match = ["pair", "aggregate"];
        action = "stack";
        max_bits = 24;
        applies_to = ["arguments"];
    }
    rule "integer" {
        match = ["integer"];
        action = "direct";
        bank = "integer";
        max_bits = 32;
    }
}

abi "record_arm_registers" {
    architecture = "aarch64";
    address_bits = 64;
    function_selectable = true;
    argument_register_failure = "stack";
    result_register_failure = "error";
    stack_layout = "packed";
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 0;
    stack_order = ["arguments"];
    call_clobbers = ["x9", "x11", "x30", "memory", "flags"];

    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["x9"];
        results = ["x11"];
    }
    rule "record-argument" {
        match = ["pair", "aggregate"];
        action = "direct";
        bank = "integer";
        carrier_bits = 32;
        promotion = "sign";
        extension = "zero";
        max_bits = 24;
        applies_to = ["arguments"];
    }
    rule "integer" {
        match = ["integer"];
        action = "direct";
        bank = "integer";
        max_bits = 32;
    }
}

abi "record_arm_stack" {
    architecture = "aarch64";
    address_bits = 64;
    function_selectable = true;
    argument_register_failure = "stack";
    result_register_failure = "error";
    stack_layout = "packed";
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 0;
    stack_order = ["arguments"];
    call_clobbers = ["x9", "x11", "x30", "memory", "flags"];

    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["x9"];
        results = ["x11"];
    }
    rule "record-argument" {
        match = ["pair", "aggregate"];
        action = "stack";
        max_bits = 24;
        applies_to = ["arguments"];
    }
    rule "integer" {
        match = ["integer"];
        action = "direct";
        bank = "integer";
        max_bits = 32;
    }
}

abi "record_mips_registers" {
    architecture = "mips";
    address_bits = 64;
    function_selectable = true;
    argument_register_failure = "stack";
    result_register_failure = "error";
    stack_layout = "packed";
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 0;
    stack_order = ["arguments"];
    call_clobbers = ["t2", "t3", "ra", "hi", "lo", "memory"];

    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["t2"];
        results = ["t3"];
    }
    rule "record-argument" {
        match = ["pair", "aggregate"];
        action = "direct";
        bank = "integer";
        max_bits = 24;
        applies_to = ["arguments"];
    }
    rule "integer" {
        match = ["integer"];
        action = "direct";
        bank = "integer";
        max_bits = 32;
    }
}

abi "record_mips_stack" {
    architecture = "mips";
    address_bits = 64;
    function_selectable = true;
    argument_register_failure = "stack";
    result_register_failure = "error";
    stack_layout = "packed";
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 0;
    stack_order = ["arguments"];
    call_clobbers = ["t2", "t3", "ra", "hi", "lo", "memory"];

    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["t2"];
        results = ["t3"];
    }
    rule "record-argument" {
        match = ["pair", "aggregate"];
        action = "stack";
        max_bits = 24;
        applies_to = ["arguments"];
    }
    rule "integer" {
        match = ["integer"];
        action = "direct";
        bank = "integer";
        max_bits = 32;
    }
}
