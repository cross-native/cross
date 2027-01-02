# MIPS family ABI and profile definitions. ISA legality, byte order, and CPU
# scheduling are selected by the compiled target registry; this model owns
# external data-transport policy, object ABI tags (elf_abi_tag), and the
# private-call conventions (private_carrier_bits).

abi "x32" {
    architecture = "mips";
    address_bits = 32;
    aliases = ["x"];
    llvm_calling_convention = "";
    gcc_calling_attribute = "";
    compilation_selectable = true;
    function_selectable = true;
    # 32-bit carriers use the paired 32-bit FPR convention, as o32 does.
    features = ["fp32"];
    private_carrier_bits = 32;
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
    variadic_save_banks = ["integer", "floating"];
    variadic_save_alignment = 8;
    variadic_va_list_bytes = 16;
    variadic_va_list_alignment = 4;
    call_clobbers = [
        "vf1", "vf2", "vf3", "vf4", "vf5", "vf6", "vf7", "vf8",
        "vf9", "vf10", "vf11", "vf12", "vf13", "vf14", "vf15", "vf16",
        "vf17", "vf18", "vf19", "vf20", "vf21", "vf22", "vf23", "vf24",
        "vf25", "vf26", "vf27", "vf28", "vf29", "vf30", "vf31", "vi1",
        "vi2", "vi3", "vi4", "vi5", "vi6", "vi7", "vi8", "vi9",
        "vi10", "vi11", "vi12", "vi13", "vi14", "vi15",
        "vfpu0", "vfpu1", "vfpu2", "vfpu3", "vfpu4", "vfpu5", "vfpu6", "vfpu7", "flags",
        "at", "v0", "v1", "a0", "a1", "a2", "a3",
        "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
        "t8", "t9", "k0", "k1", "gp", "ra", "hi", "lo", "hi1", "lo1", "sa",
        "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7",
        "f8", "f9", "f10", "f11", "f12", "f13", "f14", "f15",
        "f16", "f17", "f18", "f19", "f20", "f21", "f22", "f23",
        "f24", "f25", "f26", "f27", "f28", "f29", "f30", "f31",
        "memory"
    ];

    bank "integer" {
        class = "integer";
        cursor = "integer";
        # Cross has a stable ABI for a 32-bit MIPS data model.  MIPS III may
        # use 64-bit GPR operations inside a function, but changing public
        # argument widths with -march would make separately compiled objects
        # incompatible.
        register_bits = 32;
        # Volatile channels come first so ordinary calls leave s0-s7 intact.
        arguments = [
            "a0", "a1", "a2", "a3",
            "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
            "t8", "t9",
            "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7"
        ];
        results = ["v0", "v1", "a0", "a1"];
    }

    bank "floating" {
        class = "floating";
        cursor = "floating";
        register_bits = 64;
        arguments = [
            "f12", "f14", "f16", "f18", "f4", "f6", "f8", "f10"
        ];
        results = ["f0", "f2", "f4", "f6"];
    }

    variadic_state "overflow_arg_area" {
        type = "void*";
        kind = "stack_address";
    }

    variadic_state "gp_arg_area" {
        type = "u32*";
        kind = "register_save_address";
        cursor = "integer";
        stride = 4;
    }

    variadic_state "fp_arg_area" {
        type = "f64*";
        kind = "register_save_address";
        cursor = "floating";
        base = 88;
        stride = 8;
    }

    variadic_state "gp_offset" {
        type = "u16";
        kind = "cursor_offset";
        cursor = "integer";
        stride = 1;
    }

    variadic_state "fp_offset" {
        type = "u16";
        kind = "cursor_offset";
        cursor = "floating";
        stride = 1;
    }

    variadic_state "va_list" {
        type = "void*";
        kind = "record_address";
        fields = ["gp_offset", "fp_offset", "overflow_arg_area",
                  "gp_arg_area", "fp_arg_area"];
    }

    rule "zero" {
        match = ["zero"];
        action = "ignore";
    }

    rule "integer" {
        match = ["integer", "pointer"];
        action = "split";
        bank = "integer";
        min_bits = 1;
        max_bits = 128;
        unit_bits = 32;
        carrier_bits = 32;
    }

    rule "floating32" {
        match = ["floating"];
        action = "direct";
        bank = "floating";
        min_bits = 32;
        max_bits = 32;
        requires_features = ["hard-float"];
    }

    rule "floating64" {
        match = ["floating"];
        action = "direct";
        bank = "floating";
        min_bits = 64;
        max_bits = 64;
        requires_features = ["hard-float"];
        forbids_features = ["single-float"];
    }

    rule "floating-soft" {
        match = ["floating"];
        action = "split";
        bank = "integer";
        min_bits = 32;
        max_bits = 128;
        unit_bits = 32;
    }

    rule "vector-words" {
        match = ["vector"];
        action = "coerce";
        bank = "integer";
        min_bits = 1;
        max_bits = 128;
        unit_bits = 32;
    }

    rule "vector-wide-input" {
        match = ["vector"];
        action = "coerce";
        bank = "integer";
        min_bits = 1;
        max_bits = 256;
        unit_bits = 32;
        applies_to = ["arguments"];
    }

    rule "aggregate-registers" {
        match = ["pair", "aggregate", "array"];
        action = "flatten";
        min_bits = 1;
        max_bits = 256;
        unit_bits = 32;
        merge_banks = ["integer", "floating"];
        require_natural_alignment = true;
        require_result_bank_capacity = true;
    }

    rule "aggregate-result-memory" {
        match = ["pair", "aggregate", "array", "vector"];
        action = "indirect";
        bank = "integer";
        applies_to = ["results"];
    }

    rule "argument-memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}

abi "x32-rsp" {
    inherits = "x32";
    aliases = [];
    features = [];
    natural_alignment_limit = 16;
    bank "floating" {
        class = "floating";
        cursor = "floating";
        register_bits = 128;
        arguments = ["v00", "v01", "v02", "v03", "v04", "v05", "v06", "v07",
                     "v08", "v09", "v10", "v11", "v12", "v13", "v14", "v15"];
        results = ["v00", "v01", "v02", "v03"];
    }
    rule "vector-words" {
        match = ["vector"];
        action = "direct";
        bank = "floating";
        min_bits = 128;
        max_bits = 128;
    }
    // Each vector of a record has a register of its own. A record with
    // other fields beside its vectors travels in memory.
    rule "vector-fields" {
        match = ["aggregate", "array"];
        action = "flatten";
        min_bits = 128;
        max_bits = 512;
        uniform_members = true;
        max_members = 4;
        member_banks = ["floating"];
    }
    rule "aggregate-registers" {
        match = ["pair", "aggregate", "array"];
        action = "flatten";
        min_bits = 1;
        max_bits = 256;
        unit_bits = 32;
        merge_banks = ["integer"];
        require_natural_alignment = true;
        require_result_bank_capacity = true;
    }
}

abi "cp0" {
    architecture = "mips";
    interrupt = ["irq"];
    requires_features = ["mips3"];
    interrupt_return = ["eret"];
    stack_alignment = 16;
    stack_slot_bytes = 4;
    call_clobbers = ["k0", "k1", "memory"];
    reserved_registers = ["k0", "k1"];
}

abi "cp0_32" {
    inherits = "cp0";
    requires_features = ["mips32"];
}

abi "cp0_allegrex" {
    inherits = "cp0";
    requires_features = ["allegrex"];
    forbids_features = ["mips32", "mips3"];
}

abi "cp0_rfe" {
    inherits = "cp0";
    requires_features = [];
    forbids_features = ["mips32", "mips3", "allegrex"];
    interrupt_return = ["jr", "k0", "rfe"];
}

abi "cp0_nested" {
    inherits = "cp0";
    interrupt = ["irq_nested"];
    save_exception_state = true;
}

abi "cp0_32_nested" {
    inherits = "cp0_32";
    interrupt = ["irq_nested"];
    save_exception_state = true;
}

abi "cp0_allegrex_nested" {
    inherits = "cp0_allegrex";
    interrupt = ["irq_nested"];
    save_exception_state = true;
}

abi "cp0_rfe_nested" {
    inherits = "cp0_rfe";
    interrupt = ["irq_nested"];
    save_exception_state = true;
}


# The Cross ABI with 64-bit registers, for MIPS III and later. It clears
# address_bits so the triple decides: 32-bit addresses and ELF32 objects for
# mips and mipsel triples, 64-bit addresses and ELF64 objects for mips64 and
# mips64el triples. Pointers, hidden result channels, and the va_list area
# (its states rounded up to 8 bytes) follow that width. Each scalar
# through 64 bits consumes one GPR and wider integers split into 64-bit
# carriers. The s-register bank remains stable across a call and doubles as
# the overflow register-argument bank after every volatile channel is
# consumed. Every rule requires MIPS III, so selecting this ABI on a
# 32-bit-GPR CPU fails classification instead of silently degrading to a
# different wire format. At its 32-bit width the alias x yields to x32.
abi "x64" {
    inherits = "x32";
    aliases = ["x"];
    private_carrier_bits = 64;
    remove address_bits;
    remove variadic_va_list_bytes;
    features = [];
    # Records keep n64's layout: a 128-bit integer has 16-byte alignment.
    natural_alignment_limit = 16;
    stack_slot_bytes = 8;
    variadic_va_list_alignment = 8;

    bank "integer" {
        class = "integer";
        cursor = "integer";
        register_bits = 64;
        # Volatile channels come first so ordinary calls leave s0-s7 intact.
        # Very wide signatures may still pass trailing values through the
        # stable bank; the caller treats each register it writes as an exact
        # call-site clobber even though the callee preserves its incoming bits.
        arguments = [
            "a0", "a1", "a2", "a3",
            "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
            "t8", "t9",
            "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7"
        ];
        results = ["v0", "v1", "a0", "a1"];
    }

    variadic_state "gp_arg_area" {
        type = "u64*";
        kind = "register_save_address";
        cursor = "integer";
        stride = 8;
    }

    variadic_state "fp_arg_area" {
        type = "f64*";
        kind = "register_save_address";
        cursor = "floating";
        base = 176;
        stride = 8;
    }

    remove rule "integer";
    remove rule "vector-words";
    remove rule "vector-wide-input";
    remove rule "aggregate-registers";

    rule "zero" {
        match = ["zero"];
        action = "ignore";
        requires_features = ["mips3"];
    }

    rule "integer-small" {
        before = "floating32";
        match = ["integer", "pointer"];
        action = "direct";
        bank = "integer";
        min_bits = 1;
        max_bits = 64;
        carrier_bits = 64;
        requires_features = ["mips3"];
    }

    rule "integer-wide" {
        before = "floating32";
        match = ["integer"];
        action = "split";
        bank = "integer";
        min_bits = 65;
        max_bits = 128;
        unit_bits = 64;
        carrier_bits = 64;
        requires_features = ["mips3"];
    }

    # A single-precision FPU has no register for a doubleword of a record.
    rule "floating32-member" {
        match = ["floating"];
        action = "coerce";
        bank = "integer";
        max_bits = 32;
        unit_bits = 64;
        members = "only";
        requires_features = ["mips3", "single-float"];
    }

    rule "floating32" {
        match = ["floating"];
        action = "direct";
        bank = "floating";
        min_bits = 32;
        max_bits = 32;
        requires_features = ["mips3", "hard-float"];
    }

    rule "floating64" {
        match = ["floating"];
        action = "direct";
        bank = "floating";
        min_bits = 64;
        max_bits = 64;
        requires_features = ["mips3", "hard-float"];
        forbids_features = ["single-float"];
    }

    rule "floating-soft" {
        match = ["floating"];
        action = "split";
        bank = "integer";
        min_bits = 32;
        max_bits = 128;
        unit_bits = 64;
        carrier_bits = 64;
        requires_features = ["mips3"];
    }

    rule "vector-dwords" {
        match = ["vector"];
        action = "coerce";
        bank = "integer";
        min_bits = 1;
        max_bits = 256;
        unit_bits = 64;

        before = "aggregate-result-memory";
        requires_features = ["mips3"];
    }

    rule "vector-wide-input64" {
        match = ["vector"];
        action = "coerce";
        bank = "integer";
        min_bits = 1;
        max_bits = 512;
        unit_bits = 64;
        before = "aggregate-result-memory";
        applies_to = ["arguments"];
        requires_features = ["mips3"];
    }

    rule "aggregate-argument-registers" {
        before = "aggregate-result-memory";
        match = ["pair", "aggregate", "array"];
        action = "flatten";
        min_bits = 1;
        max_bits = 512;
        unit_bits = 64;
        merge_banks = ["integer", "floating"];
        require_natural_alignment = true;
        applies_to = ["arguments"];
        requires_features = ["mips3"];
    }

    # At most four 64-bit pieces, which always fit the result registers of
    # either bank; larger records return through a hidden pointer.
    rule "aggregate-result-registers" {
        before = "aggregate-result-memory";
        match = ["pair", "aggregate", "array"];
        action = "flatten";
        min_bits = 1;
        max_bits = 256;
        unit_bits = 64;
        merge_banks = ["integer", "floating"];
        require_natural_alignment = true;
        applies_to = ["results"];
        requires_features = ["mips3"];
    }

    rule "aggregate-result-memory" {
        match = ["pair", "aggregate", "array", "vector"];
        action = "indirect";
        bank = "integer";
        applies_to = ["results"];
        requires_features = ["mips3"];
    }

    rule "argument-memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
        requires_features = ["mips3"];
    }
}

abi "o32" {
    architecture = "mips";
    address_bits = 32;
    aliases = ["32", "abi32"];
    llvm_calling_convention = "";
    gcc_calling_attribute = "";
    # The C types, for $::meta::abi_type and the format checkers.
    type.char = "i8";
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
    type.long_double = "f64";
    compilation_selectable = true;
    function_selectable = true;
    bare_elf_traditional_format = true;
    features = ["fp32"];  # FPRs as wide as the ABI's GPRs unless options select others.
    argument_register_failure = "partial";
    result_register_failure = "error";
    stack_layout = "slots";
    writable_stack_arguments = true;
    argument_stack_base = 16;
    stack_alignment = 8;
    stack_slot_bytes = 4;
    return_address_bytes = 0;
    stack_order = ["arguments"];
    variadic_supported = true;
    variadic_home_bank = "integer";
    variadic_home_base = 0;
    variadic_home_stride = 4;
    variadic_va_list_bytes = 4;
    variadic_va_list_alignment = 4;
    call_clobbers = [
        "vf1", "vf2", "vf3", "vf4", "vf5", "vf6", "vf7", "vf8",
        "vf9", "vf10", "vf11", "vf12", "vf13", "vf14", "vf15", "vf16",
        "vf17", "vf18", "vf19", "vf20", "vf21", "vf22", "vf23", "vf24",
        "vf25", "vf26", "vf27", "vf28", "vf29", "vf30", "vf31", "vi1",
        "vi2", "vi3", "vi4", "vi5", "vi6", "vi7", "vi8", "vi9",
        "vi10", "vi11", "vi12", "vi13", "vi14", "vi15",
        "vfpu0", "vfpu1", "vfpu2", "vfpu3", "vfpu4", "vfpu5", "vfpu6", "vfpu7", "flags",
        "at", "v0", "v1", "a0", "a1", "a2", "a3",
        "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
        "t8", "t9", "k0", "k1", "ra", "hi", "lo", "hi1", "lo1", "sa",
        "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7",
        "f8", "f9", "f10", "f11", "f12", "f13", "f14", "f15",
        "f16", "f17", "f18", "f19", "memory"
    ];
    # In -mabicalls code a callee computes its own gp from $t9, so callers
    # reload theirs after a call.
    pic_call_clobbers = ["gp"];

    # A 128-bit integer returns in v0, v1, a0, and a1, where GCC returns
    # its 16-byte scalar integer modes.
    bank "integer" {
        class = "integer";
        cursor = "argument-slot";
        register_bits = 32;
        arguments = ["a0", "a1", "a2", "a3"];
        results = ["v0", "v1", "a0", "a1"];
    }

    # The repeated f14 endpoint is intentional. A direct f64 consumes two
    # argument slots, while an f32 consumes one; therefore f14 is selected at
    # slot one after f32 and slot two after f64.
    bank "floating32" {
        class = "floating";
        cursor = "argument-slot";
        register_bits = 32;
        arguments = ["f12", "f14", "f14"];
        results = ["f0", "f2"];
    }

    bank "floating64" {
        class = "floating";
        cursor = "argument-slot";
        register_bits = 64;
        arguments = ["f12", "f14", "f14"];
        results = ["f0", "f2"];
    }

    variadic_state "arg_area" {
        type = "void*";
        kind = "cursor_address";
        cursor = "argument-slot";
        stride = 4;
    }

    # What C passes for a va_list: the address of the next argument slot.
    variadic_state "va_list" {
        type = "void*";
        kind = "cursor_address";
        cursor = "argument-slot";
        stride = 4;
    }

    rule "zero" {
        match = ["zero"];
        action = "ignore";
    }

    rule "integer-small" {
        match = ["integer", "pointer"];
        action = "direct";
        bank = "integer";
        min_bits = 1;
        max_bits = 32;
        carrier_bits = 32;
        extension = "sign";
        promotion = "type";
    }

    rule "integer-wide-argument" {
        match = ["integer"];
        action = "split";
        bank = "integer";
        min_bits = 33;
        max_bits = 128;
        unit_bits = 32;
        extension = "sign";
        cursor_alignment = "value";
        applies_to = ["arguments"];
    }

    rule "integer-wide-result" {
        match = ["integer"];
        action = "split";
        bank = "integer";
        min_bits = 33;
        max_bits = 128;
        unit_bits = 32;
        extension = "sign";
        applies_to = ["results"];
    }

    rule "leading-f64" {
        match = ["floating"];
        action = "direct";
        bank = "floating64";
        min_bits = 64;
        max_bits = 64;
        cursor_alignment = "value";
        cursor_advance = 2;
        argument_limit = 2;
        requires_unused_banks = ["integer"];
        requires_features = ["hard-float"];
        forbids_features = ["single-float"];
        applies_to = ["fixed_arguments"];
        variadic_functions = false;
    }

    rule "leading-f32" {
        match = ["floating"];
        action = "direct";
        bank = "floating32";
        min_bits = 32;
        max_bits = 32;
        argument_limit = 2;
        requires_unused_banks = ["integer"];
        requires_features = ["hard-float"];
        applies_to = ["fixed_arguments"];
        variadic_functions = false;
    }

    rule "floating64-result" {
        match = ["floating"];
        action = "direct";
        bank = "floating64";
        min_bits = 64;
        max_bits = 64;
        requires_features = ["hard-float"];
        forbids_features = ["single-float"];
        applies_to = ["results"];
    }

    rule "floating32-result" {
        match = ["floating"];
        action = "direct";
        bank = "floating32";
        min_bits = 32;
        max_bits = 32;
        requires_features = ["hard-float"];
        applies_to = ["results"];
    }

    rule "floating32-integer-argument" {
        match = ["floating"];
        action = "split";
        bank = "integer";
        min_bits = 32;
        max_bits = 32;
        unit_bits = 32;
        extension = "sign";
        applies_to = ["arguments"];
    }

    rule "floating-wide-integer-argument" {
        match = ["floating"];
        action = "split";
        bank = "integer";
        min_bits = 33;
        max_bits = 128;
        unit_bits = 32;
        extension = "sign";
        cursor_alignment = "value";
        applies_to = ["arguments"];
    }

    rule "floating-integer-result" {
        match = ["floating"];
        action = "split";
        bank = "integer";
        min_bits = 32;
        max_bits = 64;
        unit_bits = 32;
        extension = "sign";
        applies_to = ["results"];
    }

    rule "floating-wide-result-memory" {
        match = ["floating"];
        action = "indirect";
        bank = "integer";
        min_bits = 65;
        applies_to = ["results"];
    }

    # As GCC returns them, an integer vector through 16 bytes travels like an
    # integer of its size, two bytes in the low bits, and any other vector in
    # memory.
    rule "vector-result" {
        match = ["vector"];
        element_kinds = ["integer"];
        action = "coerce";
        bank = "integer";
        min_bits = 1;
        max_bits = 128;
        unit_bits = 32;
        applies_to = ["results"];
    }

    rule "aggregate-argument" {
        match = ["pair", "aggregate", "array", "vector"];
        action = "coerce";
        bank = "integer";
        min_bits = 1;
        unit_bits = 32;
        carrier_bits = 32;
        cursor_alignment = "value";
        applies_to = ["arguments"];
    }

    rule "aggregate-result-memory" {
        match = ["pair", "aggregate", "array", "vector"];
        action = "indirect";
        bank = "integer";
        applies_to = ["results"];
    }

    rule "argument-memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}

# MIPS n64 places every argument in one 64-bit slot sequence: slot k travels
# in a0-a7 or f12-f19 according to the value class, so both banks share one
# cursor.  Carriers are 64 bits wide, and narrower integers arrive extended.
# There is no caller home area; unnamed floating arguments use integer slots.
# A variadic definition stores its unnamed argument registers in its own
# frame directly below the stack arguments, so arg_area, like GCC's va_list,
# walks the registers and then the stack.
abi "n64" {
    architecture = "mips";
    address_bits = 64;
    aliases = ["64", "abi64"];
    llvm_calling_convention = "";
    gcc_calling_attribute = "";
    # The C types, for $::meta::abi_type and the format checkers.
    type.char = "i8";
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
    # The n64 object class is defined on 64-bit FPRs. As in GCC, a 128-bit
    # integer has 16-byte alignment.
    features = ["fp64"];
    natural_alignment_limit = 16;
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
    call_clobbers = [
        "at", "v0", "v1", "a0", "a1", "a2", "a3",
        "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
        "t8", "t9", "k0", "k1", "ra", "hi", "lo", "hi1", "lo1", "sa",
        "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7",
        "f8", "f9", "f10", "f11", "f12", "f13", "f14", "f15",
        "f16", "f17", "f18", "f19", "f20", "f21", "f22", "f23",
        "memory"
    ];

    # Soft-float long double returns in the general registers numbered
    # like the two floating result registers, with a base of v0.
    bank "quad-result" {
        class = "integer";
        register_bits = 64;
        results = ["v0", "a0"];
    }

    # t0-t3 are the architectural registers 8-11, which n64 names a4-a7.
    bank "integer" {
        class = "integer";
        cursor = "argument";
        register_bits = 64;
        arguments = ["a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3"];
        results = ["v0", "v1"];
    }

    bank "floating" {
        class = "floating";
        cursor = "argument";
        register_bits = 64;
        arguments = [
            "f12", "f13", "f14", "f15", "f16", "f17", "f18", "f19"
        ];
        results = ["f0", "f2"];
    }

    variadic_state "arg_area" {
        type = "void*";
        kind = "cursor_address";
        cursor = "argument";
        base = -64;
        stride = 8;
        llvm_va_list_offset = 0;
    }

    # What C passes for a va_list: the address of the next argument slot.
    variadic_state "va_list" {
        type = "void*";
        kind = "cursor_address";
        cursor = "argument";
        base = -64;
        stride = 8;
        llvm_va_list_offset = 0;
    }

    variadic_state "overflow_arg_area" {
        type = "void*";
        kind = "stack_address";
    }

    variadic_state "gp_arg_area" {
        type = "u64*";
        kind = "cursor_address";
        cursor = "argument";
        base = -64;
        stride = 8;
    }

    rule "zero" {
        match = ["zero"];
        action = "ignore";
        requires_features = ["mips3"];
    }

    # Integers narrower than 32 bits are promoted by type, 32-bit ones with
    # their sign.
    rule "integer-narrow" {
        match = ["integer"];
        action = "direct";
        bank = "integer";
        min_bits = 1;
        max_bits = 31;
        carrier_bits = 64;
        promotion = "type";
        requires_features = ["mips3"];
    }

    rule "integer-word" {
        match = ["integer"];
        action = "direct";
        bank = "integer";
        min_bits = 32;
        max_bits = 32;
        carrier_bits = 64;
        promotion = "sign";
        requires_features = ["mips3"];
    }

    rule "integer-small" {
        match = ["integer", "pointer"];
        action = "direct";
        bank = "integer";
        min_bits = 1;
        max_bits = 64;
        carrier_bits = 64;
        requires_features = ["mips3"];
    }

    # As GCC aligns a 16-byte-aligned argument, __int128 starts at an even
    # register and an even stack slot.
    rule "integer-wide" {
        match = ["integer"];
        action = "split";
        bank = "integer";
        min_bits = 65;
        max_bits = 128;
        unit_bits = 64;
        carrier_bits = 64;
        cursor_alignment = 2;
        stack_alignment = 16;
        requires_features = ["mips3"];
    }

    rule "variadic-floating" {
        match = ["floating"];
        action = "split";
        bank = "integer";
        min_bits = 32;
        max_bits = 64;
        unit_bits = 64;
        carrier_bits = 64;
        requires_features = ["mips3"];
        applies_to = ["variadic_arguments"];
    }

    # Only the double members of a structure argument take floating-point
    # registers, so a single-precision member is integer data.
    rule "member-single" {
        match = ["floating"];
        action = "coerce";
        bank = "integer";
        max_bits = 32;
        unit_bits = 64;
        members = "only";
        applies_to = ["fixed_arguments"];
        requires_features = ["mips3"];
    }

    rule "floating32" {
        match = ["floating"];
        action = "direct";
        bank = "floating";
        min_bits = 32;
        max_bits = 32;
        requires_features = ["mips3", "hard-float"];
    }

    rule "floating64" {
        match = ["floating"];
        action = "direct";
        bank = "floating";
        min_bits = 64;
        max_bits = 64;
        requires_features = ["mips3", "hard-float"];
        forbids_features = ["single-float"];
    }

    # A stack slot is eight bytes, but a single occupies its first
    # four bytes even on a big-endian target.
    rule "floating-soft" {
        match = ["floating"];
        action = "direct";
        bank = "integer";
        min_bits = 32;
        max_bits = 64;
        requires_features = ["mips3"];
    }

    rule "floating-soft-quad-result" {
        match = ["floating"];
        action = "split";
        bank = "quad-result";
        min_bits = 128;
        max_bits = 128;
        unit_bits = 64;
        applies_to = ["results"];
        requires_features = ["mips3"];
        forbids_features = ["hard-float"];
    }

    rule "floating-soft-quad-argument" {
        match = ["floating"];
        applies_to = ["arguments"];
        action = "split";
        bank = "integer";
        min_bits = 128;
        max_bits = 128;
        unit_bits = 64;
        carrier_bits = 64;
        cursor_alignment = 2;
        stack_alignment = 16;
        requires_features = ["mips3"];
        forbids_features = ["hard-float"];
    }

    # As GCC passes them, a named structure argument of any size travels in
    # 64-bit chunks in the remaining argument registers and then on the
    # stack: a chunk that holds a double member in a floating-point register,
    # any other chunk, padding too, in a general register. A member that is
    # itself a record or an array is integer data.
    rule "structure-registers" {
        match = ["structure"];
        action = "flatten";
        min_bits = 1;
        unit_bits = 64;
        merge_banks = ["floating", "integer"];
        padding_bank = "integer";
        merge_full_chunk_banks = ["floating"];
        cursor_alignment = "value";
        stack_alignment = "value";
        members = "none";
        applies_to = ["fixed_arguments"];
        requires_features = ["mips3", "hard-float"];
    }

    # A structure of one or two floating members returns them in f0 and
    # f2, one member in each.
    rule "floating-structure-result" {
        match = ["structure"];
        action = "flatten";
        min_bits = 1;
        max_bits = 128;
        max_elements = 2;
        member_banks = ["floating"];
        members = "none";
        applies_to = ["results"];
        requires_features = ["mips3", "hard-float"];
    }

    # Other records, unions, arrays, and unnamed arguments travel as
    # integer data in the same register and stack sequence, or
    # in v0 and v1 as a result through 128 bits.
    rule "aggregate-integer" {
        match = ["pair", "aggregate", "array", "vector"];
        action = "coerce";
        bank = "integer";
        min_bits = 1;
        unit_bits = 64;
        carrier_bits = 64;
        cursor_alignment = "value";
        stack_alignment = "value";
        applies_to = ["arguments"];
        requires_features = ["mips3"];
    }

    # As GCC returns it, an integer vector narrower than a register fills the
    # low bits, like an integer.
    rule "vector-word-result" {
        match = ["vector"];
        element_kinds = ["integer"];
        action = "direct";
        bank = "integer";
        min_bits = 1;
        max_bits = 63;
        applies_to = ["results"];
        requires_features = ["mips3"];
    }

    rule "aggregate-integer-result" {
        match = ["pair", "aggregate", "array", "vector"];
        action = "coerce";
        bank = "integer";
        min_bits = 1;
        max_bits = 128;
        unit_bits = 64;
        carrier_bits = 64;
        applies_to = ["results"];
        requires_features = ["mips3"];
    }

    rule "aggregate-result-memory" {
        match = ["pair", "aggregate", "array", "vector"];
        action = "indirect";
        bank = "integer";
        applies_to = ["results"];
        requires_features = ["mips3"];
    }

    rule "argument-memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
        requires_features = ["mips3"];
    }
}

# The two new ABIs share the slot sequence and record rules. n32 uses
# word pointers (sign-extended like int), and preserves the even FPRs
# starting at f20 instead of all eight from f24.
abi "n32" {
    inherits = "n64";
    aliases = ["abin32"];
    address_bits = 32;
    elf_abi_tag = "n32";
    type.long = "i32";
    type.size_t = "u32";
    type.ptrdiff_t = "i32";
    variadic_va_list_bytes = 4;
    variadic_va_list_alignment = 4;
    call_clobbers = [
        "vf1", "vf2", "vf3", "vf4", "vf5", "vf6", "vf7", "vf8",
        "vf9", "vf10", "vf11", "vf12", "vf13", "vf14", "vf15", "vf16",
        "vf17", "vf18", "vf19", "vf20", "vf21", "vf22", "vf23", "vf24",
        "vf25", "vf26", "vf27", "vf28", "vf29", "vf30", "vf31", "vi1",
        "vi2", "vi3", "vi4", "vi5", "vi6", "vi7", "vi8", "vi9",
        "vi10", "vi11", "vi12", "vi13", "vi14", "vi15",
        "at", "v0", "v1", "a0", "a1", "a2", "a3",
        "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
        "t8", "t9", "k0", "k1", "ra", "hi", "lo", "hi1", "lo1", "sa",
        "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7",
        "f8", "f9", "f10", "f11", "f12", "f13", "f14", "f15",
        "f16", "f17", "f18", "f19", "f21", "f23", "f25", "f27", "f29", "f31",
        "memory"
    ];
    # GCC stores the low word of an eight-byte stack slot. In a
    # register it sign-extends the word, even for unsigned int.
    remove rule "integer-narrow";
    rule "integer-word" {
        match = ["integer", "pointer"];
        action = "direct";
        bank = "integer";
        min_bits = 1;
        max_bits = 32;
        carrier_bits = 32;
        promotion = "type";
        extension = "sign";
        stack_low_bytes = true;
        requires_features = ["mips3"];
    }

    # A vector of one float is passed in the low word of a GPR
    # and at the start of a stack slot, like a software float.
    rule "single-vector" {
        before = "aggregate-integer";
        match = ["vector"];
        element_kinds = ["floating"];
        action = "direct";
        bank = "integer";
        min_bits = 32;
        max_bits = 32;
        requires_features = ["mips3"];
    }

    # A soft-float result with one or two floating fields uses v0
    # and a0, one field in the low bits of each register.
    rule "soft-member-result" {
        before = "floating-soft";
        match = ["floating"];
        action = "direct";
        bank = "quad-result";
        max_bits = 64;
        members = "only";
        applies_to = ["results"];
        requires_features = ["mips3"];
        forbids_features = ["hard-float"];
    }
    rule "soft-structure-result" {
        before = "aggregate-integer-result";
        match = ["structure"];
        action = "flatten";
        min_bits = 1;
        max_bits = 128;
        max_elements = 2;
        member_banks = ["quad-result"];
        members = "none";
        applies_to = ["results"];
        requires_features = ["mips3"];
        forbids_features = ["hard-float"];
    }

    # A long double field is integer data in a structure argument.
    # As a result the wrapper uses adjacent registers in either bank.
    bank "quad-field" {
        class = "floating";
        register_bits = 64;
        results = ["f0", "f1"];
    }
    rule "quad-field-result" {
        before = "floating-soft-quad-result";
        match = ["floating"];
        min_bits = 128;
        max_bits = 128;
        action = "split";
        bank = "quad-field";
        unit_bits = 64;
        members = "only";
        applies_to = ["results"];
        requires_features = ["mips3", "hard-float"];
        forbids_features = ["single-float"];
    }
    rule "quad-field-integer" {
        before = "floating-soft-quad-result";
        match = ["floating"];
        min_bits = 128;
        max_bits = 128;
        action = "split";
        bank = "integer";
        unit_bits = 64;
        members = "only";
        requires_features = ["mips3"];
    }
    rule "quad-wrapper" {
        before = "floating-structure-result";
        match = ["structure"];
        min_bits = 128;
        max_bits = 128;
        max_elements = 1;
        action = "flatten";
        member_banks = ["quad-field"];
        members = "none";
        applies_to = ["results"];
        requires_features = ["mips3", "hard-float"];
    }

    # Named long doubles use an aligned pair of floating registers.
    # Only the result bank skips the odd register.
    rule "floating-quad" {
        before = "argument-memory";
        match = ["floating"];
        action = "split";
        bank = "floating";
        applies_to = ["fixed_arguments", "results"];
        min_bits = 128;
        max_bits = 128;
        unit_bits = 64;
        cursor_alignment = 2;
        stack_alignment = 16;
        requires_features = ["mips3", "hard-float"];
        forbids_features = ["single-float"];
    }
    rule "variadic-quad" {
        before = "argument-memory";
        match = ["floating"];
        action = "split";
        bank = "integer";
        applies_to = ["variadic_arguments"];
        min_bits = 128;
        max_bits = 128;
        unit_bits = 64;
        cursor_alignment = 2;
        stack_alignment = 16;
        requires_features = ["mips3", "hard-float"];
    }
}

# MIPS EABI32 keeps integer and floating argument allocation independent.
# This is the ABI used by the PSPDEV Allegrex toolchain.  Feature-dependent
# rules also describe ordinary double-float EABI targets without giving the
# common ABI interpreter any CPU or platform names.  A variadic definition
# stores its unnamed integer argument registers directly below the stack
# arguments, as GCC does: arg_area is GCC's va_list without double-precision
# floating registers, and the five states overflow_arg_area, gpr_top,
# fpr_top, gpr_offset, and fpr_offset fill GCC's va_list record with them.
abi "eabi32" {
    architecture = "mips";
    address_bits = 32;
    aliases = ["eabi", "eabi-32"];
    llvm_calling_convention = "";
    gcc_calling_attribute = "";
    # The C types, for $::meta::abi_type and the format checkers.
    type.char = "i8";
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
    type.long_double = "f64";
    compilation_selectable = true;
    function_selectable = true;
    features = ["fp32"];
    elf_abi_tag = "eabi32";
    argument_register_failure = "partial";
    result_register_failure = "error";
    stack_layout = "packed";
    writable_stack_arguments = true;
    argument_stack_base = 0;
    stack_alignment = 8;
    stack_slot_bytes = 4;
    return_address_bytes = 0;
    stack_order = ["arguments"];
    variadic_supported = true;
    variadic_home_bank = "integer";
    variadic_home_base = -32;
    variadic_home_stride = 4;
    variadic_save_banks = ["floating-varargs"];
    variadic_save_alignment = 8;
    variadic_va_list_bytes = 4;
    variadic_va_list_alignment = 4;
    call_clobbers = [
        "vf1", "vf2", "vf3", "vf4", "vf5", "vf6", "vf7", "vf8",
        "vf9", "vf10", "vf11", "vf12", "vf13", "vf14", "vf15", "vf16",
        "vf17", "vf18", "vf19", "vf20", "vf21", "vf22", "vf23", "vf24",
        "vf25", "vf26", "vf27", "vf28", "vf29", "vf30", "vf31", "vi1",
        "vi2", "vi3", "vi4", "vi5", "vi6", "vi7", "vi8", "vi9",
        "vi10", "vi11", "vi12", "vi13", "vi14", "vi15",
        "vfpu0", "vfpu1", "vfpu2", "vfpu3", "vfpu4", "vfpu5", "vfpu6", "vfpu7", "flags",
        "at", "v0", "v1", "a0", "a1", "a2", "a3",
        "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
        "t8", "t9", "k0", "k1", "ra", "hi", "lo", "hi1", "lo1", "sa",
        "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7",
        "f8", "f9", "f10", "f11", "f12", "f13", "f14", "f15",
        "f16", "f17", "f18", "f19", "memory"
    ];

    # A 128-bit integer travels like a 64-bit one, in an aligned group of
    # registers, and returns in v0, v1, a0, and a1.
    bank "integer" {
        class = "integer";
        cursor = "integer";
        register_bits = 32;
        arguments = ["a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3"];
        results = ["v0", "v1", "a0", "a1"];
    }

    bank "floating32" {
        class = "floating";
        cursor = "floating";
        register_bits = 32;
        arguments = [
            "f12", "f13", "f14", "f15", "f16", "f17", "f18", "f19"
        ];
        results = ["f0"];
    }

    # Direct doubles consume two 32-bit FPR slots. Repeated entries align
    # physical pair starts with the shared floating cursor.
    bank "floating64" {
        class = "floating";
        cursor = "floating";
        register_bits = 64;
        arguments = [
            "f12", "f12", "f14", "f14", "f16", "f16", "f18", "f18"
        ];
        results = ["f0"];
    }

    # The doubles a variadic definition saves for fpr_top: no rule passes
    # values in this bank.
    bank "floating-varargs" {
        class = "floating";
        cursor = "floating";
        register_bits = 64;
        arguments = ["f12", "f14", "f16", "f18"];
    }

    variadic_state "arg_area" {
        type = "void*";
        kind = "cursor_address";
        cursor = "integer";
        base = -32;
        stride = 4;
        llvm_va_list_offset = 0;
    }

    variadic_state "overflow_arg_area" {
        type = "void*";
        kind = "stack_address";
    }

    variadic_state "gpr_top" {
        type = "void*";
        kind = "cursor_address";
    }

    variadic_state "fpr_top" {
        type = "void*";
        kind = "register_save_address";
        base = 32;
    }

    variadic_state "va_list" {
        type = "void*";
        kind = "record_address";
        requires_features = ["hard-float"];
        forbids_features = ["single-float"];
        fields = ["overflow_arg_area", "gpr_top", "fpr_top", "gpr_offset", "fpr_offset"];
    }

    variadic_state "va_list" {
        type = "void*";
        kind = "cursor_address";
        forbids_features = ["hard-float"];
        cursor = "integer";
        base = -32;
        stride = 4;
        llvm_va_list_offset = 0;
    }

    variadic_state "va_list" {
        type = "void*";
        kind = "cursor_address";
        requires_features = ["hard-float", "single-float"];
        cursor = "integer";
        base = -32;
        stride = 4;
        llvm_va_list_offset = 0;
    }

    variadic_state "gpr_offset" {
        type = "u8";
        kind = "cursor_offset";
        cursor = "integer";
        base = 32;
        stride = -4;
        limit = 8;
    }

    variadic_state "fpr_offset" {
        type = "u8";
        kind = "cursor_offset";
        cursor = "floating";
        base = 32;
        stride = -4;
        limit = 8;
    }

    rule "zero" {
        match = ["zero"];
        action = "ignore";
    }

    rule "integer-small" {
        match = ["integer", "pointer"];
        action = "direct";
        bank = "integer";
        min_bits = 1;
        max_bits = 32;
        carrier_bits = 32;
        promotion = "type";
    }

    rule "integer-wide-argument" {
        match = ["integer"];
        action = "split";
        bank = "integer";
        min_bits = 33;
        max_bits = 128;
        unit_bits = 32;
        cursor_alignment = 2;
        stack_alignment = 8;
        applies_to = ["arguments"];
    }

    rule "integer-wide-result" {
        match = ["integer"];
        action = "split";
        bank = "integer";
        min_bits = 33;
        max_bits = 128;
        unit_bits = 32;
        applies_to = ["results"];
    }

    # A single-precision FPU with odd single-precision registers passes
    # singles in consecutive registers. Other FPUs pass each in the even
    # register of a pair, as GCC does for an FPU with doubles.
    rule "floating32" {
        match = ["floating"];
        action = "direct";
        bank = "floating32";
        min_bits = 32;
        max_bits = 32;
        requires_features = ["hard-float", "single-float", "odd-spreg"];
    }

    rule "floating32-pair" {
        match = ["floating"];
        action = "direct";
        bank = "floating32";
        min_bits = 32;
        max_bits = 32;
        cursor_alignment = 2;
        cursor_advance = 2;
        requires_features = ["hard-float"];
    }

    rule "floating64" {
        match = ["floating"];
        action = "direct";
        bank = "floating64";
        min_bits = 64;
        max_bits = 64;
        cursor_alignment = 2;
        cursor_advance = 2;
        requires_features = ["hard-float"];
        forbids_features = ["single-float"];
    }

    rule "floating32-integer-argument" {
        match = ["floating"];
        action = "split";
        bank = "integer";
        min_bits = 32;
        max_bits = 32;
        unit_bits = 32;
        applies_to = ["arguments"];
    }

    rule "floating64-integer-argument" {
        match = ["floating"];
        action = "split";
        bank = "integer";
        min_bits = 64;
        max_bits = 64;
        unit_bits = 32;
        cursor_alignment = 2;
        stack_alignment = 8;
        applies_to = ["arguments"];
    }

    rule "floating-integer-result" {
        match = ["floating"];
        action = "split";
        bank = "integer";
        min_bits = 32;
        max_bits = 64;
        unit_bits = 32;
        applies_to = ["results"];
    }

    # As in GCC, a structure around one floating value, or an array of one,
    # travels like that value, and a record of eight bytes with their alignment
    # like an i64.
    rule "floating32-member" {
        match = ["structure", "array"];
        action = "flatten";
        min_bits = 32;
        max_bits = 32;
        max_elements = 1;
        uniform_members = true;
        max_members = 1;
        member_banks = ["floating32"];
        requires_features = ["hard-float", "single-float", "odd-spreg"];
    }

    rule "floating32-member-pair" {
        match = ["structure", "array"];
        action = "flatten";
        min_bits = 32;
        max_bits = 32;
        max_elements = 1;
        uniform_members = true;
        max_members = 1;
        member_banks = ["floating32"];
        cursor_alignment = 2;
        cursor_advance = 2;
        requires_features = ["hard-float"];
    }

    rule "floating64-member" {
        match = ["structure", "array"];
        action = "flatten";
        min_bits = 64;
        max_bits = 64;
        max_elements = 1;
        uniform_members = true;
        max_members = 1;
        member_banks = ["floating64"];
        cursor_alignment = 2;
        cursor_advance = 2;
        requires_features = ["hard-float"];
    }

    rule "doubleword-record-argument" {
        match = ["aggregate"];
        action = "coerce";
        bank = "integer";
        min_bits = 64;
        max_bits = 64;
        min_alignment = 8;
        unit_bits = 32;
        cursor_alignment = 2;
        stack_alignment = 8;
        applies_to = ["arguments"];
    }

    # As GCC passes it, an integer vector of eight bytes travels like an
    # integer; other vectors travel like records of their size.
    rule "vector-pair-argument" {
        match = ["vector"];
        element_kinds = ["integer"];
        action = "coerce";
        bank = "integer";
        min_bits = 33;
        max_bits = 64;
        unit_bits = 32;
        cursor_alignment = 2;
        stack_alignment = 8;
        applies_to = ["arguments"];
    }

    rule "small-aggregate-argument" {
        stack_low_bytes = true;
        match = ["pair", "aggregate", "array", "vector"];
        action = "coerce";
        bank = "integer";
        min_bits = 1;
        max_bits = 32;
        unit_bits = 32;
        applies_to = ["arguments"];
    }

    # As in GCC's EABI, the callee copies a named argument passed by
    # reference, so the caller may pass the address of the argument's own
    # object; an unnamed one is the caller's copy.
    rule "aggregate-argument-reference" {
        match = ["pair", "aggregate", "array", "vector"];
        action = "indirect";
        bank = "integer";
        min_bits = 33;
        copy = "callee";
        applies_to = ["fixed_arguments"];
    }

    rule "aggregate-variadic-reference" {
        match = ["pair", "aggregate", "array", "vector"];
        action = "indirect";
        bank = "integer";
        min_bits = 33;
        applies_to = ["variadic_arguments"];
    }

    rule "small-aggregate-result" {
        match = ["pair", "aggregate", "array", "vector"];
        action = "coerce";
        bank = "integer";
        min_bits = 1;
        max_bits = 64;
        unit_bits = 32;
        short_unit_first = true;
        applies_to = ["results"];
    }

    rule "aggregate-result-memory" {
        match = ["pair", "aggregate", "array", "vector"];
        action = "indirect";
        bank = "integer";
        min_bits = 65;
        applies_to = ["results"];
    }

    rule "argument-memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}

# CPUs. An instruction that no entry of a chain describes has the target's
# default costs, which cc --print-costs shows. The isa- entries hold an ISA
# level's instructions and pipeline interlocks without an FPU, and the fpu-
# entries an FPU; the ISA names and CPUs combine them. A CPU without costs
# of its own names the entry it takes them from. An errata- entry enables
# the workaround for a CPU's errata, which the CPU and its other spellings
# inherit.

cpu "rsp" {
    architecture = "mips";
    features = ["mips1", "soft-float", "rsp", "load-interlocks",
                "fpu-transfer-interlocks", "unaligned-access"];
    issue_width = 2;
    in_order = true;
    function_alignment = 8;
    schedule = ["pipe.alu=1", "pipe.branch=1", "pipe.memory=1", "pipe.sync=1",
                "pipe.lzc=1", "pipe.eret=1", "pipe.sa=1", "pipe.cop0=1",
                "pipe.cop1=1", "pipe.cop2=2", "pipe.move1=1", "pipe.move2=1",
                "pipe.mac0=1", "pipe.mac1=1", "pipe.wide=1",
                "pair.branch.branch=0", "pair.branch.eret=0",
                "pair.cop1.move1=1", "pair.cop2.move2=1", "pair.wide.alu=1",
                "pair.wide.lzc=1", "pair.wide.mac1=1",
                "pair.lockstep=1", "pair.branch-last=1", "store.load-distance=2",
                "store.cop-moves=1", "taken.delay=1", "taken.pair-align=3"];
    instruction "lb" { latency = 3; }
    instruction "lbu" { latency = 3; }
    instruction "lh" { latency = 3; }
    instruction "lhu" { latency = 3; }
    instruction "lw" { latency = 3; }
    memory "imem" { size = 4096; holds = ["code"]; }
    memory "dmem" { size = 4096; holds = ["data"]; }
    operand_names = [
        "rspcp0.sp.mem_addr=0", "rspcp0.sp_mem_addr=0",
        "rspcp0.sp.dram_addr=1", "rspcp0.sp_dram_addr=1",
        "rspcp0.sp.rd_len=2", "rspcp0.sp_rd_len=2",
        "rspcp0.sp.wr_len=3", "rspcp0.sp_wr_len=3",
        "rspcp0.sp.status=4", "rspcp0.sp_status=4",
        "rspcp0.sp.dma_full=5", "rspcp0.sp_dma_full=5",
        "rspcp0.sp.dma_busy=6", "rspcp0.sp_dma_busy=6",
        "rspcp0.sp.semaphore=7", "rspcp0.sp_semaphore=7",
        "rspcp0.dpc.start=8", "rspcp0.dpc_start=8",
        "rspcp0.dpc.end=9", "rspcp0.dpc_end=9",
        "rspcp0.dpc.current=10", "rspcp0.dpc_current=10",
        "rspcp0.dpc.status=11", "rspcp0.dpc_status=11",
        "rspcp0.dpc.clock=12", "rspcp0.dpc_clock=12",
        "rspcp0.dpc.bufbusy=13", "rspcp0.dpc_bufbusy=13",
        "rspcp0.dpc.pipebusy=14", "rspcp0.dpc_pipebusy=14",
        "rspcp0.dpc.tmem=15", "rspcp0.dpc_tmem=15",
        "rspflag.vco=0", "rspflag.vcc=1", "rspflag.vce=2"
    ];
    instruction "mfc0" { latency = 3; }
    instruction "mfc2" { latency = 3; }
    instruction "cfc2" { latency = 3; }
    instruction "mtc2" { latency = 4; }
    instruction "vmulf" { latency = 4; }
    instruction "vmulu" { latency = 4; }
    instruction "vrndp" { latency = 4; }
    instruction "vmulq" { latency = 4; }
    instruction "vmudl" { latency = 4; }
    instruction "vmudm" { latency = 4; }
    instruction "vmudn" { latency = 4; }
    instruction "vmudh" { latency = 4; }
    instruction "vmacf" { latency = 4; }
    instruction "vmacu" { latency = 4; }
    instruction "vrndn" { latency = 4; }
    instruction "vmacq" { latency = 4; }
    instruction "vmadl" { latency = 4; }
    instruction "vmadm" { latency = 4; }
    instruction "vmadn" { latency = 4; }
    instruction "vmadh" { latency = 4; }
    instruction "vadd" { latency = 4; }
    instruction "vsub" { latency = 4; }
    instruction "vabs" { latency = 4; }
    instruction "vaddc" { latency = 4; }
    instruction "vsubc" { latency = 4; }
    instruction "vsar" { latency = 4; }
    instruction "vlt" { latency = 4; }
    instruction "veq" { latency = 4; }
    instruction "vne" { latency = 4; }
    instruction "vge" { latency = 4; }
    instruction "vcl" { latency = 4; }
    instruction "vch" { latency = 4; }
    instruction "vcr" { latency = 4; }
    instruction "vmrg" { latency = 4; }
    instruction "vand" { latency = 4; }
    instruction "vnand" { latency = 4; }
    instruction "vor" { latency = 4; }
    instruction "vnor" { latency = 4; }
    instruction "vxor" { latency = 4; }
    instruction "vnxor" { latency = 4; }
    instruction "vrcp" { latency = 4; }
    instruction "vrcpl" { latency = 4; }
    instruction "vrcph" { latency = 4; }
    instruction "vmov" { latency = 4; }
    instruction "vrsq" { latency = 4; }
    instruction "vrsql" { latency = 4; }
    instruction "vrsqh" { latency = 4; }
    instruction "lbv" { latency = 4; }
    instruction "lsv" { latency = 4; }
    instruction "llv" { latency = 4; }
    instruction "ldv" { latency = 4; }
    instruction "lqv" { latency = 4; }
    instruction "lrv" { latency = 4; }
    instruction "lpv" { latency = 4; }
    instruction "luv" { latency = 4; }
    instruction "lhv" { latency = 4; }
    instruction "lfv" { latency = 4; }
    instruction "ltv" { latency = 4; }
}

# ISA levels. Without published timing, loads of MIPS I, MIPS II, and
# MIPS32 CPUs are scheduled as four-cycle operations.
cpu "isa-mips1" {
    architecture = "mips";
    features = ["mips1"];
    instruction "lb" { latency = 4; }
    instruction "lbu" { latency = 4; }
    instruction "lh" { latency = 4; }
    instruction "lhu" { latency = 4; }
    instruction "lw" { latency = 4; }
    instruction "lwl" { latency = 4; }
    instruction "lwr" { latency = 4; }
    instruction "lwc1" { latency = 4; }
    instruction "ldc1" { latency = 4; }
    instruction "ll" { latency = 4; }
}

cpu "isa-mips2" {
    architecture = "mips";
    inherits = "isa-mips1";
    features = ["mips2", "llsc", "branch-likely", "load-interlocks"];
}

# MIPS III/IV long-format operations name an even/odd FPR pair in FR=0.
# Legacy implementations can trap on a long operand or result even within
# the signed 64-bit range. Use the common hardware range unless specified.
cpu "isa-mips3" {
    architecture = "mips";
    features = ["mips3", "paired-long-conversion", "limited-long-conversion",
                "llsc", "branch-likely", "load-interlocks"];
}

cpu "isa-mips4" {
    architecture = "mips";
    features = ["mips4", "paired-long-conversion", "limited-long-conversion",
                "llsc", "branch-likely", "cond-move", "load-interlocks",
                "fpu-transfer-interlocks", "fpu-compare-interlocks"];
}

cpu "isa-mips5" {
    architecture = "mips";
    features = ["mips5", "llsc", "branch-likely", "cond-move",
                "load-interlocks", "fpu-transfer-interlocks",
                "fpu-compare-interlocks"];
}

cpu "isa-mips32" {
    architecture = "mips";
    inherits = "isa-mips2";
    features = ["mips32", "llsc", "branch-likely", "cond-move",
                "load-interlocks", "fpu-transfer-interlocks",
                "fpu-compare-interlocks", "hilo-interlocks"];
}

cpu "isa-mips32r2" {
    architecture = "mips";
    inherits = "isa-mips32";
    features = ["mips32r2", "llsc", "branch-likely", "cond-move", "rotate",
                "load-interlocks", "fpu-transfer-interlocks",
                "fpu-compare-interlocks", "hilo-interlocks"];
}

cpu "isa-mips64" {
    architecture = "mips";
    features = ["mips64", "llsc", "branch-likely", "cond-move",
                "load-interlocks", "fpu-transfer-interlocks",
                "fpu-compare-interlocks", "hilo-interlocks"];
}

cpu "isa-mips64r2" {
    architecture = "mips";
    features = ["mips64r2", "llsc", "branch-likely", "cond-move", "rotate",
                "load-interlocks", "fpu-transfer-interlocks",
                "fpu-compare-interlocks", "hilo-interlocks"];
}

# Release 6 has no branch-likely, conditional-move, HI/LO, or unaligned
# word instructions and handles misaligned ordinary accesses; its FPU has
# only 64-bit registers and the IEEE 754-2008 NaN encoding.
cpu "isa-mips32r6" {
    architecture = "mips";
    inherits = "isa-mips32r2";
    features = ["mips32r6", "abs2008", "llsc", "rotate", "unaligned-access",
                "load-interlocks", "fpu-transfer-interlocks",
                "fpu-compare-interlocks", "hilo-interlocks"];
}

cpu "isa-mips64r6" {
    architecture = "mips";
    features = ["mips64r6", "abs2008", "llsc", "rotate", "unaligned-access",
                "load-interlocks", "fpu-transfer-interlocks",
                "fpu-compare-interlocks", "hilo-interlocks"];
}

# FPUs.
cpu "fpu-none" {
    architecture = "mips";
    features = ["soft-float"];
}

cpu "fpu-fp32" {
    architecture = "mips";
    features = ["hard-float", "fp32"];
}

cpu "fpu-fp64" {
    architecture = "mips";
    features = ["hard-float", "fp64"];
}

cpu "fpu-single" {
    architecture = "mips";
    features = ["hard-float", "fp32", "single-float"];
}

cpu "fpu-odd-spreg" {
    architecture = "mips";
    features = ["odd-spreg"];
}

# Errata. The R4000 may misexecute an extended or variable shift while a
# multiply is in flight or right after a divide starts, and a divide in a
# branch delay slot; the R4400 the shift after a divide. LL/SC sequences
# need a branch-likely retry on R10000s before revision 3.0, and a SYNC
# before each LL and at each exit from the sequence on Loongson 3 systems.
cpu "errata-r4000" {
    architecture = "mips";
    features = ["fix-r4000"];
}

cpu "errata-r4400" {
    architecture = "mips";
    features = ["fix-r4400"];
}

cpu "errata-r10000" {
    architecture = "mips";
    features = ["fix-r10000"];
}

cpu "errata-loongson3-llsc" {
    architecture = "mips";
    features = ["fix-loongson3-llsc"];
}

# Instruction set extensions combined with the ISA and FPU of each CPU.
cpu "extension-vr41-macc" {
    architecture = "mips";
    features = ["vr41-macc"];
}

cpu "extension-vr4181-madd" {
    architecture = "mips";
    features = ["vr4181-madd"];
}

cpu "extension-loongson-fma" {
    architecture = "mips";
    features = ["loongson-fma"];
}

cpu "extension-mcu" {
    architecture = "mips";
    features = ["mcu"];
}

cpu "extension-dsp" {
    architecture = "mips";
    features = ["dsp"];
}

cpu "extension-dsp-mt" {
    architecture = "mips";
    features = ["dsp", "mt"];
}

cpu "extension-dspr2" {
    architecture = "mips";
    features = ["dspr2"];
}

cpu "extension-dspr2-mt" {
    architecture = "mips";
    features = ["dspr2", "mt"];
}

cpu "extension-dsp64" {
    architecture = "mips";
    features = ["dsp64"];
}

cpu "extension-octeon" {
    architecture = "mips";
    features = ["octeon"];
}

cpu "extension-octeon-plus" {
    architecture = "mips";
    features = ["octeon-plus"];
}

cpu "extension-octeon2" {
    architecture = "mips";
    features = ["octeon2"];
}

cpu "extension-crc-ginv" {
    architecture = "mips";
    features = ["crc", "ginv"];
}

# ISA names.
cpu "mips1" {
    architecture = "mips";
    inherits = ["isa-mips1", "fpu-fp32"];
}

cpu "generic" {
    architecture = "mips";
    inherits = "mips1";
}

cpu "mips2" {
    architecture = "mips";
    inherits = ["isa-mips2", "fpu-fp32"];
}

cpu "mips3" {
    architecture = "mips";
    inherits = ["isa-mips3", "fpu-fp32"];
}

cpu "mips4" {
    architecture = "mips";
    inherits = ["isa-mips4", "fpu-fp64"];
}

cpu "mips5" {
    architecture = "mips";
    inherits = ["isa-mips5", "fpu-fp64"];
}

cpu "mips32" {
    architecture = "mips";
    inherits = ["isa-mips32", "fpu-fp32", "fpu-odd-spreg"];
}

cpu "mips32r2" {
    architecture = "mips";
    inherits = ["isa-mips32r2", "fpu-fp32", "fpu-odd-spreg"];
}

cpu "mips32r3" {
    architecture = "mips";
    inherits = "mips32r2";
}

cpu "isa-release5" {
    architecture = "mips";
    features = ["mips-release5"];
}

cpu "mips32r5" {
    architecture = "mips";
    inherits = ["mips32r2", "isa-release5"];
}

cpu "mips64" {
    architecture = "mips";
    inherits = ["isa-mips64", "fpu-fp64", "fpu-odd-spreg"];
}

cpu "mips64r2" {
    architecture = "mips";
    inherits = ["isa-mips64r2", "fpu-fp64", "fpu-odd-spreg"];
}

cpu "mips64r3" {
    architecture = "mips";
    inherits = "mips64r2";
}

cpu "mips64r5" {
    architecture = "mips";
    inherits = ["mips64r2", "isa-release5"];
}

# MIPS I6500-F Data Sheet 1.10, tables 3 and 4. The I6500 has the I6400's
# pipeline. Divisions add two quotient bits per cycle to the five cycles
# listed for them, as the radix-4 divider works.
cpu "pipeline-i6400" {
    architecture = "mips";
    issue_width = 2;
    instruction "lb" { latency = 3; }
    instruction "lbu" { latency = 3; }
    instruction "lh" { latency = 3; }
    instruction "lhu" { latency = 3; }
    instruction "lw" { latency = 3; }
    instruction "lwu" { latency = 3; }
    instruction "ld" { latency = 3; }
    instruction "ll" { latency = 3; }
    instruction "lld" { latency = 3; }
    instruction "lwpc" { latency = 3; }
    instruction "lwupc" { latency = 3; }
    instruction "ldpc" { latency = 3; }
    instruction "lwc1" { latency = 3; }
    instruction "ldc1" { latency = 3; }
    instruction "mul" { latency = 4; }
    instruction "mulu" { latency = 4; }
    instruction "muh" { latency = 4; }
    instruction "muhu" { latency = 4; }
    instruction "dmul" { latency = 4; }
    instruction "dmulu" { latency = 4; }
    instruction "dmuh" { latency = 4; }
    instruction "dmuhu" { latency = 4; }
    instruction "div" { latency = 21; issue = 21; }
    instruction "divu" { latency = 21; issue = 21; }
    instruction "mod" { latency = 21; issue = 21; }
    instruction "modu" { latency = 21; issue = 21; }
    instruction "ddiv" { latency = 37; issue = 37; }
    instruction "ddivu" { latency = 37; issue = 37; }
    instruction "dmod" { latency = 37; issue = 37; }
    instruction "dmodu" { latency = 37; issue = 37; }
    instruction "add.s" { latency = 4; }
    instruction "add.d" { latency = 4; }
    instruction "sub.s" { latency = 4; }
    instruction "sub.d" { latency = 4; }
    instruction "rint.s" { latency = 4; }
    instruction "rint.d" { latency = 4; }
    instruction "mul.s" { latency = 5; }
    instruction "mul.d" { latency = 5; }
    instruction "maddf.s" { latency = 8; }
    instruction "maddf.d" { latency = 8; }
    instruction "msubf.s" { latency = 8; }
    instruction "msubf.d" { latency = 8; }
    instruction "div.s" { latency = 17; issue = 17; }
    instruction "sqrt.s" { latency = 17; issue = 17; }
    instruction "div.d" { latency = 32; issue = 32; }
    instruction "sqrt.d" { latency = 32; issue = 32; }
    instruction "cmp.un.s" { latency = 2; }
    instruction "cmp.un.d" { latency = 2; }
    instruction "cmp.eq.s" { latency = 2; }
    instruction "cmp.eq.d" { latency = 2; }
    instruction "cmp.lt.s" { latency = 2; }
    instruction "cmp.lt.d" { latency = 2; }
    instruction "cmp.slt.s" { latency = 2; }
    instruction "cmp.slt.d" { latency = 2; }
    instruction "cmp.le.s" { latency = 2; }
    instruction "cmp.le.d" { latency = 2; }
    instruction "cmp.sle.s" { latency = 2; }
    instruction "cmp.sle.d" { latency = 2; }
    instruction "min.s" { latency = 2; }
    instruction "min.d" { latency = 2; }
    instruction "max.s" { latency = 2; }
    instruction "max.d" { latency = 2; }
    instruction "mina.s" { latency = 2; }
    instruction "mina.d" { latency = 2; }
    instruction "maxa.s" { latency = 2; }
    instruction "maxa.d" { latency = 2; }
}

cpu "mips32r6" {
    architecture = "mips";
    inherits = ["isa-mips32r6", "fpu-fp64", "fpu-odd-spreg", "pipeline-i6400"];
}

cpu "mips32r6-generic" {
    architecture = "mips";
    inherits = "mips32r6";
}

cpu "mips64r6" {
    architecture = "mips";
    inherits = ["isa-mips64r6", "fpu-fp64", "fpu-odd-spreg", "pipeline-i6400"];
}

# MIPS I. The R3000 with the R3010 FPU.
cpu "r3000" {
    architecture = "mips";
    inherits = "mips1";
    features = ["mips1", "hard-float", "fp32", "load-merge-forwarding"];
    instruction "lb" { latency = 2; }
    instruction "lbu" { latency = 2; }
    instruction "lh" { latency = 2; }
    instruction "lhu" { latency = 2; }
    instruction "lw" { latency = 2; }
    instruction "lwl" { latency = 2; }
    instruction "lwr" { latency = 2; }
    instruction "lwc1" { latency = 2; }
    instruction "mult" { latency = 12; issue = 12; }
    instruction "multu" { latency = 12; issue = 12; }
    instruction "div" { latency = 35; issue = 35; }
    instruction "divu" { latency = 35; issue = 35; }
    instruction "add.s" { latency = 2; }
    instruction "add.d" { latency = 2; }
    instruction "sub.s" { latency = 2; }
    instruction "sub.d" { latency = 2; }
    instruction "mul.s" { latency = 4; }
    instruction "mul.d" { latency = 5; }
    instruction "div.s" { latency = 12; }
    instruction "div.d" { latency = 19; }
    instruction "c.eq.s" { latency = 2; }
    instruction "c.eq.d" { latency = 2; }
    instruction "c.lt.s" { latency = 2; }
    instruction "c.lt.d" { latency = 2; }
    instruction "c.le.s" { latency = 2; }
    instruction "c.le.d" { latency = 2; }
    instruction "c.olt.s" { latency = 2; }
    instruction "c.olt.d" { latency = 2; }
    instruction "c.un.s" { latency = 2; }
    instruction "c.un.d" { latency = 2; }
}

cpu "ps1" {
    architecture = "mips";
    inherits = "r3000";
    features = ["mips1", "soft-float", "load-merge-forwarding", "gte"];
    hazard_stages = ["cp2-write=4"];
    cache "l1i" { level = 1; kind = "instruction"; size = 4096; line = 16; ways = 1; }
    memory "scratchpad" { size = 1024; address = 528482304; holds = ["data"]; }
    # Main RAM occupies the bus. One independent word still suffices
    # between a load and its reader.
    instruction "lb" { latency = 2; issue = 5; }
    instruction "lbu" { latency = 2; issue = 5; }
    instruction "lh" { latency = 2; issue = 5; }
    instruction "lhu" { latency = 2; issue = 5; }
    instruction "lw" { latency = 2; issue = 5; }
    instruction "lwl" { latency = 2; issue = 5; }
    instruction "lwr" { latency = 2; issue = 5; }
    operand_names = [
        "cp2.vxy0=0", "cp2.vz0=1", "cp2.vxy1=2", "cp2.vz1=3",
        "cp2.vxy2=4", "cp2.vz2=5", "cp2.rgbc=6", "cp2.otz=7",
        "cp2.ir0=8", "cp2.ir1=9", "cp2.ir2=10", "cp2.ir3=11",
        "cp2.sxy0=12", "cp2.sxy1=13", "cp2.sxy2=14", "cp2.sxyp=15",
        "cp2.sz0=16", "cp2.sz1=17", "cp2.sz2=18", "cp2.sz3=19",
        "cp2.rgb0=20", "cp2.rgb1=21", "cp2.rgb2=22", "cp2.res1=23",
        "cp2.mac0=24", "cp2.mac1=25", "cp2.mac2=26", "cp2.mac3=27",
        "cp2.irgb=28", "cp2.orgb=29", "cp2.lzcs=30", "cp2.lzcr=31",
        "cp2c.rt11rt12=0", "cp2c.rt13rt21=1", "cp2c.rt22rt23=2", "cp2c.rt31rt32=3",
        "cp2c.rt33=4", "cp2c.trx=5", "cp2c.try=6", "cp2c.trz=7",
        "cp2c.l11l12=8", "cp2c.l13l21=9", "cp2c.l22l23=10", "cp2c.l31l32=11",
        "cp2c.l33=12", "cp2c.rbk=13", "cp2c.gbk=14", "cp2c.bbk=15",
        "cp2c.lr1lr2=16", "cp2c.lr3lg1=17", "cp2c.lg2lg3=18", "cp2c.lb1lb2=19",
        "cp2c.lb3=20", "cp2c.rfc=21", "cp2c.gfc=22", "cp2c.bfc=23",
        "cp2c.ofx=24", "cp2c.ofy=25", "cp2c.h=26", "cp2c.dqa=27",
        "cp2c.dqb=28", "cp2c.zsf3=29", "cp2c.zsf4=30", "cp2c.flag=31"
    ];
    instruction "mfc2" { latency = 2; }
    instruction "cfc2" { latency = 2; }
}

cpu "r2000" {
    architecture = "mips";
    inherits = "r3000";
}

# The Toshiba R3900 (TX39) interlocks loads and has no FPU. The TX39
# architecture manual, section 4.8.3, gives the multiply result latency.
cpu "r3900" {
    architecture = "mips";
    inherits = "isa-mips1";
    features = ["mips1", "soft-float", "load-interlocks", "gpr-mult"];
    instruction "mult" { latency = 2; }
    instruction "multu" { latency = 2; }
    instruction "madd" { latency = 2; }
    instruction "maddu" { latency = 2; }
}

# MIPS II.
cpu "r6000" {
    architecture = "mips";
    inherits = "mips2";
    instruction "mult" { latency = 17; issue = 17; }
    instruction "multu" { latency = 17; issue = 17; }
    instruction "div" { latency = 38; issue = 38; }
    instruction "divu" { latency = 38; issue = 38; }
    instruction "add.s" { latency = 3; }
    instruction "add.d" { latency = 3; }
    instruction "sub.s" { latency = 3; }
    instruction "sub.d" { latency = 3; }
    instruction "mul.s" { latency = 5; }
    instruction "mul.d" { latency = 6; }
    instruction "div.s" { latency = 15; }
    instruction "div.d" { latency = 16; }
    instruction "c.eq.s" { latency = 2; }
    instruction "c.eq.d" { latency = 2; }
    instruction "c.lt.s" { latency = 2; }
    instruction "c.lt.d" { latency = 2; }
    instruction "c.le.s" { latency = 2; }
    instruction "c.le.d" { latency = 2; }
    instruction "c.olt.s" { latency = 2; }
    instruction "c.olt.d" { latency = 2; }
    instruction "c.un.s" { latency = 2; }
    instruction "c.un.d" { latency = 2; }
}

# The PSP's CPU: MIPS II with a single-precision FPU, conditional moves,
# rotates, and interlocked FPU transfers and HI/LO.
cpu "allegrex" {
    operand_names = [
        "vcontrol.pfxs=0", "vcontrol.vfpu_pfxs=0", "vcontrol.pfxt=1",
        "vcontrol.vfpu_pfxt=1", "vcontrol.pfxd=2", "vcontrol.vfpu_pfxd=2",
        "vcontrol.cc=3", "vcontrol.vfpu_cc=3", "vcontrol.inf4=4",
        "vcontrol.vfpu_inf4=4", "vcontrol.rsv5=5", "vcontrol.vfpu_rsv5=5",
        "vcontrol.rsv6=6", "vcontrol.vfpu_rsv6=6", "vcontrol.rev=7",
        "vcontrol.vfpu_rev=7", "vcontrol.rcx0=8", "vcontrol.vfpu_rcx0=8",
        "vcontrol.rcx1=9", "vcontrol.vfpu_rcx1=9", "vcontrol.rcx2=10",
        "vcontrol.vfpu_rcx2=10", "vcontrol.rcx3=11", "vcontrol.vfpu_rcx3=11",
        "vcontrol.rcx4=12", "vcontrol.vfpu_rcx4=12", "vcontrol.rcx5=13",
        "vcontrol.vfpu_rcx5=13", "vcontrol.rcx6=14", "vcontrol.vfpu_rcx6=14",
        "vcontrol.rcx7=15", "vcontrol.vfpu_rcx7=15", "vcond.fl=0",
        "vcond.eq=1", "vcond.lt=2", "vcond.le=3",
        "vcond.tr=4", "vcond.ne=5", "vcond.ge=6",
        "vcond.gt=7", "vcond.ez=8", "vcond.en=9",
        "vcond.ei=10", "vcond.es=11", "vcond.nz=12",
        "vcond.nn=13", "vcond.ni=14", "vcond.ns=15",
        "vconstant.vfpu_huge=1", "vconstant.vfpu_sqrt2=2", "vconstant.vfpu_sqrt1_2=3",
        "vconstant.vfpu_2_sqrtpi=4", "vconstant.vfpu_2_pi=5", "vconstant.vfpu_1_pi=6",
        "vconstant.vfpu_pi_4=7", "vconstant.vfpu_pi_2=8", "vconstant.vfpu_pi=9",
        "vconstant.vfpu_e=10", "vconstant.vfpu_log2e=11", "vconstant.vfpu_log10e=12",
        "vconstant.vfpu_ln2=13", "vconstant.vfpu_ln10=14", "vconstant.vfpu_2pi=15",
        "vconstant.vfpu_pi_6=16", "vconstant.vfpu_log10two=17", "vconstant.vfpu_log2ten=18",
        "vconstant.vfpu_sqrt3_2=19"
    ];
    architecture = "mips";
    inherits = "mips2";
    features = ["mips2", "hard-float", "fp32", "single-float", "odd-spreg",
                "llsc", "branch-likely", "allegrex", "cond-move", "rotate",
                "load-interlocks", "fpu-transfer-interlocks",
                "hilo-interlocks"];
}

# The LSI R4010; its own instructions are not modeled. Costs: those of
# mips2.
cpu "r4010" {
    architecture = "mips";
    inherits = "mips2";
}

# MIPS III. The R4000 and the R4400 share a pipeline and differ in their
# errata.
cpu "pipeline-r4000" {
    architecture = "mips";
    inherits = "mips3";
    instruction "mult" { latency = 10; issue = 10; }
    instruction "multu" { latency = 10; issue = 10; }
    instruction "div" { latency = 69; issue = 69; }
    instruction "divu" { latency = 69; issue = 69; }
}

cpu "r4000" {
    architecture = "mips";
    inherits = ["pipeline-r4000", "errata-r4000"];
}

cpu "r4400" {
    architecture = "mips";
    inherits = ["pipeline-r4000", "errata-r4400"];
}

cpu "r4600" {
    architecture = "mips";
    inherits = "mips3";
    instruction "lb" { latency = 2; }
    instruction "lbu" { latency = 2; }
    instruction "lh" { latency = 2; }
    instruction "lhu" { latency = 2; }
    instruction "lw" { latency = 2; }
    instruction "lwl" { latency = 2; }
    instruction "lwr" { latency = 2; }
    instruction "lwc1" { latency = 2; }
    instruction "mult" { latency = 10; issue = 10; }
    instruction "multu" { latency = 10; issue = 10; }
    instruction "dmult" { latency = 12; issue = 12; }
    instruction "dmultu" { latency = 12; issue = 12; }
    instruction "div" { latency = 42; issue = 42; }
    instruction "divu" { latency = 42; issue = 42; }
    instruction "ddiv" { latency = 74; issue = 74; }
    instruction "ddivu" { latency = 74; issue = 74; }
    instruction "mul.s" { latency = 8; }
    instruction "div.s" { latency = 32; }
    instruction "div.d" { latency = 61; }
    instruction "sqrt.s" { latency = 31; }
    instruction "sqrt.d" { latency = 60; }
}

# The Orion is the R4600.
cpu "orion" {
    architecture = "mips";
    inherits = "r4600";
}

# The IDT R4650 has a single-precision FPU. Costs: those of isa-mips3.
cpu "r4650" {
    architecture = "mips";
    inherits = ["isa-mips3", "fpu-single"];
}

# Costs: those of mips3.
cpu "r4700" {
    architecture = "mips";
    inherits = "mips3";
}

# The NEC VR4100 series has neither an FPU nor LL/SC (the VR4133 has LL/SC,
# which -mllsc enables). Costs: those of mips3.
cpu "vr4100" {
    architecture = "mips";
    inherits = "mips3";
    features = ["mips3", "soft-float", "branch-likely", "load-interlocks"];
}

cpu "vr4111" {
    architecture = "mips";
    inherits = "vr4100";
}

cpu "vr4120" {
    architecture = "mips";
    inherits = ["vr4100", "extension-vr41-macc"];
}

cpu "vr4130" {
    architecture = "mips";
    inherits = ["vr4100", "extension-vr41-macc"];
}

cpu "vr4181" {
    architecture = "mips";
    inherits = ["vr4100", "extension-vr4181-madd"];
}

# The NEC VR4300 of the Nintendo 64. A multicycle operation stalls the
# whole pipeline, so its issue cost equals its latency. The result of a
# load reaches the next instruction one cycle late, through an interlock,
# FPU transfers pass their results to the next instruction, and the
# condition of a compare reaches a branch that reads it one cycle late,
# through an interlock.
cpu "vr4300" {
    architecture = "mips";
    per_site_indirect_prediction = false;
    # NEC U10504EJ7V0UM00, tables 19-1 and 19-2. Use the earliest
    # read in a range unless an explicit distance refines it. The
    # one-word MFC0 gap for Index Load Tag is note beta on p. 622.
    hazard_stages = [
        "mtc0=7", "mfc0=4", "transfer=6", "eret=4", "eret-status=3",
        "tlb-input=5", "tlb-output=8", "probe-mask=3", "probe-hi=5",
        "probe-tlb=4", "probe-index=7", "translate=4", "watch=4",
        "interrupt=3", "usable=2", "store-line=6", "cache-line=3",
        "load-tag=6", "load-ecc=8", "store-tag=7", "hit=8"
    ];
    # NEC VR4300 User's Manual, U10504EJ7V0UM00, 11.2.
    cache "l1i" { level = 1; kind = "instruction"; size = 16384; line = 32; ways = 1; }
    cache "l1d" { level = 1; kind = "data"; size = 8192; line = 16; ways = 1; }
    inherits = "mips3";
    features = ["mips3", "hard-float", "fp32", "paired-long-conversion",
                "long-conversion-55-53", "llsc", "branch-likely",
                "load-interlocks", "fpu-transfer-interlocks", "fpu-compare-interlocks",
                # A quiet NaN operand raises an unimplemented operation.
                "nan-operand-traps"];
    # NEC VR4300 User's Manual, U10504EJ7V0UM00, 4.3, 4.6.5, and 7.5.6.
    instruction "lb" { latency = 2; }
    instruction "lbu" { latency = 2; }
    instruction "lh" { latency = 2; }
    instruction "lhu" { latency = 2; }
    instruction "lw" { latency = 2; }
    instruction "lwu" { latency = 2; }
    instruction "lwl" { latency = 2; }
    instruction "lwr" { latency = 2; }
    instruction "ld" { latency = 2; }
    instruction "ldl" { latency = 2; }
    instruction "ldr" { latency = 2; }
    instruction "ll" { latency = 2; }
    instruction "lld" { latency = 2; }
    instruction "lwc1" { latency = 2; }
    instruction "ldc1" { latency = 2; }
    # A store writes the data cache in the cycle after it reads the tag, so
    # an access right behind it waits (3.2.2 and 4.6.7).
    instruction "sb" { issue = 2; }
    instruction "sh" { issue = 2; }
    instruction "sw" { issue = 2; }
    instruction "swl" { issue = 2; }
    instruction "swr" { issue = 2; }
    instruction "sd" { issue = 2; }
    instruction "sdl" { issue = 2; }
    instruction "sdr" { issue = 2; }
    instruction "sc" { issue = 2; }
    instruction "scd" { issue = 2; }
    instruction "swc1" { issue = 2; }
    instruction "sdc1" { issue = 2; }
    instruction "mult" { latency = 5; issue = 5; }
    instruction "multu" { latency = 5; issue = 5; }
    instruction "dmult" { latency = 8; issue = 8; }
    instruction "dmultu" { latency = 8; issue = 8; }
    instruction "div" { latency = 37; issue = 37; }
    instruction "divu" { latency = 37; issue = 37; }
    instruction "ddiv" { latency = 69; issue = 69; }
    instruction "ddivu" { latency = 69; issue = 69; }
    instruction "add.s" { latency = 3; issue = 3; }
    instruction "add.d" { latency = 3; issue = 3; }
    instruction "sub.s" { latency = 3; issue = 3; }
    instruction "sub.d" { latency = 3; issue = 3; }
    instruction "abs.s" { latency = 3; issue = 3; }
    instruction "abs.d" { latency = 3; issue = 3; }
    instruction "mul.s" { latency = 5; issue = 5; }
    instruction "mul.d" { latency = 8; issue = 8; }
    instruction "div.s" { latency = 29; issue = 29; }
    instruction "sqrt.s" { latency = 29; issue = 29; }
    instruction "div.d" { latency = 58; issue = 58; }
    instruction "sqrt.d" { latency = 58; issue = 58; }
    instruction "cvt.s.d" { latency = 2; issue = 2; }
    instruction "cvt.d.s" { latency = 1; }
    instruction "cvt.s.w" { latency = 5; issue = 5; }
    instruction "cvt.d.w" { latency = 5; issue = 5; }
    instruction "cvt.s.l" { latency = 5; issue = 5; }
    instruction "cvt.d.l" { latency = 5; issue = 5; }
    instruction "trunc.w.s" { latency = 5; issue = 5; }
    instruction "trunc.w.d" { latency = 5; issue = 5; }
    instruction "trunc.l.s" { latency = 5; issue = 5; }
    instruction "trunc.l.d" { latency = 5; issue = 5; }
    instruction "c.eq.s" { latency = 2; }
    instruction "c.eq.d" { latency = 2; }
    instruction "c.lt.s" { latency = 2; }
    instruction "c.lt.d" { latency = 2; }
    instruction "c.le.s" { latency = 2; }
    instruction "c.le.d" { latency = 2; }
    instruction "c.olt.s" { latency = 2; }
    instruction "c.olt.d" { latency = 2; }
    instruction "c.un.s" { latency = 2; }
    instruction "c.un.d" { latency = 2; }
    instruction "c.f.s" { latency = 2; }
    instruction "c.f.d" { latency = 2; }
    instruction "c.ueq.s" { latency = 2; }
    instruction "c.ueq.d" { latency = 2; }
    instruction "c.ult.s" { latency = 2; }
    instruction "c.ult.d" { latency = 2; }
    instruction "c.ole.s" { latency = 2; }
    instruction "c.ole.d" { latency = 2; }
    instruction "c.ule.s" { latency = 2; }
    instruction "c.ule.d" { latency = 2; }
    instruction "c.sf.s" { latency = 2; }
    instruction "c.sf.d" { latency = 2; }
    instruction "c.ngle.s" { latency = 2; }
    instruction "c.ngle.d" { latency = 2; }
    instruction "c.seq.s" { latency = 2; }
    instruction "c.seq.d" { latency = 2; }
    instruction "c.ngl.s" { latency = 2; }
    instruction "c.ngl.d" { latency = 2; }
    instruction "c.nge.s" { latency = 2; }
    instruction "c.nge.d" { latency = 2; }
    instruction "c.ngt.s" { latency = 2; }
    instruction "c.ngt.d" { latency = 2; }
}

# The Loongson 2E and 2F add conditional moves and interlock FPU transfers,
# FPU compares, and HI/LO; MMI is not modeled. Costs: those of mips3.
cpu "loongson2e" {
    architecture = "mips";
    inherits = "mips3";
    features = ["mips3", "hard-float", "fp32", "paired-long-conversion", "limited-long-conversion",
                "llsc", "branch-likely",
                "cond-move", "load-interlocks", "fpu-transfer-interlocks",
                "fpu-compare-interlocks", "hilo-interlocks", "loongson-int"];
}

cpu "loongson2f" {
    architecture = "mips";
    inherits = ["loongson2e", "extension-loongson-fma"];
}

# The R5900 (the PlayStation 2 Emotion Engine) has no LL/SC and no
# doubleword multiply or divide, and it interlocks loads, FPU transfers and
# compares, and HI/LO. A loop of six instructions or fewer may run only once
# or twice unless the branch that ends it has a NOP in its delay slot. Its
# single-precision FPU does not follow IEEE 754 (it has no infinities, NaNs,
# or denormals, and rounds toward zero). Select it with non-ieee-float.
# The EE Core User's Manual, section 2.12, specifies
# the integer multiply pipeline latencies and issue intervals.
cpu "r5900" {
    architecture = "mips";
    # EE Core User's Manual 6.0, 6.1, 6.3.1, and 6.4.
    cache "l1i" { level = 1; kind = "instruction"; size = 16384; line = 64; ways = 2; replacement = "lrf"; }
    cache "l1d" { level = 1; kind = "data"; size = 8192; line = 64; ways = 2; replacement = "lrf"; }
    memory "scratchpad" { size = 16384; holds = ["data"]; }
    inherits = "isa-mips3";
    features = ["mips3", "soft-float", "branch-likely", "cond-move",
                "load-interlocks", "fpu-transfer-interlocks",
                "fpu-compare-interlocks", "hilo-interlocks", "fix-r5900", "r5900-mult", "mmi", "mmi-vectors", "ee-fpu", "vu0", "vu0-vectors"];
    # EE Core User's Manual 6.0, Tables 1-2 and 1-3.
    issue_width = 2;
    in_order = true;
    schedule = ["pipe.alu=3", "pipe.branch=3", "pipe.memory=2", "pipe.sync=2",
                "pipe.lzc=2", "pipe.eret=2", "pipe.sa=1", "pipe.cop0=2",
                "pipe.cop1=1", "pipe.cop2=1", "pipe.move1=2", "pipe.move2=2",
                "pipe.mac0=1", "pipe.mac1=2", "pipe.wide=1",
                "pair.branch.branch=0", "pair.branch.eret=0",
                "pair.cop1.move1=2", "pair.cop2.move2=2", "pair.wide.alu=2",
                "pair.wide.lzc=2", "pair.wide.mac1=2"];
    instruction "bc2f" { latency = 2; issue = 2; }
    instruction "bc2t" { latency = 2; issue = 2; }
    instruction "bc2fl" { latency = 2; issue = 2; }
    instruction "bc2tl" { latency = 2; issue = 2; }
    instruction "vnop" { latency = 4; }
    instruction "sqrt.s" { latency = 8; }
    instruction "div.s" { latency = 8; }
    instruction "rsqrt.s" { latency = 14; }
    instruction "add.s" { latency = 4; }
    instruction "sub.s" { latency = 4; }
    instruction "mul.s" { latency = 4; }
    instruction "adda.s" { latency = 4; }
    instruction "suba.s" { latency = 4; }
    instruction "mula.s" { latency = 4; }
    instruction "madd.s" { latency = 4; }
    instruction "msub.s" { latency = 4; }
    instruction "madda.s" { latency = 4; }
    instruction "msuba.s" { latency = 4; }
    instruction "min.s" { latency = 4; }
    instruction "max.s" { latency = 4; }
    instruction "dmult" { available = false; }
    instruction "dmultu" { available = false; }
    instruction "ddiv" { available = false; }
    instruction "ddivu" { available = false; }
    instruction "mult" { latency = 4; issue = 2; }
    instruction "multu" { latency = 4; issue = 2; }
    instruction "mult1" { latency = 4; issue = 2; }
    instruction "multu1" { latency = 4; issue = 2; }
    instruction "madd" { latency = 4; issue = 2; }
    instruction "maddu" { latency = 4; issue = 2; }
    instruction "madd1" { latency = 4; issue = 2; }
    instruction "maddu1" { latency = 4; issue = 2; }
}

# MIPS IV. Costs: those of mips4.
cpu "r8000" {
    architecture = "mips";
    inherits = "mips4";
}

cpu "r10000" {
    architecture = "mips";
    inherits = ["mips4", "errata-r10000"];
}

cpu "r12000" {
    architecture = "mips";
    inherits = "mips4";
}

cpu "r14000" {
    architecture = "mips";
    inherits = "mips4";
}

cpu "r16000" {
    architecture = "mips";
    inherits = "mips4";
}

cpu "vr5000" {
    architecture = "mips";
    inherits = "mips4";
}

cpu "rm5200" {
    architecture = "mips";
    inherits = "mips4";
}

cpu "rm5230" {
    architecture = "mips";
    inherits = "mips4";
}

cpu "rm5231" {
    architecture = "mips";
    inherits = "mips4";
}

cpu "rm5261" {
    architecture = "mips";
    inherits = "mips4";
}

cpu "rm5721" {
    architecture = "mips";
    inherits = "mips4";
}

cpu "rm7000" {
    architecture = "mips";
    inherits = "mips4";
}

cpu "rm9000" {
    architecture = "mips";
    inherits = "mips4";
}

# The NEC VR5400 adds rotates.
cpu "vr5400" {
    architecture = "mips";
    inherits = "mips4";
    features = ["mips4", "hard-float", "fp64", "paired-long-conversion", "limited-long-conversion",
                "llsc", "branch-likely",
                "cond-move", "rotate", "load-interlocks",
                "fpu-transfer-interlocks", "fpu-compare-interlocks", "vr54-macc"];
    # VR5432 User’s Manual, tables 16-10 and 17-5.
    instruction "macc" { latency = 3; }
    instruction "maccu" { latency = 3; }
    instruction "macchi" { latency = 3; }
    instruction "macchiu" { latency = 3; }
    instruction "msac" { latency = 3; }
    instruction "msacu" { latency = 3; }
    instruction "msachi" { latency = 3; }
    instruction "msachiu" { latency = 3; }
    instruction "mul" { latency = 3; }
    instruction "mulu" { latency = 3; }
    instruction "mulhi" { latency = 3; }
    instruction "mulhiu" { latency = 3; }
    instruction "muls" { latency = 3; }
    instruction "mulsu" { latency = 3; }
    instruction "mulshi" { latency = 3; }
    instruction "mulshiu" { latency = 3; }
    instruction "mult" { latency = 3; }
    instruction "multu" { latency = 3; }
    instruction "dmult" { latency = 4; issue = 2; }
    instruction "dmultu" { latency = 4; issue = 2; }
}

# The NEC VR5500 adds rotates and HI/LO interlocks; its conditional moves
# are not used.
cpu "vr5500" {
    architecture = "mips";
    inherits = "mips4";
    features = ["mips4", "hard-float", "fp64", "paired-long-conversion", "limited-long-conversion",
                "llsc", "branch-likely",
                "rotate", "load-interlocks", "fpu-transfer-interlocks",
                "fpu-compare-interlocks", "hilo-interlocks", "vr54-macc"];
}

# MIPS32 CPUs without an FPU; SmartMIPS is not modeled. Costs: those of
# isa-mips32.
cpu "4kc" {
    architecture = "mips";
    inherits = ["isa-mips32", "fpu-none"];
}

cpu "4km" {
    architecture = "mips";
    inherits = "4kc";
}

cpu "4ksc" {
    architecture = "mips";
    inherits = "4kc";
}

cpu "4kp" {
    architecture = "mips";
    inherits = ["isa-mips32", "fpu-none"];
}

# MIPS32 Release 2 CPUs without an FPU. Costs: those of isa-mips32r2.
cpu "m4k" {
    architecture = "mips";
    inherits = ["isa-mips32r2", "fpu-none"];
}

cpu "m4kp" {
    architecture = "mips";
    inherits = "m4k";
}

cpu "m14k" {
    architecture = "mips";
    inherits = ["m4k", "extension-mcu"];
}

cpu "m14kc" {
    architecture = "mips";
    inherits = ["m4k", "extension-mcu"];
}

cpu "m14ke" {
    architecture = "mips";
    inherits = ["m4k", "extension-mcu"];
}

cpu "m14kec" {
    architecture = "mips";
    inherits = ["m4k", "extension-mcu"];
}

cpu "4kec" {
    architecture = "mips";
    inherits = ["isa-mips32r2", "fpu-none"];
}

cpu "4kem" {
    architecture = "mips";
    inherits = "4kec";
}

cpu "4ksd" {
    architecture = "mips";
    inherits = "4kec";
}

cpu "4kep" {
    architecture = "mips";
    inherits = ["isa-mips32r2", "fpu-none"];
}

cpu "24kc" {
    architecture = "mips";
    inherits = ["isa-mips32r2", "fpu-none"];
}

cpu "24kec" {
    architecture = "mips";
    inherits = ["24kc", "extension-dsp"];
}

cpu "34kc" {
    architecture = "mips";
    inherits = ["24kc", "extension-dsp-mt"];
}

cpu "34kn" {
    architecture = "mips";
    inherits = ["24kc", "extension-dsp-mt"];
}

cpu "1004kc" {
    architecture = "mips";
    inherits = ["24kc", "extension-dsp-mt"];
}

cpu "74kc" {
    architecture = "mips";
    inherits = ["isa-mips32r2", "fpu-none", "extension-dspr2"];
}

# MIPS32 Release 2 CPUs with an FPU. An entry
# that inherits a CPU shares its pipeline. Costs: those of mips32r2.
cpu "24kf2_1" {
    architecture = "mips";
    inherits = "mips32r2";
}

cpu "24kf" {
    architecture = "mips";
    inherits = "24kf2_1";
}

cpu "24kef2_1" {
    architecture = "mips";
    inherits = ["24kf2_1", "extension-dsp"];
}

cpu "24kef" {
    architecture = "mips";
    inherits = ["24kf2_1", "extension-dsp"];
}

cpu "34kf2_1" {
    architecture = "mips";
    inherits = ["24kf2_1", "extension-dsp-mt"];
}

cpu "34kf" {
    architecture = "mips";
    inherits = ["24kf2_1", "extension-dsp-mt"];
}

cpu "1004kf2_1" {
    architecture = "mips";
    inherits = ["24kf2_1", "extension-dsp-mt"];
}

cpu "1004kf" {
    architecture = "mips";
    inherits = ["24kf2_1", "extension-dsp-mt"];
}

cpu "interaptiv" {
    architecture = "mips";
    inherits = ["24kf2_1", "extension-dspr2-mt"];
}

cpu "interaptiv-mr2" {
    architecture = "mips";
    inherits = "interaptiv";
}

cpu "24kf1_1" {
    architecture = "mips";
    inherits = "mips32r2";
}

cpu "24kfx" {
    architecture = "mips";
    inherits = "24kf1_1";
}

cpu "24kx" {
    architecture = "mips";
    inherits = "24kf1_1";
}

cpu "24kef1_1" {
    architecture = "mips";
    inherits = ["24kf1_1", "extension-dsp"];
}

cpu "24kefx" {
    architecture = "mips";
    inherits = ["24kf1_1", "extension-dsp"];
}

cpu "24kex" {
    architecture = "mips";
    inherits = ["24kf1_1", "extension-dsp"];
}

cpu "34kf1_1" {
    architecture = "mips";
    inherits = ["24kf1_1", "extension-dsp-mt"];
}

cpu "34kfx" {
    architecture = "mips";
    inherits = ["24kf1_1", "extension-dsp-mt"];
}

cpu "34kx" {
    architecture = "mips";
    inherits = ["24kf1_1", "extension-dsp-mt"];
}

cpu "1004kf1_1" {
    architecture = "mips";
    inherits = ["24kf1_1", "extension-dsp-mt"];
}

cpu "fpu-legacy-sign-denormals" {
    architecture = "mips";
    features = ["legacy-sign-denormals"];
}

cpu "74kf2_1" {
    architecture = "mips";
    inherits = ["mips32r2", "fpu-legacy-sign-denormals", "extension-dspr2"];
}

cpu "74kf" {
    architecture = "mips";
    inherits = "74kf2_1";
}

cpu "74kf1_1" {
    architecture = "mips";
    inherits = ["mips32r2", "fpu-legacy-sign-denormals", "extension-dspr2"];
}

cpu "74kfx" {
    architecture = "mips";
    inherits = "74kf1_1";
}

cpu "74kx" {
    architecture = "mips";
    inherits = "74kf1_1";
}

cpu "74kf3_2" {
    architecture = "mips";
    inherits = ["mips32r2", "extension-dspr2"];
}

# MIPS32 Release 5 CPUs. The M5100's FPU uses the IEEE 754-2008 NaN
# encoding, and the M5101 has no FPU. Costs: those of mips32r5.
cpu "p5600" {
    architecture = "mips";
    inherits = "mips32r5";
}

cpu "m5100" {
    architecture = "mips";
    inherits = "mips32r5";
    features = ["mips32r2", "hard-float", "fp32", "odd-spreg", "nan2008",
                "llsc", "branch-likely", "cond-move", "rotate",
                "load-interlocks", "fpu-transfer-interlocks",
                "fpu-compare-interlocks", "hilo-interlocks", "mcu"];
}

cpu "m5101" {
    architecture = "mips";
    inherits = ["isa-mips32r2", "fpu-none", "extension-mcu"];
}

# MIPS64 CPUs; MIPS-3D, MDMX, and paired single are not modeled. The 5Kc
# and the XLR have no FPU, and the SR71000 adds rotates. Costs: those of
# mips64.
cpu "5kc" {
    architecture = "mips";
    inherits = ["isa-mips64", "fpu-none"];
}

cpu "5kf" {
    architecture = "mips";
    inherits = "mips64";
}

cpu "20kc" {
    architecture = "mips";
    inherits = "mips64";
}

cpu "25kf" {
    architecture = "mips";
    inherits = "mips64";
}

cpu "sb1" {
    architecture = "mips";
    inherits = "mips64";
}

cpu "sb1a" {
    architecture = "mips";
    inherits = "sb1";
}

cpu "xlr" {
    architecture = "mips";
    inherits = ["isa-mips64", "fpu-none"];
}

cpu "sr71000" {
    architecture = "mips";
    inherits = "mips64";
    features = ["mips64", "hard-float", "fp64", "odd-spreg", "llsc",
                "branch-likely", "cond-move", "rotate", "load-interlocks",
                "fpu-transfer-interlocks", "fpu-compare-interlocks",
                "hilo-interlocks"];
}

# MIPS64 Release 2 CPUs. The GS464 has no odd single-precision registers,
# and the Octeon,
# Octeon+, and Octeon II have no FPU. The Loongson cores work around the
# LL/SC erratum, as Linux does on every Loongson 3 system. Costs: those of
# mips64r2.
cpu "gs464" {
    architecture = "mips";
    inherits = ["isa-mips64r2", "fpu-fp64", "errata-loongson3-llsc"];
}

cpu "loongson3a" {
    architecture = "mips";
    inherits = "gs464";
}

cpu "gs464e" {
    architecture = "mips";
    inherits = ["mips64r2", "errata-loongson3-llsc", "extension-dsp64"];
}

cpu "gs264e" {
    architecture = "mips";
    inherits = ["mips64r2", "errata-loongson3-llsc"];
}

cpu "octeon" {
    architecture = "mips";
    inherits = ["isa-mips64r2", "fpu-none", "extension-octeon"];
}

cpu "octeon+" {
    architecture = "mips";
    inherits = ["octeon", "extension-octeon-plus"];
    instruction "dmul" { latency = 5; }
    instruction "pop" { latency = 5; }
    instruction "dpop" { latency = 5; }
    instruction "vmulu" { latency = 5; }
    instruction "vmm0" { latency = 5; issue = 4; }
    instruction "v3mulu" { latency = 5; issue = 3; }
}

cpu "octeon2" {
    architecture = "mips";
    inherits = ["isa-mips64r2", "fpu-none", "extension-octeon2"];
}

cpu "octeon3" {
    architecture = "mips";
    inherits = ["mips64r2", "extension-octeon2"];
}

cpu "xlp" {
    architecture = "mips";
    inherits = "mips64r2";
}

# MIPS64 Release 6 CPUs. The I6500 is
# the multi-cluster I6400. Both inherit its scalar pipeline costs.
cpu "i6400" {
    architecture = "mips";
    inherits = ["mips64r6", "extension-crc-ginv"];
}

cpu "i6500" {
    architecture = "mips";
    inherits = "i6400";
}

# No published latencies: estimates, as GCC tunes for the P6600, where they
# differ from the I6400's.
cpu "p6600" {
    architecture = "mips";
    inherits = ["mips64r6", "extension-crc-ginv"];
    issue_width = 4;
    instruction "lb" { latency = 4; }
    instruction "lbu" { latency = 4; }
    instruction "lh" { latency = 4; }
    instruction "lhu" { latency = 4; }
    instruction "lw" { latency = 4; }
    instruction "lwu" { latency = 4; }
    instruction "ld" { latency = 4; }
    instruction "ll" { latency = 4; }
    instruction "lld" { latency = 4; }
    instruction "lwpc" { latency = 4; }
    instruction "lwupc" { latency = 4; }
    instruction "ldpc" { latency = 4; }
    instruction "lwc1" { latency = 8; }
    instruction "ldc1" { latency = 8; }
    instruction "div" { latency = 8; issue = 5; }
    instruction "divu" { latency = 8; issue = 5; }
    instruction "mod" { latency = 8; issue = 5; }
    instruction "modu" { latency = 8; issue = 5; }
    instruction "ddiv" { latency = 8; issue = 5; }
    instruction "ddivu" { latency = 8; issue = 5; }
    instruction "dmod" { latency = 8; issue = 5; }
    instruction "dmodu" { latency = 8; issue = 5; }
    instruction "div.s" { latency = 17; issue = 17; }
    instruction "sqrt.s" { latency = 17; issue = 17; }
    instruction "div.d" { latency = 17; issue = 17; }
    instruction "sqrt.d" { latency = 17; issue = 17; }
    instruction "abs.s" { latency = 2; }
    instruction "abs.d" { latency = 2; }
    instruction "neg.s" { latency = 2; }
    instruction "neg.d" { latency = 2; }
    instruction "mov.s" { latency = 2; }
    instruction "mov.d" { latency = 2; }
    instruction "sel.s" { latency = 2; }
    instruction "sel.d" { latency = 2; }
    instruction "mfc1" { latency = 7; }
    instruction "mtc1" { latency = 7; }
    instruction "mfhc1" { latency = 7; }
    instruction "mthc1" { latency = 7; }
    instruction "dmfc1" { latency = 7; }
    instruction "dmtc1" { latency = 7; }
    instruction "class.s" { latency = 2; }
    instruction "class.d" { latency = 2; }
}

# Other spellings that GCC and GNU as accept.
cpu "r3k" { architecture = "mips"; inherits = "r3000"; }
cpu "3000" { architecture = "mips"; inherits = "r3000"; }
cpu "3k" { architecture = "mips"; inherits = "r3000"; }
cpu "r2k" { architecture = "mips"; inherits = "r2000"; }
cpu "2000" { architecture = "mips"; inherits = "r2000"; }
cpu "2k" { architecture = "mips"; inherits = "r2000"; }
cpu "3900" { architecture = "mips"; inherits = "r3900"; }
cpu "r6k" { architecture = "mips"; inherits = "r6000"; }
cpu "6000" { architecture = "mips"; inherits = "r6000"; }
cpu "6k" { architecture = "mips"; inherits = "r6000"; }
cpu "4100" { architecture = "mips"; inherits = "vr4100"; }
cpu "r4100" { architecture = "mips"; inherits = "vr4100"; }
cpu "4111" { architecture = "mips"; inherits = "vr4111"; }
cpu "r4111" { architecture = "mips"; inherits = "vr4111"; }
cpu "4120" { architecture = "mips"; inherits = "vr4120"; }
cpu "r4120" { architecture = "mips"; inherits = "vr4120"; }
cpu "4130" { architecture = "mips"; inherits = "vr4130"; }
cpu "r4130" { architecture = "mips"; inherits = "vr4130"; }
cpu "4300" { architecture = "mips"; inherits = "vr4300"; }
cpu "r4300" { architecture = "mips"; inherits = "vr4300"; }
cpu "r4k" { architecture = "mips"; inherits = "r4000"; }
cpu "4000" { architecture = "mips"; inherits = "r4000"; }
cpu "4k" { architecture = "mips"; inherits = "r4000"; }
cpu "4400" { architecture = "mips"; inherits = "r4400"; }
cpu "4600" { architecture = "mips"; inherits = "r4600"; }
cpu "4650" { architecture = "mips"; inherits = "r4650"; }
cpu "4700" { architecture = "mips"; inherits = "r4700"; }
cpu "5900" { architecture = "mips"; inherits = "r5900"; }
cpu "r8k" { architecture = "mips"; inherits = "r8000"; }
cpu "8000" { architecture = "mips"; inherits = "r8000"; }
cpu "8k" { architecture = "mips"; inherits = "r8000"; }
cpu "r10k" { architecture = "mips"; inherits = "r10000"; }
cpu "10000" { architecture = "mips"; inherits = "r10000"; }
cpu "10k" { architecture = "mips"; inherits = "r10000"; }
cpu "r12k" { architecture = "mips"; inherits = "r12000"; }
cpu "12000" { architecture = "mips"; inherits = "r12000"; }
cpu "12k" { architecture = "mips"; inherits = "r12000"; }
cpu "r14k" { architecture = "mips"; inherits = "r14000"; }
cpu "14000" { architecture = "mips"; inherits = "r14000"; }
cpu "14k" { architecture = "mips"; inherits = "r14000"; }
cpu "r16k" { architecture = "mips"; inherits = "r16000"; }
cpu "16000" { architecture = "mips"; inherits = "r16000"; }
cpu "16k" { architecture = "mips"; inherits = "r16000"; }
cpu "vr5k" { architecture = "mips"; inherits = "vr5000"; }
cpu "5000" { architecture = "mips"; inherits = "vr5000"; }
cpu "5k" { architecture = "mips"; inherits = "vr5000"; }
cpu "r5000" { architecture = "mips"; inherits = "vr5000"; }
cpu "r5k" { architecture = "mips"; inherits = "vr5000"; }
cpu "5400" { architecture = "mips"; inherits = "vr5400"; }
cpu "r5400" { architecture = "mips"; inherits = "vr5400"; }
cpu "5500" { architecture = "mips"; inherits = "vr5500"; }
cpu "r5500" { architecture = "mips"; inherits = "vr5500"; }
cpu "rm7k" { architecture = "mips"; inherits = "rm7000"; }
cpu "7000" { architecture = "mips"; inherits = "rm7000"; }
cpu "7k" { architecture = "mips"; inherits = "rm7000"; }
cpu "r7000" { architecture = "mips"; inherits = "rm7000"; }
cpu "r7k" { architecture = "mips"; inherits = "rm7000"; }
cpu "rm9k" { architecture = "mips"; inherits = "rm9000"; }
cpu "9000" { architecture = "mips"; inherits = "rm9000"; }
cpu "9k" { architecture = "mips"; inherits = "rm9000"; }
cpu "r9000" { architecture = "mips"; inherits = "rm9000"; }
cpu "r9k" { architecture = "mips"; inherits = "rm9000"; }
cpu "r4kc" { architecture = "mips"; inherits = "4kc"; }
cpu "r4km" { architecture = "mips"; inherits = "4km"; }
cpu "r4kp" { architecture = "mips"; inherits = "4kp"; }
cpu "r4ksc" { architecture = "mips"; inherits = "4ksc"; }
cpu "r4kec" { architecture = "mips"; inherits = "4kec"; }
cpu "r4kem" { architecture = "mips"; inherits = "4kem"; }
cpu "r4kep" { architecture = "mips"; inherits = "4kep"; }
cpu "r4ksd" { architecture = "mips"; inherits = "4ksd"; }
cpu "r24kc" { architecture = "mips"; inherits = "24kc"; }
cpu "r24kf2_1" { architecture = "mips"; inherits = "24kf2_1"; }
cpu "r24kf" { architecture = "mips"; inherits = "24kf"; }
cpu "r24kf1_1" { architecture = "mips"; inherits = "24kf1_1"; }
cpu "r24kfx" { architecture = "mips"; inherits = "24kfx"; }
cpu "r24kx" { architecture = "mips"; inherits = "24kx"; }
cpu "r24kec" { architecture = "mips"; inherits = "24kec"; }
cpu "r24kef2_1" { architecture = "mips"; inherits = "24kef2_1"; }
cpu "r24kef" { architecture = "mips"; inherits = "24kef"; }
cpu "r24kef1_1" { architecture = "mips"; inherits = "24kef1_1"; }
cpu "r24kefx" { architecture = "mips"; inherits = "24kefx"; }
cpu "r24kex" { architecture = "mips"; inherits = "24kex"; }
cpu "r34kc" { architecture = "mips"; inherits = "34kc"; }
cpu "r34kf2_1" { architecture = "mips"; inherits = "34kf2_1"; }
cpu "r34kf" { architecture = "mips"; inherits = "34kf"; }
cpu "r34kf1_1" { architecture = "mips"; inherits = "34kf1_1"; }
cpu "r34kfx" { architecture = "mips"; inherits = "34kfx"; }
cpu "r34kx" { architecture = "mips"; inherits = "34kx"; }
cpu "r34kn" { architecture = "mips"; inherits = "34kn"; }
cpu "r74kc" { architecture = "mips"; inherits = "74kc"; }
cpu "r74kf2_1" { architecture = "mips"; inherits = "74kf2_1"; }
cpu "r74kf" { architecture = "mips"; inherits = "74kf"; }
cpu "r74kf1_1" { architecture = "mips"; inherits = "74kf1_1"; }
cpu "r74kfx" { architecture = "mips"; inherits = "74kfx"; }
cpu "r74kx" { architecture = "mips"; inherits = "74kx"; }
cpu "r74kf3_2" { architecture = "mips"; inherits = "74kf3_2"; }
cpu "r1004kc" { architecture = "mips"; inherits = "1004kc"; }
cpu "r1004kf2_1" { architecture = "mips"; inherits = "1004kf2_1"; }
cpu "r1004kf" { architecture = "mips"; inherits = "1004kf"; }
cpu "r1004kf1_1" { architecture = "mips"; inherits = "1004kf1_1"; }
cpu "r5kc" { architecture = "mips"; inherits = "5kc"; }
cpu "r5kf" { architecture = "mips"; inherits = "5kf"; }
cpu "r20kc" { architecture = "mips"; inherits = "20kc"; }
cpu "sr71k" { architecture = "mips"; inherits = "sr71000"; }
cpu "4010" { architecture = "mips"; inherits = "r4010"; }
cpu "4181" { architecture = "mips"; inherits = "vr4181"; }
cpu "r4181" { architecture = "mips"; inherits = "vr4181"; }
cpu "5200" { architecture = "mips"; inherits = "rm5200"; }
cpu "r5200" { architecture = "mips"; inherits = "rm5200"; }
cpu "5230" { architecture = "mips"; inherits = "rm5230"; }
cpu "r5230" { architecture = "mips"; inherits = "rm5230"; }
cpu "5231" { architecture = "mips"; inherits = "rm5231"; }
cpu "r5231" { architecture = "mips"; inherits = "rm5231"; }
cpu "5261" { architecture = "mips"; inherits = "rm5261"; }
cpu "r5261" { architecture = "mips"; inherits = "rm5261"; }
cpu "5721" { architecture = "mips"; inherits = "rm5721"; }
cpu "r5721" { architecture = "mips"; inherits = "rm5721"; }
cpu "r25kf" { architecture = "mips"; inherits = "25kf"; }

# Small data through $gp, like GCC's -G8 with constants kept out; as under
# GCC's -mextern-sdata, a small object declared but not defined is assumed
# to be there too. No profile selects it: the program must set $gp to _gp
# first.
data_base "mips-gp" {
    base = "gp";
    sections = [".sdata", ".sbss"];
    max_size = 8;
    kinds = ["writable"];
    external = true;
}

# The bottom of the RSP's data memory, where whole vectors need no base
# register: the constants that the compiler makes, and the objects that a
# program puts in .sdata. rsp.ld places both first.
data_base "rsp-constants" {
    base = "zero";
    sections = [".rodata.cst16"];
}

data_base "rsp-sdata" {
    base = "zero";
    sections = [".sdata"];
}

# The ELF initializer tables. Startup code that walks them calls the
# entries with the compilation's ABI.
init_table "mips-elf-init" {
    section = ".init_array";
    priority_section = ".init_array.";
}

init_table "mips-elf-fini" {
    section = ".fini_array";
    priority_section = ".fini_array.";
}

profile "mips-elf" {
    default_for = ["mips", "mips-*"];
    target = "mips-unknown-elf";
    abi = "x32";
    mangling = "cross";
    constructors = "mips-elf-init";
    destructors = "mips-elf-fini";
    m.arch = "generic";
    m.risc-cisc-balance = 0;
}

profile "mipsel-elf" {
    inherits = "mips-elf";
    default_for = ["mipsel", "mipsel-*"];
    target = "mipsel-unknown-elf";
}

# MIPS64 ELF targets default to the 64-bit address model with the Cross ABI;
# C interfaces select n64 explicitly.  The 64-bit generic CPU keeps the object
# writer honest about the ISA; -march may narrow it to any MIPS III or later
# CPU.
profile "mips64-n64" {
    inherits = "mips-elf";
    default_for = ["mips64", "mips64-*"];
    target = "mips64-unknown-elf";
    abi = "x64";
    m.arch = "mips64";
}

profile "mips64el-n64" {
    inherits = "mips64-n64";
    default_for = ["mips64el", "mips64el-*"];
    target = "mips64el-unknown-elf";
}

profile "mips64-n32" {
    inherits = "mips-elf";
    default_for = ["mips64-unknown-linux-gnuabin32", "mips64-linux-gnuabin32"];
    target = "mips64-unknown-linux-gnuabin32";
    abi = "n32";
    m.arch = "mips64r2";
}

profile "mips64el-n32" {
    inherits = "mips64-n32";
    default_for = ["mips64el-unknown-linux-gnuabin32", "mips64el-linux-gnuabin32"];
    target = "mips64el-unknown-linux-gnuabin32";
}

profile "vr4300-x64" {
    inherits = "vr4300-o32";
    abi = "x64";
    m.tune = "vr4300";
}

profile "vr4300-o32" {
    inherits = "mips-elf";
    default_for = [];
    abi = "o32";
    m.arch = "vr4300";
}

# Threads of the N64 operating system run with FCSR.FS and the
# invalid-operation enable set; the VR4300 traps on denormal operands.
profile "n64-rsp" {
    abi = "x32-rsp";
    inherits = "mips-elf";
    default_for = [];
    mangling = "plain";
    m.arch = "rsp";
    m.tune = "rsp";
    m.soft-float = true;
    m.cmodel = "tiny";
    data_bases = ["rsp-constants", "rsp-sdata"];
}

profile "n64" {
    inherits = "vr4300-o32";
    minimum_protection_unit = 4096;
    mangling = "plain";
    m.tune = "vr4300";
    m.fix4300 = true;
    fp_traps = ["invalid"];
    fp_denormal_operand = "trap";
    fp_denormal_result = "flush";
}

profile "ps2-ee" {
    inherits = "mipsel-elf";
    default_for = ["mips64r5900el-ps2-elf"];
    target = "mips64r5900el-ps2-elf";
    abi = "n32";
    m.arch = "r5900";
    m.tune = "r5900";
}

profile "ps2-o32" {
    inherits = "ps2-ee";
    default_for = [];
    target = "mipsel-unknown-elf";
    abi = "o32";
}

profile "psp-allegrex" {
    inherits = "mips-elf";
    minimum_protection_unit = 4096;
    default_for = ["mipsallegrexel-sony-psp-elf"];
    target = "mipsallegrexel-sony-psp-elf";
    abi = "eabi32";
    m.arch = "allegrex";
    m.tune = "allegrex";
}

profile "allegrex-o32" {
    inherits = "psp-allegrex";
    default_for = [];
    abi = "o32";
}

profile "ps1" {
    inherits = "mipsel-elf";
    minimum_protection_unit = 4096;
    default_for = [];
    m.arch = "ps1";
    m.tune = "ps1";
    m.soft-float = true;
}

profile "r3000-o32" {
    inherits = "vr4300-o32";
    m.arch = "r3000";
    m.tune = "r3000";
}

profile "r6000-eabi" {
    inherits = "mips-elf";
    default_for = [];
    abi = "eabi32";
    m.arch = "r6000";
    m.tune = "r6000";
}

abi "linux-start32" {
    architecture = "mips";
    address_bits = 32;
    aliases = ["linux-start"];
    no_caller = true;
    stack_alignment = 16;
    stack_slot_bytes = 4;
    variadic_supported = true;
    variadic_va_list_bytes = 4;
    variadic_va_list_alignment = 4;
    variadic_state "va_list" {
        type = "void*";
        kind = "stack_address";
        alignment = 4;
    }
    rule "word" {
        match = ["integer", "pointer"];
        min_bits = 32;
        max_bits = 32;
        applies_to = ["arguments"];
        action = "stack";
    }
}

abi "linux-start64" {
    architecture = "mips";
    address_bits = 64;
    aliases = ["linux-start"];
    no_caller = true;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    variadic_supported = true;
    variadic_va_list_bytes = 8;
    variadic_va_list_alignment = 8;
    variadic_state "va_list" {
        type = "void*";
        kind = "stack_address";
        alignment = 8;
    }
    rule "word" {
        match = ["integer", "pointer"];
        min_bits = 64;
        max_bits = 64;
        applies_to = ["arguments"];
        action = "stack";
    }
}
