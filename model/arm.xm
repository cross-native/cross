# ARM ELF32. The base PCS transports floating values as core words.
abi "aapcs" {
    architecture = "arm";
    llvm_calling_convention = "arm_aapcscc";
    gcc_calling_attribute = "";
    address_bits = 32;
    type.char = "u8";
    type.short = "i16";
    type.int = "i32";
    type.long = "i32";
    type.long_long = "i64";
    type.size_t = "u32";
    type.ptrdiff_t = "i32";
    type.intmax_t = "i64";
    type.wchar_t = "u32";
    type.wint_t = "u32";
    type.float = "f32";
    type.double = "f64";
    compilation_selectable = true;
    function_selectable = true;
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
    variadic_home_base = -16;
    variadic_home_stride = 4;
    variadic_va_list_bytes = 4;
    variadic_va_list_alignment = 4;
    call_clobbers = [
        "r0", "r1", "r2", "r3", "r12", "r14", "apsr", "fpscr",
        "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7",
        "s8", "s9", "s10", "s11", "s12", "s13", "s14", "s15",
        "d16", "d17", "d18", "d19", "d20", "d21", "d22", "d23",
        "d24", "d25", "d26", "d27", "d28", "d29", "d30", "d31", "memory"
    ];

    bank "integer" {
        class = "integer";
        cursor = "integer";
        register_bits = 32;
        arguments = ["r0", "r1", "r2", "r3"];
        results = ["r0", "r1", "r2", "r3"];
    }
    variadic_state "arg_area" {
        type = "void*";
        kind = "cursor_address";
        cursor = "integer";
        base = -16;
        stride = 4;
        llvm_va_list_offset = 0;
    }
    variadic_state "va_list" {
        type = "void*";
        kind = "cursor_address";
        cursor = "integer";
        base = -16;
        stride = 4;
        llvm_va_list_offset = 0;
    }
    variadic_state "overflow_arg_area" {
        alignment = 8;
        type = "void*";
        kind = "stack_address";
    }
    rule "zero" { match = ["zero"]; action = "ignore"; }
    rule "word" {
        match = ["integer", "pointer"];
        action = "direct";
        bank = "integer";
        max_bits = 32;
        carrier_bits = 32;
        promotion = "type";
    }
    rule "float-word" {
        match = ["floating"];
        action = "split";
        bank = "integer";
        max_bits = 32;
        unit_bits = 32;
    }
    rule "scalar" {
        match = ["integer", "floating"];
        min_bits = 33;
        stack_alignment = 8;
        action = "split";
        unit_bits = 32;
        bank = "integer";
        max_bits = 64;
        cursor_alignment = "value";
    }
    rule "wide" {
        match = ["integer"];
        action = "split";
        bank = "integer";
        min_bits = 65;
        stack_alignment = 8;
        max_bits = 128;
        unit_bits = 32;
        cursor_alignment = "value";
    }
    rule "vector-64-core" {
        match = ["vector"];
        action = "coerce";
        bank = "integer";
        min_bits = 64;
        max_bits = 64;
        unit_bits = 32;
        cursor_alignment = "value";
        applies_to = ["results"];
    }
    rule "vector-128-core" {
        match = ["vector"];
        action = "coerce";
        bank = "integer";
        min_bits = 128;
        max_bits = 128;
        unit_bits = 32;
        cursor_alignment = "value";
        applies_to = ["results"];
    }
    rule "record-result" {
        applies_to = ["results"];
        match = ["aggregate", "array", "vector"];
        action = "coerce";
        bank = "integer";
        max_bits = 32;
        unit_bits = 32;
    }
    rule "result-memory" {
        match = ["any"];
        applies_to = ["results"];
        action = "indirect";
        bank = "integer";
    }
    rule "record" {
        register_failure = "partial";
        partial_before_stack = true;
        max_stack_alignment = 8;
        match = ["aggregate", "array", "vector"];
        applies_to = ["arguments"];
        action = "coerce";
        bank = "integer";
        unit_bits = 32;
        cursor_alignment = "value";
    }
}

abi "arm_irq" {
    architecture = "arm";
    interrupt = ["irq", "abort"];
    forbids_features = ["v6-m"];
    interrupt_return = ["subs", "pc", "lr", "4"];
    stack_alignment = 8;
    stack_slot_bytes = 4;
    call_clobbers = ["r14", "apsr", "memory"];
}

abi "arm_fiq" {
    inherits = "arm_irq";
    interrupt = ["fiq"];
    call_clobbers = ["r8", "r9", "r10", "r11", "r12", "r14", "apsr", "memory"];
}

abi "arm_svc" {
    inherits = "arm_irq";
    interrupt = ["svc", "undef"];
    interrupt_return = ["movs", "pc", "lr"];
}

abi "arm_data_abort" {
    inherits = "arm_irq";
    interrupt = ["data_abort"];
    interrupt_return = ["subs", "pc", "lr", "8"];
}

abi "arm_m_irq" {
    inherits = "aapcs";
    interrupt = ["irq"];
    requires_features = ["v6-m"];
    entry_stack_residue = 0;
}

abi "aapcs_vfp" {
    architecture = "arm";
    inherits = "aapcs";
    llvm_calling_convention = "arm_aapcs_vfpcc";
    argument_register_failure = "exhaust";
    bank "single" {
        backfill_units = 1;
        class = "floating";
        cursor = "vfp";
        register_bits = 32;
        arguments = ["s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7",
                     "s8", "s9", "s10", "s11", "s12", "s13", "s14", "s15"];
        results = ["s0", "s1", "s2", "s3"];
    }
    bank "double" {
        class = "floating";
        cursor = "vfp";
        register_bits = 64;
        backfill_units = 2;
        arguments = ["d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7"];
        results = ["d0", "d1", "d2", "d3"];
    }
    bank "quad" {
        class = "floating";
        cursor = "vfp";
        register_bits = 128;
        backfill_units = 4;
        arguments = ["q0", "q1", "q2", "q3"];
        results = ["q0", "q1"];
    }
    rule "simd-128" {
        match = ["vector"];
        action = "coerce";
        bank = "quad";
        min_bits = 128;
        max_bits = 128;
        unit_bits = 128;
        before = "vector-64-core";
        requires_features = ["neon"];
        variadic_functions = false;
    }
    rule "vector-64" {
        match = ["vector"];
        action = "coerce";
        bank = "double";
        min_bits = 64;
        max_bits = 64;
        unit_bits = 64;
        cursor_alignment = "value";
        before = "vector-64-core";
        requires_features = ["vfp-abi", "vfpv2"];
        variadic_functions = false;
    }
    rule "vector-128" {
        match = ["vector"];
        action = "coerce";
        bank = "double";
        min_bits = 128;
        max_bits = 128;
        unit_bits = 64;
        cursor_alignment = 4;
        before = "vector-64-core";
        requires_features = ["vfp-abi", "vfpv2"];
        variadic_functions = false;
    }
    rule "single" {
        match = ["floating"];
        min_bits = 32;
        max_bits = 32;
        bank = "single";
        action = "direct";
        variadic_functions = false;
        requires_features = ["vfp-abi", "vfpv2"];
    }
    rule "double" {
        match = ["floating"];
        min_bits = 64;
        max_bits = 64;
        bank = "double";
        action = "direct";
        variadic_functions = false;
        requires_features = ["vfp-abi", "vfpv2"];
    }
    rule "homogeneous" {
        match = ["aggregate", "array"];
        action = "flatten";
        uniform_members = true;
        variadic_functions = false;
        requires_features = ["vfp-abi", "vfpv2"];
        max_members = 4;
        member_banks = ["single", "double", "quad"];
    }
}

abi "x" {
    architecture = "arm";
    inherits = "aapcs";
    llvm_calling_convention = "";
    remove rule "vector-64-core";
    remove rule "vector-128-core";
    bank "double" {
        class = "floating";
        cursor = "vfp";
        register_bits = 64;
        backfill_units = 2;
        arguments = ["d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7"];
        results = ["d0", "d1", "d2", "d3"];
    }
    bank "quad" {
        class = "floating";
        cursor = "vfp";
        register_bits = 128;
        backfill_units = 4;
        arguments = ["q0", "q1", "q2", "q3"];
        results = ["q0", "q1"];
    }
    rule "vector-64" {
        match = ["vector"];
        action = "coerce";
        bank = "double";
        min_bits = 64;
        max_bits = 64;
        unit_bits = 64;
        cursor_alignment = "value";
        before = "record-result";
        requires_features = ["neon"];
        variadic_functions = false;
    }
    rule "simd-128" {
        match = ["vector"];
        action = "coerce";
        bank = "quad";
        min_bits = 128;
        max_bits = 128;
        unit_bits = 128;
        before = "record-result";
        requires_features = ["neon"];
        variadic_functions = false;
    }
    rule "record-result" {
        applies_to = ["results"];
        match = ["aggregate", "array", "vector"];
        action = "coerce";
        bank = "integer";
        max_bits = 128;
        unit_bits = 32;
    }
}

# Initial estimates of dependent latencies and branch penalties.
cpu "generic" {
    architecture = "arm";
    features = ["a32"];
    issue_width = 1;
    instruction "bx" { latency = 3; }
    schedule = ["alu=1", "load=3", "multiply=5", "branch-penalty=3", "multiple-setup=2"];
}
cpu "armv4t" { architecture = "arm"; inherits = "generic"; }
cpu "arm7tdmi" {
    architecture = "arm";
    inherits = "armv4t";
    instruction "ldr" { latency = 3; }
    instruction "str" { latency = 2; }
    instruction "b" { latency = 3; }
    instruction "bx" { latency = 3; }
    # Minimum latency for a byte multiplier. The schedule gives the maximum.
    instruction "mul" { latency = 2; }
    instruction "mla" { latency = 3; }
    instruction "umull" { latency = 3; }
    instruction "smull" { latency = 3; }
    schedule = ["alu=1", "load=3", "multiply=5", "branch-penalty=3", "multiple-setup=1"];
}
cpu "armv5t" { architecture = "arm"; inherits = "generic"; features = ["a32", "v5t"]; }
cpu "armv5te" {
    architecture = "arm";
    inherits = "generic";
    features = ["a32", "v5te"];
    schedule = ["alu=1", "load=2", "multiply=3", "branch-penalty=3", "multiple-setup=2"];
}
# ARM9E-S DDI 0165B, sections 8.10 and 8.12.
cpu "arm946e-s" {
    architecture = "arm";
    inherits = "armv5te";
    schedule = ["alu=1", "load=2", "multiply=3", "branch-penalty=3", "multiple-setup=2",
                "load.use=2", "load.address=2", "load.narrow=3", "multiply.issue=2", "multiply.accumulate=2"];
}
cpu "arm926ej-s" {
    architecture = "arm";
    inherits = "armv5te";
    instruction "mul" { latency = 3; }
    instruction "mla" { latency = 3; }
    schedule = ["alu=1", "load=2", "multiply=3", "branch-penalty=3", "multiple-setup=2",
                "load.use=2", "load.address=2", "load.narrow=3", "multiply.use=2", "multiply.accumulate=1"];
}
cpu "arm9e" {
    architecture = "arm";
    inherits = "armv5te";
    schedule = ["alu=1", "load=2", "multiply=3", "branch-penalty=3", "multiple-setup=2",
                "load.use=2", "load.address=2", "load.narrow=3", "multiply.use=2", "multiply.accumulate=1"];
}
cpu "armv6" { architecture = "arm"; inherits = "armv5te"; features = ["a32", "v6"]; }
cpu "armv6t2" { architecture = "arm"; inherits = "armv6"; features = ["a32", "v6t2"]; }
cpu "armv6k" {
    architecture = "arm";
    inherits = "armv6";
    features = ["a32", "v6k"];
    schedule = ["alu=1", "load=3", "multiply=3", "branch-penalty=6", "multiple-setup=1"];
}
# ARM1176JZF-S DDI 0301H, chapters 16 and 22.
cpu "arm1176jzf-s" {
    architecture = "arm";
    inherits = "armv6k";
    features = ["a32", "v6k", "vfpv2", "sec"];
    schedule = ["alu=1", "load=3", "multiply=4", "branch-penalty=6", "multiple-setup=1",
                "load.use=3", "load.address=4", "load.double=3", "load.multiple=3",
                "address.extra=1", "shift.extra=1", "multiply.issue=2", "multiply.accumulate=2",
                "vload=4", "vmov.in=4", "vmov.out=2", "fadd=8", "fmul=8", "fmla=8", "fp.double.extra=1"];
    # Only returns are predicted.
    instruction "bx" { latency = 5; }
    instruction "mul" { latency = 4; }
    instruction "mla" { latency = 4; }
    instruction "umull" { latency = 5; }
    instruction "smull" { latency = 5; }
}
# The same pipeline and VFP11: ARM11 MPCore DDI 0360F, chapters 15 and 19.
cpu "arm11mpcore" { architecture = "arm"; inherits = "arm1176jzf-s"; features = ["a32", "v6k", "vfpv2"]; }
cpu "mpcore" { architecture = "arm"; inherits = "arm11mpcore"; }
cpu "armv7-a" {
    per_site_indirect_prediction = true;
    architecture = "arm";
    inherits = "armv6k";
    features = ["a32", "v7-a"];
}
# Representative Q operations. VMOV.32 prices the SIMD-to-integer
# interlock. Cortex-A9 MPE DDI 0409G tables 3-4 to 3-10, Cortex-A8
# DEN0018A. The A7 and A15 entries are estimates (see doc/targets.md).
# Integer timing from 100511 appendix B, VFP from DDI 0409G tables 3-2, 3-3 and 3-10.
cpu "cortex-a9" {
    architecture = "arm";
    inherits = "armv7-a";
    features = ["a32", "v7-a", "vfpv3-d16", "mp", "sec"];
    issue_width = 2;
    schedule = ["alu=1", "load=3", "multiply=3", "branch-penalty=8", "multiple-setup=1",
                "load.use=2", "load.address=3", "shift.extra=1", "load.double=3", "load.multiple=3",
                "multiply.use=4", "multiply.issue=2", "vload=2", "vmov.in=1", "vmov.out=4",
                "fadd=4", "fmul=5", "fmla=8", "fp.double.extra=1", "fmul.accumulate=1",
                "fmla.accumulate=4", "simd=3", "simd.mul=7"];
    instruction "umull" { latency = 5; }
    instruction "smull" { latency = 5; }
    instruction "vmov.32" { latency = 11; issue = 1; }
    instruction "vadd.i8" { latency = 3; issue = 1; }
    instruction "vadd.i16" { latency = 3; issue = 1; }
    instruction "vadd.i32" { latency = 3; issue = 1; }
    instruction "vadd.i64" { latency = 3; issue = 1; }
    instruction "vsub.i8" { latency = 3; issue = 1; }
    instruction "vsub.i16" { latency = 3; issue = 1; }
    instruction "vsub.i32" { latency = 3; issue = 1; }
    instruction "vsub.i64" { latency = 3; issue = 1; }
    instruction "vand" { latency = 3; issue = 1; }
    instruction "veor" { latency = 3; issue = 1; }
    instruction "vorr" { latency = 3; issue = 1; }
    instruction "vpaddl.u8" { latency = 3; issue = 1; }
    instruction "vpaddl.u16" { latency = 3; issue = 1; }
    instruction "vmul.i8" { latency = 6; issue = 2; }
    instruction "vmul.i16" { latency = 6; issue = 2; }
    instruction "vmul.i32" { latency = 7; issue = 4; }
    instruction "vcgt.s8" { latency = 4; issue = 1; }
    instruction "vcgt.s16" { latency = 4; issue = 1; }
    instruction "vcgt.s32" { latency = 4; issue = 1; }
    instruction "vcgt.u8" { latency = 4; issue = 1; }
    instruction "vcgt.u16" { latency = 4; issue = 1; }
    instruction "vcgt.u32" { latency = 4; issue = 1; }
    instruction "vceq.i8" { latency = 4; issue = 1; }
    instruction "vadd.f32" { latency = 5; issue = 2; }
    instruction "vsub.f32" { latency = 5; issue = 2; }
    instruction "vmul.f32" { latency = 6; issue = 2; }
    instruction "vzip.8" { latency = 4; issue = 3; }
    instruction "vzip.16" { latency = 4; issue = 3; }
    instruction "vzip.32" { latency = 4; issue = 3; }
    instruction "vuzp.8" { latency = 4; issue = 3; }
    instruction "vuzp.16" { latency = 4; issue = 3; }
    instruction "vuzp.32" { latency = 4; issue = 3; }
    instruction "vshrn.i16" { latency = 3; issue = 1; }
    instruction "vshrn.i32" { latency = 3; issue = 1; }
    instruction "vmovl.u8" { latency = 3; issue = 1; }
    instruction "vmovl.s16" { latency = 3; issue = 1; }
}

# Advanced SIMD is optional on the A9. Preserve the base CPU's D16
# configuration unless the extension is requested.
cpu "cortex-a9-neon" {
    architecture = "arm";
    inherits = "cortex-a9";
    features = ["neon"];
}

# AArch32 measurements on Cortex-A53 and Cortex-A57, A32 and T32.
# A57 VMOV to a consumer outside the transfer pair uses UAN 0015B.
cpu "cortex-a53" {
    architecture = "arm";
    inherits = "cortex-a9-neon";
    features = ["a32", "v7-a", "mp", "virt", "idiv", "neon-vfpv4"];
    issue_width = 2;
    schedule = ["alu=1", "load=3", "multiply=3", "branch-penalty=8", "multiple-setup=1",
                "load.use=2", "load.address=3", "load.store=1", "address.extra=1",
                "shift.extra=1", "multiply.accumulate=2", "load.double=3", "load.multiple=3",
                "vload=3", "vmov.in=2", "vmov.out=2", "fadd=4",
                "fmul=4", "fmla=8", "fmla.accumulate=5", "simd=2",
                "simd.mul=4", "simd.accumulate=1", "fmul.accumulate=1", "pair.fp=1"];
    instruction "umull" { latency = 3; }
    instruction "smull" { latency = 3; }
}
cpu "cortex-a57" {
    architecture = "arm";
    inherits = "cortex-a9-neon";
    features = ["a32", "v7-a", "mp", "virt", "idiv", "neon-vfpv4"];
    issue_width = 3;
    schedule = ["alu=1", "load=4", "multiply=3", "branch-penalty=8", "multiple-setup=1",
                "load.use=4", "load.address=4", "load.store=1", "address.extra=0",
                "shift.extra=1", "multiply.accumulate=1", "load.double=4", "load.multiple=4",
                "vload=5", "vmov.in=5", "vmov.out=5", "fadd=5",
                "fmul=6", "fmla=10", "fmla.accumulate=4", "simd=3",
                "simd.mul=4", "simd.accumulate=2", "fmul.accumulate=1", "pair.fp=1"];
    instruction "umull" { latency = 3; }
    instruction "smull" { latency = 3; }
}
cpu "cortex-a5" {
    architecture = "arm";
    inherits = "armv7-a";
    features = ["a32", "v7-a", "vfpv3-d16", "mp", "sec"];
    issue_width = 1;
    schedule = ["alu=1", "load=3", "multiply=3", "branch-penalty=7", "multiple-setup=1"];
    instruction "mul" { latency = 3; }
    instruction "mla" { latency = 3; }
    instruction "umull" { latency = 4; }
    instruction "smull" { latency = 4; }
}
cpu "cortex-a7" {
    architecture = "arm";
    inherits = "armv7-a";
    features = ["a32", "v7-a", "vfpv3-d16", "mp", "sec", "virt", "idiv"];
    issue_width = 2;
    schedule = ["alu=1", "load=3", "multiply=3", "branch-penalty=7", "multiple-setup=1"];
    instruction "sdiv" { latency = 12; }
    instruction "udiv" { latency = 12; }
    instruction "mul" { latency = 3; }
    instruction "mla" { latency = 3; }
    instruction "umull" { latency = 4; }
    instruction "smull" { latency = 4; }
    instruction "vmov.32" { latency = 4; issue = 1; }
    instruction "vadd.i8" { latency = 4; issue = 2; }
    instruction "vadd.i16" { latency = 4; issue = 2; }
    instruction "vadd.i32" { latency = 4; issue = 2; }
    instruction "vadd.i64" { latency = 4; issue = 2; }
    instruction "vsub.i8" { latency = 4; issue = 2; }
    instruction "vsub.i16" { latency = 4; issue = 2; }
    instruction "vsub.i32" { latency = 4; issue = 2; }
    instruction "vsub.i64" { latency = 4; issue = 2; }
    instruction "vand" { latency = 4; issue = 2; }
    instruction "veor" { latency = 4; issue = 2; }
    instruction "vorr" { latency = 4; issue = 2; }
    instruction "vpaddl.u8" { latency = 4; issue = 2; }
    instruction "vpaddl.u16" { latency = 4; issue = 2; }
    instruction "vmul.i8" { latency = 4; issue = 4; }
    instruction "vmul.i16" { latency = 4; issue = 4; }
    instruction "vmul.i32" { latency = 6; issue = 4; }
    instruction "vcgt.s8" { latency = 4; issue = 2; }
    instruction "vcgt.s16" { latency = 4; issue = 2; }
    instruction "vcgt.s32" { latency = 4; issue = 2; }
    instruction "vcgt.u8" { latency = 4; issue = 2; }
    instruction "vcgt.u16" { latency = 4; issue = 2; }
    instruction "vcgt.u32" { latency = 4; issue = 2; }
    instruction "vceq.i8" { latency = 4; issue = 2; }
    instruction "vadd.f32" { latency = 4; issue = 2; }
    instruction "vsub.f32" { latency = 4; issue = 2; }
    instruction "vmul.f32" { latency = 5; issue = 2; }
    instruction "vzip.8" { latency = 4; issue = 3; }
    instruction "vzip.16" { latency = 4; issue = 3; }
    instruction "vzip.32" { latency = 4; issue = 3; }
    instruction "vuzp.8" { latency = 4; issue = 3; }
    instruction "vuzp.16" { latency = 4; issue = 3; }
    instruction "vuzp.32" { latency = 4; issue = 3; }
    instruction "vshrn.i16" { latency = 3; issue = 1; }
    instruction "vshrn.i32" { latency = 3; issue = 1; }
    instruction "vmovl.u8" { latency = 3; issue = 1; }
    instruction "vmovl.s16" { latency = 3; issue = 1; }
}
# Cortex-A8 DDI 0344I, chapter 16. ALU operands in E2, shifter and AGU in E1.
cpu "cortex-a8" {
    architecture = "arm";
    inherits = "armv7-a";
    features = ["a32", "v7-a", "vfpv3-d16", "sec"];
    issue_width = 2;
    schedule = ["alu=1", "load=3", "multiply=5", "branch-penalty=13", "multiple-setup=1",
                "load.use=2", "load.address=3", "address.extra=1", "shift.extra=1",
                "multiply.issue=2", "multiply.accumulate=1"];
    instruction "mul" { latency = 5; }
    instruction "mla" { latency = 5; }
    instruction "umull" { latency = 5; }
    instruction "smull" { latency = 5; }
    instruction "vmov.32" { latency = 20; issue = 1; }
    instruction "vadd.i8" { latency = 3; issue = 2; }
    instruction "vadd.i16" { latency = 3; issue = 2; }
    instruction "vadd.i32" { latency = 3; issue = 2; }
    instruction "vadd.i64" { latency = 3; issue = 2; }
    instruction "vsub.i8" { latency = 3; issue = 2; }
    instruction "vsub.i16" { latency = 3; issue = 2; }
    instruction "vsub.i32" { latency = 3; issue = 2; }
    instruction "vsub.i64" { latency = 3; issue = 2; }
    instruction "vand" { latency = 3; issue = 2; }
    instruction "veor" { latency = 3; issue = 2; }
    instruction "vorr" { latency = 3; issue = 2; }
    instruction "vpaddl.u8" { latency = 3; issue = 2; }
    instruction "vpaddl.u16" { latency = 3; issue = 2; }
    instruction "vmul.i8" { latency = 6; issue = 2; }
    instruction "vmul.i16" { latency = 6; issue = 2; }
    instruction "vmul.i32" { latency = 7; issue = 4; }
    instruction "vcgt.s8" { latency = 4; issue = 2; }
    instruction "vcgt.s16" { latency = 4; issue = 2; }
    instruction "vcgt.s32" { latency = 4; issue = 2; }
    instruction "vcgt.u8" { latency = 4; issue = 2; }
    instruction "vcgt.u16" { latency = 4; issue = 2; }
    instruction "vcgt.u32" { latency = 4; issue = 2; }
    instruction "vceq.i8" { latency = 4; issue = 2; }
    instruction "vadd.f32" { latency = 5; issue = 2; }
    instruction "vsub.f32" { latency = 5; issue = 2; }
    instruction "vmul.f32" { latency = 6; issue = 2; }
    instruction "vzip.8" { latency = 4; issue = 3; }
    instruction "vzip.16" { latency = 4; issue = 3; }
    instruction "vzip.32" { latency = 4; issue = 3; }
    instruction "vuzp.8" { latency = 4; issue = 3; }
    instruction "vuzp.16" { latency = 4; issue = 3; }
    instruction "vuzp.32" { latency = 4; issue = 3; }
    instruction "vshrn.i16" { latency = 3; issue = 1; }
    instruction "vshrn.i32" { latency = 3; issue = 1; }
    instruction "vmovl.u8" { latency = 3; issue = 1; }
    instruction "vmovl.s16" { latency = 3; issue = 1; }
}
cpu "cortex-a15" {
    architecture = "arm";
    inherits = "armv7-a";
    features = ["a32", "v7-a", "vfpv3-d16", "mp", "sec", "virt", "idiv"];
    issue_width = 3;
    schedule = ["alu=1", "load=4", "multiply=3", "branch-penalty=15", "multiple-setup=1"];
    instruction "mul" { latency = 3; }
    instruction "mla" { latency = 3; }
    instruction "umull" { latency = 4; }
    instruction "smull" { latency = 4; }
    instruction "vmov.32" { latency = 3; issue = 1; }
    instruction "vadd.i8" { latency = 3; issue = 1; }
    instruction "vadd.i16" { latency = 3; issue = 1; }
    instruction "vadd.i32" { latency = 3; issue = 1; }
    instruction "vadd.i64" { latency = 3; issue = 1; }
    instruction "vsub.i8" { latency = 3; issue = 1; }
    instruction "vsub.i16" { latency = 3; issue = 1; }
    instruction "vsub.i32" { latency = 3; issue = 1; }
    instruction "vsub.i64" { latency = 3; issue = 1; }
    instruction "vand" { latency = 3; issue = 1; }
    instruction "veor" { latency = 3; issue = 1; }
    instruction "vorr" { latency = 3; issue = 1; }
    instruction "vpaddl.u8" { latency = 3; issue = 1; }
    instruction "vpaddl.u16" { latency = 3; issue = 1; }
    instruction "vmul.i8" { latency = 7; issue = 1; }
    instruction "vmul.i16" { latency = 7; issue = 1; }
    instruction "vmul.i32" { latency = 9; issue = 2; }
    instruction "vcgt.s8" { latency = 3; issue = 1; }
    instruction "vcgt.s16" { latency = 3; issue = 1; }
    instruction "vcgt.s32" { latency = 3; issue = 1; }
    instruction "vcgt.u8" { latency = 3; issue = 1; }
    instruction "vcgt.u16" { latency = 3; issue = 1; }
    instruction "vcgt.u32" { latency = 3; issue = 1; }
    instruction "vceq.i8" { latency = 3; issue = 1; }
    instruction "vadd.f32" { latency = 6; issue = 1; }
    instruction "vsub.f32" { latency = 6; issue = 1; }
    instruction "vmul.f32" { latency = 6; issue = 1; }
    instruction "vzip.8" { latency = 3; issue = 2; }
    instruction "vzip.16" { latency = 3; issue = 2; }
    instruction "vzip.32" { latency = 3; issue = 2; }
    instruction "vuzp.8" { latency = 3; issue = 2; }
    instruction "vuzp.16" { latency = 3; issue = 2; }
    instruction "vuzp.32" { latency = 3; issue = 2; }
    instruction "vshrn.i16" { latency = 3; issue = 1; }
    instruction "vshrn.i32" { latency = 3; issue = 1; }
    instruction "vmovl.u8" { latency = 3; issue = 1; }
    instruction "vmovl.s16" { latency = 3; issue = 1; }
}

unwind "ehabi" { format = "ehabi"; }

profile "arm-eabi" {
    default_for = ["arm-*", "armv4t-*"];
    target = "arm-none-eabi";
    abi = "aapcs";
    mangling = "cross";
    m.arch = "arm7tdmi";
}
profile "armv5te-eabi" {
    inherits = "arm-eabi";
    default_for = ["armv5te-*"];
    target = "armv5te-none-eabi";
    m.arch = "arm946e-s";
}
profile "armv6k-eabi" {
    inherits = "arm-eabi";
    default_for = ["armv6k-*"];
    target = "armv6k-none-eabi";
    m.arch = "arm11mpcore";
}
profile "armv7-eabi" {
    inherits = "arm-eabi";
    default_for = ["armv7-*", "armv7a-*"];
    target = "armv7-none-eabi";
    m.arch = "cortex-a9";
}
profile "armv7-linux" {
    inherits = "armv7-eabi";
    minimum_protection_unit = 4096;
    default_for = ["arm-*-linux-gnueabihf", "arm-linux-gnueabihf", "armv7-*-linux-gnueabihf",
                   "armv7-linux-gnueabihf", "armv7a-*-linux-gnueabihf", "armv7a-linux-gnueabihf"];
    target = "armv7-unknown-linux-gnueabihf";
    abi = "aapcs_vfp";
}

profile "gba" {
    inherits = "arm-eabi";
    minimum_protection_unit = 4096;
    default_for = [];
    abi = "x";
    m.thumb = true;
}

profile "nds7" {
    inherits = "arm-eabi";
    minimum_protection_unit = 4096;
    default_for = [];
    abi = "x";
}

profile "nds9" {
    inherits = "armv5te-eabi";
    default_for = [];
    abi = "x";
}

profile "n3ds" {
    inherits = "armv6k-eabi";
    minimum_protection_unit = 4096;
    default_for = [];
    abi = "x";
}

# Zero wait states. DDI 0432, 0484, 0337, 0439 and 0489. Use the
# upper end of the 2-12 cycle division and the shortest branch refill.
cpu "armv6-m" {
    architecture = "arm";
    features = ["v6-m", "baseline-m"];
    issue_width = 1;
    in_order = true;
    schedule = ["alu=1", "load=2", "multiply=1", "branch-penalty=3", "multiple-setup=1"];
    instruction "ldr" { latency = 2; }
    instruction "str" { latency = 2; }
    instruction "b" { latency = 3; }
    instruction "bx" { latency = 3; }
    instruction "bl" { latency = 4; }
    instruction "blx" { latency = 3; }
    instruction "mul" { latency = 1; }
}
cpu "cortex-m0" { architecture = "arm"; inherits = "armv6-m"; }
cpu "cortex-m0-small" {
    architecture = "arm";
    inherits = "cortex-m0";
    schedule = ["alu=1", "load=2", "multiply=32", "branch-penalty=3", "multiple-setup=1"];
    instruction "mul" { latency = 32; }
}
cpu "cortex-m0plus" {
    architecture = "arm";
    inherits = "armv6-m";
    schedule = ["alu=1", "load=2", "multiply=1", "branch-penalty=2", "multiple-setup=1"];
    instruction "b" { latency = 2; }
    instruction "bx" { latency = 2; }
    instruction "bl" { latency = 3; }
    instruction "blx" { latency = 2; }
}
cpu "armv7-m" {
    architecture = "arm";
    inherits = "armv6-m";
    features = ["v6-m", "mainline-m", "v7-m"];
    schedule = ["alu=1", "load=2", "multiply=1", "branch-penalty=2", "multiple-setup=1"];
    instruction "b" { latency = 2; }
    instruction "bl" { latency = 2; }
    instruction "mla" { latency = 2; }
    instruction "mls" { latency = 2; }
    instruction "umull" { latency = 5; }
    instruction "smull" { latency = 5; }
    instruction "umlal" { latency = 7; }
    instruction "smlal" { latency = 7; }
    instruction "sdiv" { latency = 12; }
    instruction "udiv" { latency = 12; }
}
# DDI 0337H section 3.3.2. An independent transfer can follow a load.
cpu "cortex-m3" {
    architecture = "arm";
    inherits = "armv7-m";
    schedule = ["alu=1", "load=2", "multiply=1", "branch-penalty=2", "multiple-setup=1",
                "load.use=2", "load.address=2", "load.store=1", "load.pipeline=1"];
}
cpu "armv7e-m" {
    architecture = "arm";
    inherits = "armv7-m";
    features = ["v6-m", "enhanced-m", "v7e-m"];
    instruction "umull" { latency = 1; }
    instruction "smull" { latency = 1; }
    instruction "umlal" { latency = 1; }
    instruction "smlal" { latency = 1; }
    instruction "umaal" { latency = 1; }
}
# 100166, Load/store timings. Keep the first load adjacent to a following transfer.
cpu "cortex-m4" {
    architecture = "arm";
    inherits = "armv7e-m";
    schedule = ["alu=1", "load=2", "multiply=1", "branch-penalty=2", "multiple-setup=1",
                "load.use=2", "load.address=2", "load.store=1", "load.pipeline=1"];
}
cpu "cortex-m4f" {
    architecture = "arm";
    inherits = "cortex-m4";
    features = ["v6-m", "enhanced-m", "v7e-m", "fpv4-sp-d16"];
}
cpu "cortex-m7" {
    architecture = "arm";
    inherits = "armv7e-m";
    issue_width = 2;
}

profile "thumbv6m-eabi" {
    inherits = "arm-eabi";
    default_for = ["thumbv6m-*"];
    target = "thumbv6m-none-eabi";
    m.arch = "cortex-m0";
}
profile "thumbv7m-eabi" {
    inherits = "arm-eabi";
    default_for = ["thumbv7m-*"];
    target = "thumbv7m-none-eabi";
    m.arch = "cortex-m3";
}
profile "thumbv7em-eabi" {
    inherits = "arm-eabi";
    default_for = ["thumbv7em-*-eabi"];
    target = "thumbv7em-none-eabi";
    m.arch = "cortex-m4";
}
profile "thumbv7em-eabihf" {
    inherits = "arm-eabi";
    default_for = ["thumbv7em-*-eabihf"];
    target = "thumbv7em-none-eabihf";
    m.arch = "cortex-m4f";
    abi = "aapcs_vfp";
}

abi "linux-start" {
    architecture = "arm";
    address_bits = 32;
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
