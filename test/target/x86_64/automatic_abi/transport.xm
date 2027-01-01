# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

abi "high_bytes" {
    architecture = "x86-64";
    address_bits = 64;
    function_selectable = true;
    argument_register_failure = "error";
    result_register_failure = "error";
    stack_layout = "packed";
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    stack_order = ["arguments"];
    call_clobbers = ["rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11", "flags", "memory"];

    bank "byte" {
        class = "integer";
        register_bits = 8;
        arguments = ["ah", "ch", "al"];
        results = ["dh"];
    }
    rule "byte_record" {
        match = ["aggregate"];
        action = "coerce";
        bank = "byte";
        max_bits = 24;
        unit_bits = 8;
        carrier_bits = 8;
    }
    rule "byte" {
        match = ["integer"];
        action = "direct";
        bank = "byte";
        max_bits = 8;
    }
}

abi "flatten_shadow" {
    variadic_supported = true;
    architecture = "x86-64";
    address_bits = 64;
    function_selectable = true;
    argument_register_failure = "error";
    result_register_failure = "error";
    stack_layout = "packed";
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    stack_order = ["arguments"];
    call_clobbers = ["rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11",
                       "xmm0", "xmm1", "xmm2", "xmm3", "flags", "memory"];

    bank "integer" {
        class = "integer";
        cursor = "position";
        register_bits = 64;
        arguments = ["rdi", "rdx", "rcx", "r8"];
        results = ["rax"];
    }
    bank "floating" {
        class = "simd";
        cursor = "position";
        register_bits = 64;
        arguments = ["xmm0", "xmm1", "xmm2", "xmm3"];
        results = ["xmm0"];
    }
    rule "record" {
        match = ["aggregate", "pair"];
        action = "flatten";
    }
    rule "integer" {
        match = ["integer", "pointer"];
        action = "direct";
        bank = "integer";
        max_bits = 64;
    }
    rule "floating" {
        match = ["floating"];
        action = "direct";
        bank = "floating";
        max_bits = 64;
    }
    variadic_shadow "floating_bits" {
        source_bank = "floating";
        target_bank = "integer";
        fixed_arguments = true;
        unnamed_arguments = true;
    }
}

abi "indirect32" {
    architecture = "x86-64";
    address_bits = 32;
    function_selectable = true;
    argument_register_failure = "error";
    result_register_failure = "error";
    stack_layout = "packed";
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    stack_order = ["arguments"];
    call_clobbers = ["rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11", "flags", "memory"];

    bank "address" {
        class = "integer";
        register_bits = 32;
        arguments = ["edi", "esi"];
        results = ["eax"];
    }
    rule "record" {
        match = ["aggregate", "pair"];
        action = "indirect";
        bank = "address";
        copy = "callee";
        applies_to = ["arguments"];
    }
    rule "result" {
        match = ["aggregate", "pair"];
        action = "indirect";
        bank = "address";
        applies_to = ["results"];
    }
}

abi "mask32" {
    architecture = "x86-64";
    address_bits = 64;
    function_selectable = true;
    argument_register_failure = "error";
    result_register_failure = "error";
    stack_layout = "packed";
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    stack_order = ["arguments"];
    call_clobbers = ["rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11", "flags", "memory"];

    bank "opmask" {
        class = "mask";
        register_bits = 32;
        arguments = ["k1", "k2"];
        results = ["k3"];
    }
    rule "opmask" {
        match = ["integer"];
        action = "direct";
        bank = "opmask";
        max_bits = 32;
    }
}

abi "signed24" {
    architecture = "x86-64";
    address_bits = 64;
    function_selectable = true;
    argument_register_failure = "error";
    result_register_failure = "error";
    stack_layout = "packed";
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    stack_order = ["arguments"];
    call_clobbers = ["rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11", "flags", "memory"];
    bank "record" {
        class = "integer";
        register_bits = 64;
        arguments = ["rdi"];
        results = ["rax"];
    }
    rule "record" {
        match = ["aggregate"];
        action = "coerce";
        bank = "record";
        max_bits = 24;
        unit_bits = 24;
        carrier_bits = 24;
        extension = "sign";
    }
}

abi "pair87" {
    architecture = "x86-64";
    address_bits = 64;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    call_clobbers = ["rax", "st0", "st1", "flags", "memory"];
    bank "floating" {
        class = "x87";
        register_bits = 80;
        arguments = [];
        results = ["st0", "st1"];
    }
    rule "real" {
        match = ["floating"];
        action = "direct";
        bank = "floating";
        min_bits = 80;
        max_bits = 80;
        applies_to = ["results"];
    }
    rule "pair" {
        match = ["aggregate"];
        action = "flatten";
        uniform_members = true;
        max_members = 2;
        member_banks = ["floating"];
        applies_to = ["results"];
    }
}

abi "bytes" {
    architecture = "x86-64";
    address_bits = 64;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    call_clobbers = ["rax", "zmm0", "flags", "memory"];
    bank "lanes" {
        class = "simd";
        register_bits = 128;
        arguments = ["xmm0"];
        results = ["xmm0"];
    }
    rule "byte" {
        match = ["integer"];
        action = "direct";
        bank = "lanes";
        min_bits = 8;
        max_bits = 8;
    }
}
