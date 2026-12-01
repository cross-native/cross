# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Record transport fixtures: records passed by reference that the callee or
# the caller copies, records split between registers and the stack, small
# records on the stack, and record results through one hidden pointer.

abi "x86_ref_callee" {
    architecture = "x86-64";
    address_bits = 64;
    llvm_calling_convention = "";
    function_selectable = true;
    argument_register_failure = "stack";
    result_register_failure = "error";
    stack_layout = "packed";
    argument_stack_base = 0;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    stack_order = ["arguments"];
    call_clobbers = [
        "rax", "rcx", "rdx", "rsi", "rdi",
        "r8", "r9", "r10", "r11",
        "zmm0", "zmm1", "zmm2", "zmm3", "zmm4", "zmm5",
        "zmm6", "zmm7", "zmm8", "zmm9", "zmm10", "zmm11",
        "zmm12", "zmm13", "zmm14", "zmm15",
        "zmm16", "zmm17", "zmm18", "zmm19", "zmm20", "zmm21", "zmm22", "zmm23",
        "zmm24", "zmm25", "zmm26", "zmm27", "zmm28", "zmm29", "zmm30", "zmm31",
        "k0", "k1", "k2", "k3", "k4", "k5", "k6", "k7",
        "st0", "st1", "st2", "st3", "st4", "st5", "st6", "st7",
        "memory", "flags"
    ];

    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["rdi", "rsi", "rdx", "rcx", "r8", "r9"];
        results = ["rax", "rdx"];
    }

    rule "small-record" {
        match = ["pair", "aggregate", "array"];
        action = "coerce";
        bank = "integer";
        max_bits = 128;
        unit_bits = 64;
    }

    rule "record-reference" {
        match = ["pair", "aggregate", "array"];
        action = "indirect";
        bank = "integer";
        copy = "callee";
        applies_to = ["arguments"];
    }

    rule "record-result" {
        match = ["pair", "aggregate", "array"];
        action = "indirect";
        bank = "integer";
        applies_to = ["results"];
    }

    rule "integer" {
        match = ["integer", "pointer"];
        action = "split";
        bank = "integer";
        max_bits = 128;
        unit_bits = 64;
    }

    rule "memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}

abi "x86_ref_caller" {
    architecture = "x86-64";
    address_bits = 64;
    llvm_calling_convention = "";
    function_selectable = true;
    argument_register_failure = "stack";
    result_register_failure = "error";
    stack_layout = "packed";
    argument_stack_base = 0;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    stack_order = ["arguments"];
    call_clobbers = [
        "rax", "rcx", "rdx", "rsi", "rdi",
        "r8", "r9", "r10", "r11",
        "zmm0", "zmm1", "zmm2", "zmm3", "zmm4", "zmm5",
        "zmm6", "zmm7", "zmm8", "zmm9", "zmm10", "zmm11",
        "zmm12", "zmm13", "zmm14", "zmm15",
        "zmm16", "zmm17", "zmm18", "zmm19", "zmm20", "zmm21", "zmm22", "zmm23",
        "zmm24", "zmm25", "zmm26", "zmm27", "zmm28", "zmm29", "zmm30", "zmm31",
        "k0", "k1", "k2", "k3", "k4", "k5", "k6", "k7",
        "st0", "st1", "st2", "st3", "st4", "st5", "st6", "st7",
        "memory", "flags"
    ];

    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["rdi", "rsi", "rdx", "rcx", "r8", "r9"];
        results = ["rax", "rdx"];
    }

    rule "promoted-record" {
        match = ["aggregate"];
        action = "flatten";
        max_bits = 8;
        applies_to = ["arguments"];
    }

    rule "promoted-field" {
        match = ["integer"];
        action = "direct";
        bank = "integer";
        max_bits = 8;
        carrier_bits = 32;
        promotion = "sign";
        extension = "sign";
        applies_to = ["arguments"];
    }

    rule "small-record" {
        match = ["pair", "aggregate", "array"];
        action = "coerce";
        bank = "integer";
        max_bits = 128;
        unit_bits = 64;
    }

    rule "record-reference" {
        match = ["pair", "aggregate", "array"];
        action = "indirect";
        bank = "integer";
        copy = "caller";
        applies_to = ["arguments"];
    }

    rule "record-result" {
        match = ["pair", "aggregate", "array"];
        action = "indirect";
        bank = "integer";
        applies_to = ["results"];
    }

    rule "integer" {
        match = ["integer", "pointer"];
        action = "split";
        bank = "integer";
        max_bits = 128;
        unit_bits = 64;
    }

    rule "memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}

# Every record argument travels on the stack, whatever its size.
abi "x86_stack_records" {
    architecture = "x86-64";
    address_bits = 64;
    llvm_calling_convention = "";
    function_selectable = true;
    argument_register_failure = "stack";
    result_register_failure = "error";
    stack_layout = "packed";
    argument_stack_base = 0;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    stack_order = ["arguments"];
    call_clobbers = [
        "rax", "rcx", "rdx", "rsi", "rdi",
        "r8", "r9", "r10", "r11",
        "zmm0", "zmm1", "zmm2", "zmm3", "zmm4", "zmm5",
        "zmm6", "zmm7", "zmm8", "zmm9", "zmm10", "zmm11",
        "zmm12", "zmm13", "zmm14", "zmm15",
        "zmm16", "zmm17", "zmm18", "zmm19", "zmm20", "zmm21", "zmm22", "zmm23",
        "zmm24", "zmm25", "zmm26", "zmm27", "zmm28", "zmm29", "zmm30", "zmm31",
        "k0", "k1", "k2", "k3", "k4", "k5", "k6", "k7",
        "st0", "st1", "st2", "st3", "st4", "st5", "st6", "st7",
        "memory", "flags"
    ];

    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["rdi", "rsi", "rdx", "rcx", "r8", "r9"];
        results = ["rax", "rdx"];
    }

    rule "record-stack" {
        match = ["pair", "aggregate", "array"];
        action = "stack";
        applies_to = ["arguments"];
    }

    rule "record-result" {
        match = ["pair", "aggregate", "array"];
        action = "indirect";
        bank = "integer";
        applies_to = ["results"];
    }

    rule "integer" {
        match = ["integer", "pointer"];
        action = "split";
        bank = "integer";
        max_bits = 128;
        unit_bits = 64;
    }
}

abi "mips_ref_callee" {
    architecture = "mips";
    address_bits = 32;
    function_selectable = true;
    features = ["fp32"];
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

    # Records of up to 64 bits arrive in t0 and t1 first.
    bank "integer" {
        class = "integer";
        register_bits = 32;
        arguments = ["t0", "t1", "a0", "a1", "a2", "a3"];
        results = ["v0", "v1"];
    }

    rule "small-record" {
        match = ["pair", "aggregate", "array", "vector"];
        action = "coerce";
        bank = "integer";
        max_bits = 64;
        unit_bits = 32;
    }

    rule "record-reference" {
        match = ["pair", "aggregate", "array", "vector"];
        action = "indirect";
        bank = "integer";
        copy = "callee";
        applies_to = ["arguments"];
    }

    rule "record-result" {
        match = ["pair", "aggregate", "array", "vector"];
        action = "indirect";
        bank = "integer";
        applies_to = ["results"];
    }

    rule "integer" {
        match = ["integer", "pointer"];
        action = "split";
        bank = "integer";
        max_bits = 64;
        unit_bits = 32;
    }

    rule "argument-memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}

abi "mips_ref_caller" {
    architecture = "mips";
    address_bits = 32;
    function_selectable = true;
    features = ["fp32"];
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
        arguments = ["t0", "t1", "a0", "a1", "a2", "a3"];
        results = ["v0", "v1"];
    }

    rule "small-record" {
        match = ["pair", "aggregate", "array"];
        action = "coerce";
        bank = "integer";
        max_bits = 64;
        unit_bits = 32;
    }

    rule "record-reference" {
        match = ["pair", "aggregate", "array"];
        action = "indirect";
        bank = "integer";
        applies_to = ["arguments"];
    }

    rule "record-result" {
        match = ["pair", "aggregate", "array"];
        action = "indirect";
        bank = "integer";
        applies_to = ["results"];
    }

    rule "integer" {
        match = ["integer", "pointer"];
        action = "split";
        bank = "integer";
        max_bits = 64;
        unit_bits = 32;
    }

    rule "argument-memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}

# A record fills t0 and t1 and continues on the stack.
abi "mips_partial" {
    architecture = "mips";
    address_bits = 32;
    function_selectable = true;
    features = ["fp32"];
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
        arguments = ["t0", "t1"];
        results = ["v0", "v1"];
    }

    rule "record" {
        match = ["pair", "aggregate", "array"];
        action = "coerce";
        bank = "integer";
        unit_bits = 32;
        applies_to = ["arguments"];
    }

    rule "record-result" {
        match = ["pair", "aggregate", "array"];
        action = "indirect";
        bank = "integer";
        applies_to = ["results"];
    }

    rule "integer" {
        match = ["integer", "pointer"];
        action = "split";
        bank = "integer";
        max_bits = 64;
        unit_bits = 32;
    }

    rule "argument-memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}
