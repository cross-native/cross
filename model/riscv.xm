# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# RISC-V ELF psABI, integer and hardware floating-point calling conventions.

abi "ilp32" {
    architecture = "riscv";
    address_bits = 32;
    llvm_calling_convention = "";
    gcc_calling_attribute = "";
    type.char = "u8";
    type.short = "i16";
    type.int = "i32";
    type.long = "i32";
    type.long_long = "i64";
    type.size_t = "u32";
    type.ptrdiff_t = "i32";
    type.intmax_t = "i64";
    type.wchar_t = "i32";
    type.wint_t = "u32";
    type.float = "f32";
    type.double = "f64";
    type.long_double = "f128";
    compilation_selectable = true;
    function_selectable = true;
    argument_register_failure = "partial";
    result_register_failure = "error";
    stack_layout = "packed";
    writable_stack_arguments = true;
    argument_stack_base = 0;
    stack_alignment = 16;
    stack_slot_bytes = 4;
    return_address_bytes = 0;
    stack_order = ["arguments"];
    variadic_supported = true;
    variadic_home_bank = "integer";
    variadic_home_base = -32;
    variadic_home_stride = 4;
    variadic_va_list_bytes = 4;
    variadic_va_list_alignment = 4;
    reserved_registers = ["x0", "x2", "x3", "x4"];
    call_clobbers = ["x1", "x5", "x6", "x7", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x28", "x29", "x30", "x31", "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17", "f18", "f19", "f20", "f21", "f22", "f23", "f24", "f25", "f26", "f27", "f28", "f29", "f30", "f31", "memory"];

    bank "integer" {
        class = "integer";
        cursor = "integer";
        register_bits = 32;
        arguments = ["x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17"];
        results = ["x10", "x11"];
    }
    bank "reference" {
        class = "integer";
        cursor = "integer";
        register_bits = 32;
        arguments = ["x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17"];
    }
    variadic_state "va_list" {
        type = "void*";
        kind = "cursor_address";
        cursor = "integer";
        base = -32;
        stride = 4;
        llvm_va_list_offset = 0;
    }
    rule "zero" { match = ["zero"]; action = "ignore"; }
    rule "small" {
        match = ["integer"];
        members = "none";
        action = "direct";
        bank = "integer";
        max_bits = 32;
        carrier_bits = 32;
        promotion = "type";
        extension = "sign";
    }
    rule "unnamed" {
        applies_to = ["variadic_arguments"];
        match = ["any"];
        members = "none";
        max_bits = 64;
        action = "coerce";
        bank = "integer";
        unit_bits = 32;
        cursor_alignment = "value";
        stack_alignment = "value";
    }
    rule "words" {
        match = ["any"];
        members = "none";
        action = "coerce";
        max_bits = 64;
        bank = "integer";
        unit_bits = 32;
        stack_alignment = "value";
    }
    # Pointers to arguments are part of the ordinary register save area.
    # The hidden result pointer has no corresponding return register.
    rule "large-argument" {
        applies_to = ["fixed_arguments", "variadic_arguments"];
        match = ["any"];
        members = "none";
        action = "indirect";
        bank = "integer";
    }
    rule "large" {
        match = ["any"];
        members = "none";
        action = "indirect";
        bank = "reference";
    }
}

abi "rvx32" {
    architecture = "riscv";
    inherits = "ilp32";
    aliases = ["x", "auto"];
    private_carrier_bits = 32;
}

abi "ilp32e" {
    architecture = "riscv";
    inherits = "ilp32";
    elf_abi_tag = "embedded";
    stack_alignment = 4;
    variadic_home_base = -24;
    call_clobbers = ["x1", "x5", "x6", "x7", "x10", "x11", "x12", "x13", "x14", "x15", "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17", "f18", "f19", "f20", "f21", "f22", "f23", "f24", "f25", "f26", "f27", "f28", "f29", "f30", "f31", "memory"];
    bank "integer" {
        class = "integer";
        cursor = "integer";
        register_bits = 32;
        arguments = ["x10", "x11", "x12", "x13", "x14", "x15"];
        results = ["x10", "x11"];
    }
    bank "reference" {
        class = "integer";
        cursor = "integer";
        register_bits = 32;
        arguments = ["x10", "x11", "x12", "x13", "x14", "x15"];
    }
    variadic_state "va_list" {
        type = "void*";
        kind = "cursor_address";
        cursor = "integer";
        base = -24;
        stride = 4;
        llvm_va_list_offset = 0;
    }
    remove rule "unnamed";
}

abi "ilp32f" {
    architecture = "riscv";
    inherits = "ilp32";
    elf_abi_tag = "single";
    call_clobbers = ["x1", "x5", "x6", "x7", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x28", "x29", "x30", "x31", "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17", "f28", "f29", "f30", "f31", "memory"];
    call_preserved_views = ["single8", "single9", "single18", "single19", "single20", "single21", "single22", "single23", "single24", "single25", "single26", "single27"];
    bank "floating" {
        class = "floating";
        cursor = "floating";
        register_bits = 32;
        arguments = ["f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17"];
        results = ["f10", "f11"];
    }
    rule "fp" {
        before = "small";
        applies_to = ["fixed_arguments", "results"];
        match = ["floating"];
        action = "direct";
        max_bits = 32;
        bank = "floating";
        require_argument_bank_capacity = true;
    }
    rule "integer-member" {
        before = "small";
        members = "only";
        match = ["integer", "pointer"];
        action = "direct";
        max_bits = 32;
        bank = "integer";
    }
    rule "fp-record" {
        before = "small";
        applies_to = ["fixed_arguments", "results"];
        match = ["structure", "array"];
        action = "flatten";
        max_members = 2;
        member_banks = ["integer", "floating"];
        required_member_bank = "floating";
        require_argument_bank_capacity = true;
    }
}

abi "ilp32d" {
    architecture = "riscv";
    inherits = "ilp32";
    elf_abi_tag = "double";
    call_clobbers = ["x1", "x5", "x6", "x7", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x28", "x29", "x30", "x31", "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17", "f28", "f29", "f30", "f31", "memory"];
    call_preserved_views = ["f8", "f9", "f18", "f19", "f20", "f21", "f22", "f23", "f24", "f25", "f26", "f27"];
    bank "floating" {
        class = "floating";
        cursor = "floating";
        register_bits = 64;
        arguments = ["f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17"];
        results = ["f10", "f11"];
    }
    rule "fp" {
        before = "small";
        applies_to = ["fixed_arguments", "results"];
        match = ["floating"];
        action = "direct";
        max_bits = 64;
        bank = "floating";
        require_argument_bank_capacity = true;
    }
    rule "integer-member" {
        before = "small";
        members = "only";
        match = ["integer", "pointer"];
        action = "direct";
        max_bits = 32;
        bank = "integer";
    }
    rule "fp-record" {
        before = "small";
        applies_to = ["fixed_arguments", "results"];
        match = ["structure", "array"];
        action = "flatten";
        max_members = 2;
        member_banks = ["integer", "floating"];
        required_member_bank = "floating";
        require_argument_bank_capacity = true;
    }
}

abi "lp64" {
    architecture = "riscv";
    address_bits = 64;
    llvm_calling_convention = "";
    gcc_calling_attribute = "";
    type.char = "u8";
    type.short = "i16";
    type.int = "i32";
    type.long = "i64";
    type.long_long = "i64";
    type.size_t = "u64";
    type.ptrdiff_t = "i64";
    type.intmax_t = "i64";
    type.wchar_t = "i32";
    type.wint_t = "u32";
    type.float = "f32";
    type.double = "f64";
    type.long_double = "f128";
    compilation_selectable = true;
    function_selectable = true;
    argument_register_failure = "partial";
    result_register_failure = "error";
    stack_layout = "packed";
    writable_stack_arguments = true;
    argument_stack_base = 0;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 0;
    stack_order = ["arguments"];
    variadic_supported = true;
    variadic_home_bank = "integer";
    variadic_home_base = -64;
    variadic_home_stride = 8;
    variadic_va_list_bytes = 8;
    variadic_va_list_alignment = 8;
    reserved_registers = ["x0", "x2", "x3", "x4"];
    call_clobbers = ["x1", "x5", "x6", "x7", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x28", "x29", "x30", "x31", "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17", "f18", "f19", "f20", "f21", "f22", "f23", "f24", "f25", "f26", "f27", "f28", "f29", "f30", "f31", "memory"];

    bank "integer" {
        class = "integer";
        cursor = "integer";
        register_bits = 64;
        arguments = ["x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17"];
        results = ["x10", "x11"];
    }
    bank "reference" {
        class = "integer";
        cursor = "integer";
        register_bits = 64;
        arguments = ["x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17"];
    }
    variadic_state "va_list" {
        type = "void*";
        kind = "cursor_address";
        cursor = "integer";
        base = -64;
        stride = 8;
        llvm_va_list_offset = 0;
    }
    rule "zero" { match = ["zero"]; action = "ignore"; }
    rule "small" {
        match = ["integer"];
        members = "none";
        action = "direct";
        bank = "integer";
        max_bits = 32;
        carrier_bits = 32;
        promotion = "type";
        extension = "sign";
    }
    rule "unnamed" {
        applies_to = ["variadic_arguments"];
        match = ["any"];
        members = "none";
        max_bits = 128;
        action = "coerce";
        bank = "integer";
        unit_bits = 64;
        cursor_alignment = "value";
        stack_alignment = "value";
    }
    rule "words" {
        match = ["any"];
        members = "none";
        action = "coerce";
        max_bits = 128;
        bank = "integer";
        unit_bits = 64;
        stack_alignment = "value";
    }
    # Pointers to arguments are part of the ordinary register save area.
    # The hidden result pointer has no corresponding return register.
    rule "large-argument" {
        applies_to = ["fixed_arguments", "variadic_arguments"];
        match = ["any"];
        members = "none";
        action = "indirect";
        bank = "integer";
    }
    rule "large" {
        match = ["any"];
        members = "none";
        action = "indirect";
        bank = "reference";
    }
}

abi "rvx64" {
    architecture = "riscv";
    inherits = "lp64";
    aliases = ["x", "auto"];
    private_carrier_bits = 64;
}

abi "lp64f" {
    architecture = "riscv";
    inherits = "lp64";
    elf_abi_tag = "single";
    call_clobbers = ["x1", "x5", "x6", "x7", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x28", "x29", "x30", "x31", "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17", "f28", "f29", "f30", "f31", "memory"];
    call_preserved_views = ["single8", "single9", "single18", "single19", "single20", "single21", "single22", "single23", "single24", "single25", "single26", "single27"];
    bank "floating" {
        class = "floating";
        cursor = "floating";
        register_bits = 32;
        arguments = ["f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17"];
        results = ["f10", "f11"];
    }
    rule "fp" {
        before = "small";
        applies_to = ["fixed_arguments", "results"];
        match = ["floating"];
        action = "direct";
        max_bits = 32;
        bank = "floating";
        require_argument_bank_capacity = true;
    }
    rule "integer-member" {
        before = "small";
        members = "only";
        match = ["integer", "pointer"];
        action = "direct";
        max_bits = 64;
        bank = "integer";
    }
    rule "fp-record" {
        before = "small";
        applies_to = ["fixed_arguments", "results"];
        match = ["structure", "array"];
        action = "flatten";
        max_members = 2;
        member_banks = ["integer", "floating"];
        required_member_bank = "floating";
        require_argument_bank_capacity = true;
    }
}

abi "lp64d" {
    architecture = "riscv";
    inherits = "lp64";
    elf_abi_tag = "double";
    call_clobbers = ["x1", "x5", "x6", "x7", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x28", "x29", "x30", "x31", "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17", "f28", "f29", "f30", "f31", "memory"];
    call_preserved_views = ["f8", "f9", "f18", "f19", "f20", "f21", "f22", "f23", "f24", "f25", "f26", "f27"];
    bank "floating" {
        class = "floating";
        cursor = "floating";
        register_bits = 64;
        arguments = ["f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17"];
        results = ["f10", "f11"];
    }
    rule "fp" {
        before = "small";
        applies_to = ["fixed_arguments", "results"];
        match = ["floating"];
        action = "direct";
        max_bits = 64;
        bank = "floating";
        require_argument_bank_capacity = true;
    }
    rule "integer-member" {
        before = "small";
        members = "only";
        match = ["integer", "pointer"];
        action = "direct";
        max_bits = 64;
        bank = "integer";
    }
    rule "fp-record" {
        before = "small";
        applies_to = ["fixed_arguments", "results"];
        match = ["structure", "array"];
        action = "flatten";
        max_members = 2;
        member_banks = ["integer", "floating"];
        required_member_bank = "floating";
        require_argument_bank_capacity = true;
    }
}

# Prefix CPUs name the bases and extension spellings of an ISA string.
cpu "generic" { architecture = "riscv"; features = ["i"]; }
cpu "rv32" {
    architecture = "riscv";
    address_bits = 32;
    features = ["rv32"];
    feature_spelling = ["!i:2p1:2p0", "!e:2p0:1p9", "!g", "m:2p0", "a:2p1:2p0", "f:2p2:2p0", "d:2p2:2p0",
                        "c:2p0", "b:1p0", "v:1p0", "h:1p0", "zicsr:2p0", "zifencei:2p0", "zicntr:2p0",
                        "zihpm:2p0", "zmmul:1p0", "zaamo:1p0", "zalrsc:1p0", "zba:1p0", "zbb:1p0", "zbc:1p0",
                        "zbs:1p0", "zbkb:1p0", "zbkc:1p0", "zicond:1p0", "zfa:1p0", "zfh:1p0", "zfhmin:1p0",
                        "zacas:1p0", "zabha:1p0", "zawrs:1p0", "zicbom:1p0", "zicboz:1p0", "zicbop:1p0", "zimop:1p0",
                        "zca:1p0", "zcb:1p0", "zcd:1p0", "zcf:1p0", "zcmp:1p0", "zcmt:1p0", "zcmop:1p0",
                        "zihintpause:1p0", "zihintntl:1p0", "ztso:1p0", "zkt:1p0", "ziccif:1p0", "ziccrse:1p0", "ziccamoa:1p0",
                        "zicclsm:1p0", "za64rs:1p0", "zic64b:1p0", "zvfhmin:1p0", "zvbb:1p0", "zvkt:1p0", "supm:1p0",
                        "svinval:1p0", "smstateen:1p0", "smrnmi:1p0", "smctr:1p0", "ssctr:1p0", "zvl128b:1p0"];
}

cpu "rv64" {
    architecture = "riscv";
    address_bits = 64;
    features = ["rv64"];
    feature_spelling = ["!i:2p1:2p0", "!e:2p0:1p9", "!g", "m:2p0", "a:2p1:2p0", "f:2p2:2p0", "d:2p2:2p0",
                        "c:2p0", "b:1p0", "v:1p0", "h:1p0", "zicsr:2p0", "zifencei:2p0", "zicntr:2p0",
                        "zihpm:2p0", "zmmul:1p0", "zaamo:1p0", "zalrsc:1p0", "zba:1p0", "zbb:1p0", "zbc:1p0",
                        "zbs:1p0", "zbkb:1p0", "zbkc:1p0", "zicond:1p0", "zfa:1p0", "zfh:1p0", "zfhmin:1p0",
                        "zacas:1p0", "zabha:1p0", "zawrs:1p0", "zicbom:1p0", "zicboz:1p0", "zicbop:1p0", "zimop:1p0",
                        "zca:1p0", "zcb:1p0", "zcd:1p0", "zcf:1p0", "zcmp:1p0", "zcmt:1p0", "zcmop:1p0",
                        "zihintpause:1p0", "zihintntl:1p0", "ztso:1p0", "zkt:1p0", "ziccif:1p0", "ziccrse:1p0", "ziccamoa:1p0",
                        "zicclsm:1p0", "za64rs:1p0", "zic64b:1p0", "zvfhmin:1p0", "zvbb:1p0", "zvkt:1p0", "supm:1p0",
                        "svinval:1p0", "smstateen:1p0", "smrnmi:1p0", "smctr:1p0", "ssctr:1p0", "zvl128b:1p0"];
}

cpu "generic-rv64" {
    architecture = "riscv";
    address_bits = 64;
    features = ["rv64", "i", "m", "a", "f", "d", "c", "zicsr", "zifencei"];
}

cpu "generic-rv32" {
    architecture = "riscv";
    address_bits = 32;
    features = ["rv32", "i", "m", "a", "c", "zicsr", "zifencei"];
}

# U74 Core Complex Manual 21G3, table 6. Load assumes an L1 hit.
cpu "sifive-u74" {
    architecture = "riscv";
    address_bits = 64;
    features = ["rv64", "i", "m", "a", "f", "d", "c", "zicsr", "zifencei", "zicntr"];
    issue_width = 2;
    in_order = true;
    schedule = ["load=3", "mul=3", "div-min=6", "div-max=68"];
}

# SiFive Performance P550 product description.
cpu "sifive-p550" {
    architecture = "riscv";
    address_bits = 64;
    features = ["rv64", "i", "m", "a", "f", "d", "c", "zicsr", "zifencei"];
    issue_width = 3;
    in_order = false;
}

# Hazard3 manual, appendix A, fast multiplier and two divide bits per cycle.
cpu "hazard3" {
    architecture = "riscv";
    address_bits = 32;
    features = ["rv32", "i", "m", "a", "c", "zicsr", "zifencei", "zba", "zbb", "zbs", "zcb", "zcmp"];
    issue_width = 1;
    in_order = true;
    schedule = ["load=2", "mul=1", "div-min=18", "div-max=19"];
}

cpu "rva20u64" {
    architecture = "riscv";
    address_bits = 64;
    features = ["rv64", "i", "m", "a", "f", "d", "c", "zicsr", "zicntr", "ziccif", "ziccrse", "ziccamoa", "zicclsm"];
}

cpu "rva20" { architecture = "riscv"; address_bits = 64; inherits = "rva20u64"; }
cpu "rva22u64" {
    architecture = "riscv";
    address_bits = 64;
    features = ["rv64", "i", "m", "a", "f", "d", "c", "zicsr", "zicntr", "ziccif", "ziccrse", "ziccamoa", "zicclsm", "b", "zihpm", "za64rs", "zihintpause", "zic64b", "zicbom", "zicbop", "zicboz", "zfhmin", "zkt"];
}

cpu "rva22" { architecture = "riscv"; address_bits = 64; inherits = "rva22u64"; }
cpu "rva23u64" {
    architecture = "riscv";
    address_bits = 64;
    features = ["rv64", "i", "m", "a", "f", "d", "c", "zicsr", "zicntr", "ziccif", "ziccrse", "ziccamoa", "zicclsm", "b", "zihpm", "za64rs", "zihintpause", "zic64b", "zicbom", "zicbop", "zicboz", "zfhmin", "zkt", "v", "zvfhmin", "zvbb", "zvkt", "zihintntl", "zicond", "zimop", "zcmop", "zcb", "zfa", "zawrs", "supm"];
}

cpu "rva23" { architecture = "riscv"; address_bits = 64; inherits = "rva23u64"; }

profile "riscv32-elf" {
    target = "riscv32-unknown-elf";
    default_for = ["riscv32-*"];
    abi = "auto";
    mangling = "cross";
    m.arch = "generic-rv32";
}

profile "riscv32-linux" {
    target = "riscv32-unknown-linux-gnu";
    default_for = ["riscv32-*-linux*", "riscv32-linux*"];
    abi = "auto";
    mangling = "cross";
    m.arch = "generic-rv32";
}

profile "riscv64-elf" {
    target = "riscv64-unknown-elf";
    default_for = ["riscv64-*"];
    abi = "auto";
    mangling = "cross";
    m.arch = "generic-rv64";
}

profile "riscv64-linux" {
    target = "riscv64-unknown-linux-gnu";
    default_for = ["riscv64-*-linux*", "riscv64-linux*"];
    abi = "auto";
    mangling = "cross";
    m.arch = "generic-rv64";
}

abi "riscv_machine" {
    architecture = "riscv";
    interrupt = ["machine"];
    interrupt_return = ["mret"];
    entry_stack_residue = 0;
    stack_alignment = 16;
    stack_slot_bytes = 4;
    call_clobbers = ["memory"];
}

abi "riscv_supervisor" {
    architecture = "riscv";
    interrupt = ["supervisor"];
    interrupt_return = ["sret"];
    entry_stack_residue = 0;
    stack_alignment = 16;
    stack_slot_bytes = 4;
    call_clobbers = ["memory"];
}
