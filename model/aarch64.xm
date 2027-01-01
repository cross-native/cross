# AArch64 ABI, CPU, and profile definitions. The compiled target registry
# holds the registers, the features, and their implications, after GCC's
# aarch64-option-extensions.def and aarch64-arches.def; this model owns the
# calling conventions, the CPUs, and the profiles.

# The Cross ABI. The volatile registers carry arguments first, then the
# callee-saved x19-x28, which a caller treats as changed when it writes
# them. x16 and x17, which linker veneers may change, and x18, whose role
# the platform decides, carry nothing and are not preserved. Calls preserve
# x19-x28, x29, sp, and the low 64 bits of v8-v15. A record of up to four
# members of one floating or vector type passes one member per register; a
# record result of up to 256 bits returns in registers, a larger one
# through a hidden pointer in the first argument register.
abi "x" {
    architecture = "aarch64";
    address_bits = 64;
    llvm_calling_convention = "";
    gcc_calling_attribute = "";
    compilation_selectable = true;
    function_selectable = true;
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
    variadic_save_banks = ["integer", "floating"];
    variadic_save_alignment = 16;
    variadic_va_list_alignment = 8;
    call_clobbers = [
        "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7",
        "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15",
        "x16", "x17", "x18", "x30",
        "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7",
        "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23",
        "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31",
        "nzcv", "fpsr", "memory"
    ];
    call_preserved_views = [
        "d8", "d9", "d10", "d11", "d12", "d13", "d14", "d15"
    ];

    bank "integer" {
        class = "integer";
        cursor = "integer";
        register_bits = 64;
        arguments = [
            "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7",
            "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15",
            "x19", "x20", "x21", "x22", "x23", "x24", "x25", "x26",
            "x27", "x28"
        ];
        results = ["x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7"];
    }

    bank "floating" {
        class = "simd";
        cursor = "floating";
        register_bits = 128;
        arguments = [
            "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7",
            "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23",
            "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31"
        ];
        results = ["v0", "v1", "v2", "v3"];
    }

    variadic_state "overflow_arg_area" {
        type = "void*";
        kind = "stack_address";
        alignment = 8;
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
        base = 208;
        stride = 16;
    }

    variadic_state "gp_offset" {
        type = "u32";
        kind = "cursor_offset";
        cursor = "integer";
        stride = 1;
    }

    variadic_state "fp_offset" {
        type = "u32";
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
        action = "direct";
        bank = "integer";
        min_bits = 1;
        max_bits = 64;
        carrier_bits = 64;
    }

    rule "integer-wide" {
        match = ["integer"];
        action = "split";
        bank = "integer";
        min_bits = 65;
        max_bits = 128;
        unit_bits = 64;
        carrier_bits = 64;
    }

    rule "floating" {
        match = ["floating"];
        action = "direct";
        bank = "floating";
        min_bits = 32;
        max_bits = 128;
        requires_features = ["fp"];
    }

    # Without floating-point registers, floating values travel as integers.
    rule "floating-soft" {
        match = ["floating"];
        action = "split";
        bank = "integer";
        min_bits = 32;
        max_bits = 128;
        unit_bits = 64;
        carrier_bits = 64;
    }

    rule "vector" {
        match = ["vector"];
        action = "direct";
        bank = "floating";
        min_bits = 1;
        max_bits = 128;
        requires_features = ["simd"];
    }

    rule "vector-wide" {
        match = ["vector"];
        action = "split";
        bank = "floating";
        min_bits = 129;
        max_bits = 512;
        unit_bits = 128;
        requires_features = ["simd"];
    }

    rule "vector-arguments" {
        match = ["vector"];
        action = "coerce";
        bank = "integer";
        min_bits = 1;
        max_bits = 512;
        unit_bits = 64;
        applies_to = ["arguments"];
        forbids_features = ["simd"];
    }

    rule "vector-results" {
        match = ["vector"];
        action = "coerce";
        bank = "integer";
        min_bits = 1;
        max_bits = 256;
        unit_bits = 64;
        applies_to = ["results"];
        forbids_features = ["simd"];
    }

    rule "homogeneous" {
        match = ["aggregate", "array"];
        action = "flatten";
        uniform_members = true;
        max_members = 4;
        member_banks = ["floating"];
    }

    rule "aggregate-argument-registers" {
        match = ["aggregate", "array"];
        action = "flatten";
        min_bits = 1;
        max_bits = 512;
        unit_bits = 64;
        merge_banks = ["integer", "floating"];
        require_natural_alignment = true;
        applies_to = ["arguments"];
    }

    rule "aggregate-result-registers" {
        match = ["aggregate", "array"];
        action = "flatten";
        min_bits = 1;
        max_bits = 256;
        unit_bits = 64;
        merge_banks = ["integer", "floating"];
        require_natural_alignment = true;
        applies_to = ["results"];
    }

    rule "result-memory" {
        match = ["aggregate", "array", "vector"];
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

abi "el1" {
    architecture = "aarch64";
    interrupt = ["irq"];
    interrupt_return = ["eret"];
    entry_stack_residue = 0;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    call_clobbers = ["nzcv", "memory"];
}

abi "el1_nested" {
    inherits = "el1";
    interrupt = ["irq_nested"];
    save_exception_state = true;
}

# The AAPCS64 C ABI of GNU/Linux and ELF systems (lp64 in GCC's -mabi).
# Named and unnamed arguments travel alike. A homogeneous floating-point or
# short-vector aggregate (HFA, HVA) of up to four members takes one SIMD and
# floating-point register per member; any other record of up to 16 bytes
# takes one or two general registers, an even-numbered pair when it is
# 16-byte aligned, as a 128-bit integer does; a larger one is passed by
# reference and returned through x8. A value that does not fit the
# registers that remain goes on the stack, and so do all later values of
# its register class. Integer arguments narrower than 64 bits leave the
# register bits above them unspecified.
abi "aapcs64" {
    architecture = "aarch64";
    address_bits = 64;
    aliases = ["lp64"];
    llvm_calling_convention = "";
    gcc_calling_attribute = "";
    compilation_selectable = true;
    function_selectable = true;
    natural_alignment_limit = 16;
    argument_register_failure = "exhaust";
    result_register_failure = "error";
    stack_layout = "packed";
    writable_stack_arguments = true;
    argument_stack_base = 0;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 0;
    stack_order = ["arguments"];
    variadic_supported = true;
    variadic_save_banks = ["integer", "floating"];
    variadic_save_alignment = 16;
    variadic_va_list_bytes = 32;
    variadic_va_list_alignment = 8;
    call_clobbers = [
        "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7",
        "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15",
        "x16", "x17", "x18", "x30",
        "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7",
        "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23",
        "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31",
        "nzcv", "fpsr", "memory"
    ];
    call_preserved_views = [
        "d8", "d9", "d10", "d11", "d12", "d13", "d14", "d15"
    ];

    bank "integer" {
        class = "integer";
        cursor = "integer";
        register_bits = 64;
        arguments = ["x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7"];
        results = ["x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7"];
    }

    bank "floating" {
        class = "simd";
        cursor = "floating";
        register_bits = 128;
        arguments = ["v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7"];
        results = ["v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7"];
    }

    # The address of a result in memory, which takes no argument register.
    bank "result-address" {
        class = "integer";
        cursor = "result-address";
        register_bits = 64;
        arguments = ["x8"];
    }

    # The five states of a C va_list: the next stack argument, the ends of
    # the saved general and SIMD and floating-point argument registers, and
    # the negative offsets from those ends of the next saved register.
    variadic_state "__stack" {
        type = "void*";
        kind = "stack_address";
        alignment = 8;
        llvm_va_list_offset = 0;
    }

    variadic_state "__gr_top" {
        type = "void*";
        kind = "register_save_address";
        base = 64;
        llvm_va_list_offset = 8;
    }

    variadic_state "__vr_top" {
        type = "void*";
        kind = "register_save_address";
        base = 192;
        llvm_va_list_offset = 16;
    }

    variadic_state "__gr_offs" {
        type = "i32";
        kind = "cursor_offset";
        cursor = "integer";
        base = -64;
        stride = 8;
        limit = 8;
        llvm_va_list_offset = 24;
    }

    variadic_state "__vr_offs" {
        type = "i32";
        kind = "cursor_offset";
        cursor = "floating";
        base = -128;
        stride = 16;
        limit = 8;
        llvm_va_list_offset = 28;
    }

    # What C passes for a va_list: the address of a record of the five.
    variadic_state "va_list" {
        type = "void*";
        kind = "record_address";
        fields = ["__stack", "__gr_top", "__vr_top", "__gr_offs",
                  "__vr_offs"];
    }

    rule "zero" {
        match = ["zero"];
        action = "ignore";
    }

    rule "integer" {
        match = ["integer", "pointer"];
        action = "direct";
        bank = "integer";
        min_bits = 1;
        max_bits = 64;
        carrier_bits = 64;
    }

    rule "integer-wide" {
        match = ["integer"];
        action = "split";
        bank = "integer";
        min_bits = 65;
        max_bits = 128;
        unit_bits = 64;
        carrier_bits = 64;
        cursor_alignment = 2;
    }

    rule "floating" {
        match = ["floating"];
        action = "direct";
        bank = "floating";
        min_bits = 32;
        max_bits = 64;
        requires_features = ["fp"];
    }

    rule "floating-quad" {
        match = ["floating"];
        action = "direct";
        bank = "floating";
        min_bits = 128;
        max_bits = 128;
        requires_features = ["fp"];
    }

    rule "vector-short" {
        match = ["vector"];
        action = "direct";
        bank = "floating";
        min_bits = 64;
        max_bits = 64;
        requires_features = ["simd"];
    }

    rule "vector-quad" {
        match = ["vector"];
        action = "direct";
        bank = "floating";
        min_bits = 128;
        max_bits = 128;
        requires_features = ["simd"];
    }

    # On the stack, an HFA or HVA aligned above 16 bytes starts at a
    # 16-byte boundary.
    rule "homogeneous" {
        match = ["aggregate", "array"];
        action = "flatten";
        uniform_members = true;
        max_members = 4;
        member_banks = ["floating"];
        max_stack_alignment = 16;
    }

    rule "composite" {
        match = ["aggregate", "array", "vector"];
        action = "coerce";
        bank = "integer";
        min_bits = 1;
        max_bits = 128;
        unit_bits = 64;
        carrier_bits = 64;
        cursor_alignment = "value";
    }

    rule "composite-reference" {
        match = ["aggregate", "array", "vector"];
        action = "indirect";
        bank = "integer";
        min_bits = 129;
        applies_to = ["arguments"];
    }

    rule "composite-result-memory" {
        match = ["aggregate", "array", "vector"];
        action = "indirect";
        bank = "result-address";
        min_bits = 129;
        applies_to = ["results"];
    }

    # A record without bits takes nothing. No rule places a floating value
    # without floating-point registers, which GCC rejects too.
    rule "empty-record" {
        match = ["aggregate", "array"];
        action = "stack";
        applies_to = ["arguments"];
    }
}

# CPUs: an entry for every CPU name that GCC (aarch64-cores.def) or LLVM
# (AArch64Processors.td) accepts, and for each architecture level. Where
# both list a CPU, the entry has the features both give it: LLVM's Arm
# Cortex and Neoverse entries also list aes and sha2, and some sha3 and
# sm4, which those cores implement only as options. Another name of a CPU
# only inherits it. A CPU inherits the CPU of its line whose features it
# extends if LLVM schedules both alike, and an ext- entry holds the
# features it adds.

# Costs of arithmetic, logic, floating-point and SIMD instructions, in
# cycles, from the documents and measurements named at each group. A shared
# mnemonic takes the cost of the 64-bit integer form or of double precision,
# and a range its upper end. A group lists what differs from the Neoverse N1
# or from another group of its processors. Round reciprocal throughput
# up to a whole cycle. Use the unflushed floating-point latencies.

# Arm Neoverse N1 Software Optimization Guide, issue 5.0, section 3.
cpu "cost-neoverse-n1" {
    architecture = "aarch64";
    instruction "add" { latency = 1; }
    instruction "adds" { latency = 1; }
    instruction "sub" { latency = 1; }
    instruction "subs" { latency = 1; }
    instruction "cmp" { latency = 1; }
    instruction "cmn" { latency = 1; }
    instruction "neg" { latency = 1; }
    instruction "negs" { latency = 1; }
    instruction "adc" { latency = 1; }
    instruction "adcs" { latency = 1; }
    instruction "sbc" { latency = 1; }
    instruction "sbcs" { latency = 1; }
    instruction "and" { latency = 1; }
    instruction "ands" { latency = 1; }
    instruction "orr" { latency = 1; }
    instruction "eor" { latency = 1; }
    instruction "bic" { latency = 1; }
    instruction "orn" { latency = 1; }
    instruction "eon" { latency = 1; }
    instruction "mvn" { latency = 1; }
    instruction "tst" { latency = 1; }
    instruction "lsl" { latency = 1; }
    instruction "lsr" { latency = 1; }
    instruction "asr" { latency = 1; }
    instruction "ror" { latency = 1; }
    instruction "lslv" { latency = 1; }
    instruction "lsrv" { latency = 1; }
    instruction "asrv" { latency = 1; }
    instruction "rorv" { latency = 1; }
    instruction "sxtb" { latency = 1; }
    instruction "sxth" { latency = 1; }
    instruction "sxtw" { latency = 1; }
    instruction "uxtb" { latency = 1; }
    instruction "uxth" { latency = 1; }
    instruction "ubfx" { latency = 1; }
    instruction "sbfx" { latency = 1; }
    instruction "clz" { latency = 1; }
    instruction "rev" { latency = 1; }
    instruction "rev16" { latency = 1; }
    instruction "bfi" { latency = 2; }
    instruction "bfxil" { latency = 2; }
    instruction "mul" { latency = 4; }
    instruction "madd" { latency = 4; }
    instruction "msub" { latency = 4; }
    instruction "umulh" { latency = 5; }
    instruction "smulh" { latency = 5; }
    instruction "smull" { latency = 2; }
    instruction "umull" { latency = 2; }
    instruction "smaddl" { latency = 2; }
    instruction "umaddl" { latency = 2; }
    instruction "smsubl" { latency = 2; }
    instruction "umsubl" { latency = 2; }
    instruction "sdiv" { latency = 20; }
    instruction "udiv" { latency = 20; }
    instruction "fadd" { latency = 2; }
    instruction "fsub" { latency = 2; }
    instruction "fmin" { latency = 2; }
    instruction "fmax" { latency = 2; }
    instruction "fminnm" { latency = 2; }
    instruction "fmaxnm" { latency = 2; }
    instruction "fmul" { latency = 3; }
    instruction "fnmul" { latency = 3; }
    instruction "fmulx" { latency = 3; }
    instruction "fmadd" { latency = 4; }
    instruction "fmsub" { latency = 4; }
    instruction "fnmadd" { latency = 4; }
    instruction "fnmsub" { latency = 4; }
    instruction "fmadd/acc" { latency = 2; }
    instruction "fabs" { latency = 2; }
    instruction "fneg" { latency = 2; }
    instruction "fmov" { latency = 2; }
    instruction "fmov/in" { latency = 3; }
    instruction "fmov/out" { latency = 2; }
    instruction "fcsel" { latency = 2; }
    instruction "fcmp" { latency = 2; }
    instruction "fcmpe" { latency = 2; }
    instruction "fccmp" { latency = 2; }
    instruction "fccmpe" { latency = 2; }
    instruction "frintn" { latency = 3; }
    instruction "frinta" { latency = 3; }
    instruction "frintz" { latency = 3; }
    instruction "frintp" { latency = 3; }
    instruction "frintm" { latency = 3; }
    instruction "frinti" { latency = 3; }
    instruction "frintx" { latency = 3; }
    instruction "fcvt" { latency = 3; }
    instruction "scvtf" { latency = 6; }
    instruction "ucvtf" { latency = 6; }
    instruction "fcvtzs" { latency = 4; }
    instruction "fcvtzu" { latency = 4; }
    instruction "fcvtas" { latency = 4; }
    instruction "fcvtau" { latency = 4; }
    instruction "fcvtms" { latency = 4; }
    instruction "fcvtmu" { latency = 4; }
    instruction "fcvtps" { latency = 4; }
    instruction "fcvtpu" { latency = 4; }
    instruction "fcvtns" { latency = 4; }
    instruction "fcvtnu" { latency = 4; }
    instruction "fdiv" { latency = 15; issue = 7; }
    instruction "fdiv/s" { latency = 10; issue = 3; }
    instruction "fsqrt" { latency = 17; issue = 8; }
    instruction "fsqrt/s" { latency = 10; issue = 3; }
    instruction "fdiv/2s" { latency = 10; issue = 5; }
    instruction "fdiv/4s" { latency = 10; issue = 9; }
    instruction "fdiv/2d" { latency = 15; issue = 14; }
    instruction "add/v" { latency = 2; }
    instruction "sub/v" { latency = 2; }
    instruction "neg/v" { latency = 2; }
    instruction "urhadd" { latency = 2; }
    instruction "and/v" { latency = 2; }
    instruction "bic/v" { latency = 2; }
    instruction "eor/v" { latency = 2; }
    instruction "orr/v" { latency = 2; }
    instruction "orn/v" { latency = 2; }
    instruction "not" { latency = 2; }
    instruction "mov/v" { latency = 2; }
    instruction "bsl" { latency = 2; }
    instruction "bit" { latency = 2; }
    instruction "bif" { latency = 2; }
    instruction "cmeq" { latency = 2; }
    instruction "cmge" { latency = 2; }
    instruction "cmgt" { latency = 2; }
    instruction "cmhi" { latency = 2; }
    instruction "cmhs" { latency = 2; }
    instruction "cmle" { latency = 2; }
    instruction "cmlt" { latency = 2; }
    instruction "cmtst" { latency = 2; }
    instruction "clz/v" { latency = 2; }
    instruction "cnt" { latency = 2; }
    instruction "cls" { latency = 2; }
    instruction "abs" { latency = 2; }
    instruction "sqadd" { latency = 2; }
    instruction "uqadd" { latency = 2; }
    instruction "sqsub" { latency = 2; }
    instruction "uqsub" { latency = 2; }
    instruction "sabd" { latency = 2; }
    instruction "uabd" { latency = 2; }
    instruction "smax" { latency = 2; }
    instruction "smin" { latency = 2; }
    instruction "umax" { latency = 2; }
    instruction "umin" { latency = 2; }
    instruction "smaxp" { latency = 2; }
    instruction "sminp" { latency = 2; }
    instruction "umaxp" { latency = 2; }
    instruction "uminp" { latency = 2; }
    instruction "saddlp" { latency = 2; }
    instruction "uaddlp" { latency = 2; }
    instruction "addp" { latency = 2; }
    instruction "sadalp" { latency = 4; }
    instruction "uadalp" { latency = 4; }
    instruction "uadalp/acc" { latency = 1; }
    instruction "addv" { latency = 6; issue = 2; }
    instruction "sminv" { latency = 6; issue = 2; }
    instruction "smaxv" { latency = 6; issue = 2; }
    instruction "uminv" { latency = 6; issue = 2; }
    instruction "umaxv" { latency = 6; issue = 2; }
    instruction "reduce/4" { latency = 3; }
    instruction "reduce/8" { latency = 5; }
    instruction "mul/d" { latency = 4; }
    instruction "sqdmulh/d" { latency = 4; }
    instruction "sqrdmulh/d" { latency = 4; }
    instruction "mla/d" { latency = 4; }
    instruction "mls/d" { latency = 4; }
    instruction "mul/q" { latency = 5; issue = 2; }
    instruction "sqdmulh" { latency = 5; issue = 2; }
    instruction "sqrdmulh" { latency = 5; issue = 2; }
    instruction "mla" { latency = 5; issue = 2; }
    instruction "mls" { latency = 5; issue = 2; }
    instruction "smull/v" { latency = 4; }
    instruction "umull/v" { latency = 4; }
    instruction "smull2" { latency = 4; }
    instruction "umull2" { latency = 4; }
    instruction "smlal" { latency = 4; }
    instruction "umlal" { latency = 4; }
    instruction "smlsl" { latency = 4; }
    instruction "umlsl" { latency = 4; }
    instruction "smlal2" { latency = 4; }
    instruction "umlal2" { latency = 4; }
    instruction "smlsl2" { latency = 4; }
    instruction "umlsl2" { latency = 4; }
    instruction "sqdmull" { latency = 4; }
    instruction "sqdmull2" { latency = 4; }
    instruction "smlal/acc" { latency = 1; }
    instruction "mla/acc" { latency = 2; }
    instruction "shl" { latency = 2; }
    instruction "sshr" { latency = 2; }
    instruction "ushr" { latency = 2; }
    instruction "shrn" { latency = 2; }
    instruction "shrn2" { latency = 2; }
    instruction "uxtl" { latency = 2; }
    instruction "uxtl2" { latency = 2; }
    instruction "sxtl" { latency = 2; }
    instruction "sxtl2" { latency = 2; }
    instruction "rshrn" { latency = 4; }
    instruction "rshrn2" { latency = 4; }
    instruction "sshl/d" { latency = 2; }
    instruction "ushl/d" { latency = 2; }
    instruction "sshl" { latency = 2; }
    instruction "ushl" { latency = 2; }
    instruction "sqxtn" { latency = 4; }
    instruction "sqxtn2" { latency = 4; }
    instruction "sqxtun" { latency = 4; }
    instruction "sqxtun2" { latency = 4; }
    instruction "uqxtn" { latency = 4; }
    instruction "uqxtn2" { latency = 4; }
    instruction "xtn" { latency = 2; }
    instruction "xtn2" { latency = 2; }
    instruction "rev16/v" { latency = 2; }
    instruction "rev32/v" { latency = 2; }
    instruction "rev64" { latency = 2; }
    instruction "rbit/v" { latency = 2; }
    instruction "ext" { latency = 2; }
    instruction "zip1" { latency = 2; }
    instruction "zip2" { latency = 2; }
    instruction "uzp1" { latency = 2; }
    instruction "uzp2" { latency = 2; }
    instruction "trn1" { latency = 2; }
    instruction "trn2" { latency = 2; }
    instruction "movi" { latency = 2; }
    instruction "dup" { latency = 3; }
    instruction "dup/lane" { latency = 2; }
    instruction "ins" { latency = 2; }
    instruction "ins/gpr" { latency = 5; }
    instruction "umov" { latency = 2; }
    instruction "tbl" { latency = 2; }
    instruction "tbx" { latency = 2; }
    instruction "tbl/q" { latency = 2; }
    instruction "fmla" { latency = 4; }
    instruction "fmls" { latency = 4; }
    instruction "fmla/d" { latency = 4; }
    instruction "fmls/d" { latency = 4; }
    instruction "fmla/acc" { latency = 2; }
    instruction "fcmeq" { latency = 2; }
    instruction "fcmge" { latency = 2; }
    instruction "fcmgt" { latency = 2; }
    instruction "fcmle" { latency = 2; }
    instruction "fcmlt" { latency = 2; }
    instruction "faddp/d" { latency = 2; }
    instruction "faddp" { latency = 2; }
    instruction "fcvtl" { latency = 3; }
    instruction "fcvtl2" { latency = 3; }
    instruction "fcvtn" { latency = 3; }
    instruction "fcvtn2" { latency = 3; }
    instruction "scvtf/v" { latency = 3; }
    instruction "ucvtf/v" { latency = 3; }
    instruction "fcvtzs/v" { latency = 3; }
    instruction "fcvtzu/v" { latency = 3; }
    instruction "scvtf/4s" { latency = 4; issue = 2; }
    instruction "ucvtf/4s" { latency = 4; issue = 2; }
    instruction "fcvtzs/4s" { latency = 4; issue = 2; }
    instruction "fcvtzu/4s" { latency = 4; issue = 2; }
    instruction "frint/4s" { latency = 4; issue = 2; }
}

# Arm Cortex-A77 Software Optimization Guide, issue 4.0, section 3.
cpu "cost-cortex-a77" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "mul" { latency = 2; }
    instruction "madd" { latency = 2; }
    instruction "msub" { latency = 2; }
    instruction "umulh" { latency = 3; }
    instruction "smulh" { latency = 3; }
    instruction "frintn" { latency = 3; }
    instruction "frinta" { latency = 3; }
    instruction "frintz" { latency = 3; }
    instruction "frintp" { latency = 3; }
    instruction "frintm" { latency = 3; }
    instruction "frinti" { latency = 3; }
    instruction "frintx" { latency = 3; }
    instruction "scvtf" { latency = 6; }
    instruction "ucvtf" { latency = 6; }
    instruction "fcvtzs" { latency = 4; }
    instruction "fcvtzu" { latency = 4; }
    instruction "fcvtas" { latency = 4; }
    instruction "fcvtau" { latency = 4; }
    instruction "fcvtms" { latency = 4; }
    instruction "fcvtmu" { latency = 4; }
    instruction "fcvtps" { latency = 4; }
    instruction "fcvtpu" { latency = 4; }
    instruction "fcvtns" { latency = 4; }
    instruction "fcvtnu" { latency = 4; }
    instruction "fsqrt" { latency = 17; issue = 8; }
    instruction "fsqrt/s" { latency = 10; issue = 3; }
    instruction "addv" { latency = 6; issue = 2; }
    instruction "sminv" { latency = 6; issue = 2; }
    instruction "smaxv" { latency = 6; issue = 2; }
    instruction "uminv" { latency = 6; issue = 2; }
    instruction "umaxv" { latency = 6; issue = 2; }
    instruction "reduce/4" { latency = 3; }
    instruction "reduce/8" { latency = 5; }
    instruction "mul/q" { latency = 5; issue = 2; }
    instruction "sqdmulh" { latency = 5; issue = 2; }
    instruction "sqrdmulh" { latency = 5; issue = 2; }
    instruction "mla" { latency = 5; issue = 2; }
    instruction "mls" { latency = 5; issue = 2; }
    instruction "mla/acc" { latency = 2; }
}

# Arm Cortex-A78C Software Optimization Guide, issue 4.0, section 3. The
# guides of the Cortex-A710 through A725 and X925, C1-Pro, and Neoverse N2
# through V3AE differ by a cycle or two.
cpu "cost-cortex-a78" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "mul" { latency = 2; }
    instruction "madd" { latency = 2; }
    instruction "msub" { latency = 2; }
    instruction "umulh" { latency = 3; }
    instruction "smulh" { latency = 3; }
    instruction "frintn" { latency = 2; }
    instruction "frinta" { latency = 2; }
    instruction "frintz" { latency = 2; }
    instruction "frintp" { latency = 2; }
    instruction "frintm" { latency = 2; }
    instruction "frinti" { latency = 2; }
    instruction "frintx" { latency = 2; }
    instruction "scvtf" { latency = 3; }
    instruction "ucvtf" { latency = 3; }
    instruction "fcvtzs" { latency = 3; }
    instruction "fcvtzu" { latency = 3; }
    instruction "fcvtas" { latency = 3; }
    instruction "fcvtau" { latency = 3; }
    instruction "fcvtms" { latency = 3; }
    instruction "fcvtmu" { latency = 3; }
    instruction "fcvtps" { latency = 3; }
    instruction "fcvtpu" { latency = 3; }
    instruction "fcvtns" { latency = 3; }
    instruction "fcvtnu" { latency = 3; }
    instruction "fsqrt" { latency = 16; issue = 8; }
    instruction "fsqrt/s" { latency = 9; issue = 2; }
    instruction "addv" { latency = 4; issue = 2; }
    instruction "sminv" { latency = 4; issue = 2; }
    instruction "smaxv" { latency = 4; issue = 2; }
    instruction "uminv" { latency = 4; issue = 2; }
    instruction "umaxv" { latency = 4; issue = 2; }
    instruction "reduce/4" { latency = 2; }
    instruction "reduce/8" { latency = 4; }
    instruction "mul/q" { latency = 4; }
    instruction "sqdmulh" { latency = 4; }
    instruction "sqrdmulh" { latency = 4; }
    instruction "mla" { latency = 4; }
    instruction "mls" { latency = 4; }
    instruction "mla/acc" { latency = 1; }
}

# Arm Cortex-A57 Software Optimization Guide, UAN 0015B, section 3.
# Single-table TBL issue measured on Cortex-A57.
# The architecture default combines A57 integer and N1 floating-point
# and SIMD costs. A named tune supplies its own overrides.
cpu "cost-armv8" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "bfi" { latency = 2; }
    instruction "bfxil" { latency = 2; }
    instruction "mul" { latency = 5; }
    instruction "madd" { latency = 5; }
    instruction "msub" { latency = 5; }
    instruction "umulh" { latency = 6; }
    instruction "smulh" { latency = 6; }
    instruction "smull" { latency = 3; }
    instruction "umull" { latency = 3; }
    instruction "smaddl" { latency = 3; }
    instruction "umaddl" { latency = 3; }
    instruction "smsubl" { latency = 3; }
    instruction "umsubl" { latency = 3; }
    instruction "sdiv" { latency = 36; }
    instruction "udiv" { latency = 36; }
    instruction "lsl" { latency = 1; }
    instruction "lsr" { latency = 1; }
    instruction "asr" { latency = 1; }
    instruction "ror" { latency = 1; }
    instruction "sxtb" { latency = 1; }
    instruction "sxth" { latency = 1; }
    instruction "sxtw" { latency = 1; }
    instruction "uxtb" { latency = 1; }
    instruction "uxth" { latency = 1; }
    instruction "ubfx" { latency = 1; }
    instruction "sbfx" { latency = 1; }
}

cpu "cost-cortex-a57" {
    architecture = "aarch64";
    inherits = "cost-armv8";
    instruction "fadd" { latency = 5; }
    instruction "fsub" { latency = 5; }
    instruction "fmin" { latency = 5; }
    instruction "fmax" { latency = 5; }
    instruction "fminnm" { latency = 5; }
    instruction "fmaxnm" { latency = 5; }
    instruction "fmul" { latency = 6; }
    instruction "fnmul" { latency = 6; }
    instruction "fmulx" { latency = 6; }
    instruction "fmadd" { latency = 10; }
    instruction "fmsub" { latency = 10; }
    instruction "fnmadd" { latency = 10; }
    instruction "fnmsub" { latency = 10; }
    instruction "fmadd/acc" { latency = 4; }
    instruction "fabs" { latency = 3; }
    instruction "fneg" { latency = 3; }
    instruction "fmov" { latency = 3; }
    instruction "fmov/in" { latency = 5; }
    instruction "fmov/out" { latency = 5; }
    instruction "fcsel" { latency = 3; }
    instruction "fcmp" { latency = 3; }
    instruction "fcmpe" { latency = 3; }
    instruction "fccmp" { latency = 3; }
    instruction "fccmpe" { latency = 3; }
    instruction "frintn" { latency = 5; }
    instruction "frinta" { latency = 5; }
    instruction "frintz" { latency = 5; }
    instruction "frintp" { latency = 5; }
    instruction "frintm" { latency = 5; }
    instruction "frinti" { latency = 5; }
    instruction "frintx" { latency = 5; }
    instruction "fcvt" { latency = 5; }
    instruction "scvtf" { latency = 10; }
    instruction "ucvtf" { latency = 10; }
    instruction "fcvtzs" { latency = 10; }
    instruction "fcvtzu" { latency = 10; }
    instruction "fcvtas" { latency = 10; }
    instruction "fcvtau" { latency = 10; }
    instruction "fcvtms" { latency = 10; }
    instruction "fcvtmu" { latency = 10; }
    instruction "fcvtps" { latency = 10; }
    instruction "fcvtpu" { latency = 10; }
    instruction "fcvtns" { latency = 10; }
    instruction "fcvtnu" { latency = 10; }
    instruction "fdiv" { latency = 32; issue = 30; }
    instruction "fdiv/s" { latency = 17; issue = 8; }
    instruction "fsqrt" { latency = 32; issue = 30; }
    instruction "fsqrt/s" { latency = 17; issue = 8; }
    instruction "fdiv/2s" { latency = 17; issue = 15; }
    instruction "fdiv/4s" { latency = 34; issue = 30; }
    instruction "fdiv/2d" { latency = 64; issue = 60; }
    instruction "add/v" { latency = 3; }
    instruction "sub/v" { latency = 3; }
    instruction "neg/v" { latency = 3; }
    instruction "urhadd" { latency = 3; }
    instruction "and/v" { latency = 3; }
    instruction "bic/v" { latency = 3; }
    instruction "eor/v" { latency = 3; }
    instruction "orr/v" { latency = 3; }
    instruction "orn/v" { latency = 3; }
    instruction "not" { latency = 3; }
    instruction "mov/v" { latency = 3; }
    instruction "bsl" { latency = 3; }
    instruction "bit" { latency = 3; }
    instruction "bif" { latency = 3; }
    instruction "cmeq" { latency = 3; }
    instruction "cmge" { latency = 3; }
    instruction "cmgt" { latency = 3; }
    instruction "cmhi" { latency = 3; }
    instruction "cmhs" { latency = 3; }
    instruction "cmle" { latency = 3; }
    instruction "cmlt" { latency = 3; }
    instruction "cmtst" { latency = 3; }
    instruction "clz/v" { latency = 3; }
    instruction "cnt" { latency = 3; }
    instruction "cls" { latency = 3; }
    instruction "abs" { latency = 3; }
    instruction "sqadd" { latency = 3; }
    instruction "uqadd" { latency = 3; }
    instruction "sqsub" { latency = 3; }
    instruction "uqsub" { latency = 3; }
    instruction "sabd" { latency = 3; }
    instruction "uabd" { latency = 3; }
    instruction "smax" { latency = 3; }
    instruction "smin" { latency = 3; }
    instruction "umax" { latency = 3; }
    instruction "umin" { latency = 3; }
    instruction "smaxp" { latency = 3; }
    instruction "sminp" { latency = 3; }
    instruction "umaxp" { latency = 3; }
    instruction "uminp" { latency = 3; }
    instruction "saddlp" { latency = 3; }
    instruction "uaddlp" { latency = 3; }
    instruction "addp" { latency = 3; }
    instruction "addv" { latency = 8; issue = 2; }
    instruction "sminv" { latency = 8; issue = 2; }
    instruction "smaxv" { latency = 8; issue = 2; }
    instruction "uminv" { latency = 8; issue = 2; }
    instruction "umaxv" { latency = 8; issue = 2; }
    instruction "reduce/4" { latency = 4; }
    instruction "reduce/8" { latency = 7; }
    instruction "mul/d" { latency = 5; }
    instruction "sqdmulh/d" { latency = 5; }
    instruction "sqrdmulh/d" { latency = 5; }
    instruction "mla/d" { latency = 5; }
    instruction "mls/d" { latency = 5; }
    instruction "mul/q" { latency = 6; issue = 2; }
    instruction "sqdmulh" { latency = 6; issue = 2; }
    instruction "sqrdmulh" { latency = 6; issue = 2; }
    instruction "mla" { latency = 6; issue = 2; }
    instruction "mls" { latency = 6; issue = 2; }
    instruction "smull/v" { latency = 5; }
    instruction "umull/v" { latency = 5; }
    instruction "smull2" { latency = 5; }
    instruction "umull2" { latency = 5; }
    instruction "smlal" { latency = 5; }
    instruction "umlal" { latency = 5; }
    instruction "smlsl" { latency = 5; }
    instruction "umlsl" { latency = 5; }
    instruction "smlal2" { latency = 5; }
    instruction "umlal2" { latency = 5; }
    instruction "smlsl2" { latency = 5; }
    instruction "umlsl2" { latency = 5; }
    instruction "sqdmull" { latency = 5; }
    instruction "sqdmull2" { latency = 5; }
    instruction "shl" { latency = 3; }
    instruction "sshr" { latency = 3; }
    instruction "ushr" { latency = 3; }
    instruction "shrn" { latency = 3; }
    instruction "shrn2" { latency = 3; }
    instruction "uxtl" { latency = 3; }
    instruction "uxtl2" { latency = 3; }
    instruction "sxtl" { latency = 3; }
    instruction "sxtl2" { latency = 3; }
    instruction "sshl/d" { latency = 3; }
    instruction "ushl/d" { latency = 3; }
    instruction "sshl" { latency = 4; issue = 2; }
    instruction "ushl" { latency = 4; issue = 2; }
    instruction "xtn" { latency = 3; }
    instruction "xtn2" { latency = 3; }
    instruction "rev16/v" { latency = 3; }
    instruction "rev32/v" { latency = 3; }
    instruction "rev64" { latency = 3; }
    instruction "rbit/v" { latency = 3; }
    instruction "ext" { latency = 3; }
    instruction "zip1" { latency = 3; }
    instruction "zip2" { latency = 3; }
    instruction "uzp1" { latency = 3; }
    instruction "uzp2" { latency = 3; }
    instruction "trn1" { latency = 3; }
    instruction "trn2" { latency = 3; }
    instruction "movi" { latency = 3; }
    instruction "dup" { latency = 8; }
    instruction "dup/lane" { latency = 3; }
    instruction "ins" { latency = 3; }
    instruction "ins/gpr" { latency = 8; }
    instruction "umov" { latency = 6; }
    instruction "tbl" { latency = 3; }
    instruction "tbx" { latency = 3; }
    instruction "tbl/q" { latency = 6; issue = 2; }
    instruction "fmla" { latency = 10; }
    instruction "fmls" { latency = 10; }
    instruction "fmla/d" { latency = 9; }
    instruction "fmls/d" { latency = 9; }
    instruction "fmla/acc" { latency = 4; }
    instruction "fcmeq" { latency = 5; }
    instruction "fcmge" { latency = 5; }
    instruction "fcmgt" { latency = 5; }
    instruction "fcmle" { latency = 5; }
    instruction "fcmlt" { latency = 5; }
    instruction "faddp/d" { latency = 5; }
    instruction "faddp" { latency = 8; issue = 2; }
    instruction "fcvtl" { latency = 8; issue = 2; }
    instruction "fcvtl2" { latency = 8; issue = 2; }
    instruction "fcvtn" { latency = 8; issue = 2; }
    instruction "fcvtn2" { latency = 8; issue = 2; }
    instruction "scvtf/v" { latency = 5; }
    instruction "ucvtf/v" { latency = 5; }
    instruction "fcvtzs/v" { latency = 5; }
    instruction "fcvtzu/v" { latency = 5; }
    instruction "scvtf/4s" { latency = 5; }
    instruction "ucvtf/4s" { latency = 5; }
    instruction "fcvtzs/4s" { latency = 5; }
    instruction "fcvtzu/4s" { latency = 5; }
    instruction "frint/4s" { latency = 5; }
}

# Arm Cortex-A75 Software Optimization Guide, issue 3.0, section 3.
cpu "cost-cortex-a75" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "bfi" { latency = 1; }
    instruction "bfxil" { latency = 1; }
    instruction "clz" { latency = 2; }
    instruction "mul" { latency = 4; }
    instruction "madd" { latency = 4; }
    instruction "msub" { latency = 4; }
    instruction "umulh" { latency = 6; }
    instruction "smulh" { latency = 6; }
    instruction "smull" { latency = 3; }
    instruction "umull" { latency = 3; }
    instruction "smaddl" { latency = 3; }
    instruction "umaddl" { latency = 3; }
    instruction "smsubl" { latency = 3; }
    instruction "umsubl" { latency = 3; }
    instruction "sdiv" { latency = 20; }
    instruction "udiv" { latency = 20; }
    instruction "fadd" { latency = 3; }
    instruction "fsub" { latency = 3; }
    instruction "fmin" { latency = 3; }
    instruction "fmax" { latency = 3; }
    instruction "fminnm" { latency = 3; }
    instruction "fmaxnm" { latency = 3; }
    instruction "fmul" { latency = 3; }
    instruction "fnmul" { latency = 3; }
    instruction "fmulx" { latency = 3; }
    instruction "fmadd" { latency = 5; }
    instruction "fmsub" { latency = 5; }
    instruction "fnmadd" { latency = 5; }
    instruction "fnmsub" { latency = 5; }
    instruction "fmadd/acc" { latency = 3; }
    instruction "fabs" { latency = 2; }
    instruction "fneg" { latency = 2; }
    instruction "fmov" { latency = 3; }
    instruction "fmov/in" { latency = 4; }
    instruction "fmov/out" { latency = 4; }
    instruction "fcsel" { latency = 2; }
    instruction "fcmp" { latency = 3; }
    instruction "fcmpe" { latency = 3; }
    instruction "fccmp" { latency = 3; }
    instruction "fccmpe" { latency = 3; }
    instruction "frintn" { latency = 3; }
    instruction "frinta" { latency = 3; }
    instruction "frintz" { latency = 3; }
    instruction "frintp" { latency = 3; }
    instruction "frintm" { latency = 3; }
    instruction "frinti" { latency = 3; }
    instruction "frintx" { latency = 3; }
    instruction "fcvt" { latency = 3; }
    instruction "scvtf" { latency = 6; }
    instruction "ucvtf" { latency = 6; }
    instruction "fcvtzs" { latency = 5; }
    instruction "fcvtzu" { latency = 5; }
    instruction "fcvtas" { latency = 5; }
    instruction "fcvtau" { latency = 5; }
    instruction "fcvtms" { latency = 5; }
    instruction "fcvtmu" { latency = 5; }
    instruction "fcvtps" { latency = 5; }
    instruction "fcvtpu" { latency = 5; }
    instruction "fcvtns" { latency = 5; }
    instruction "fcvtnu" { latency = 5; }
    instruction "fdiv" { latency = 15; issue = 15; }
    instruction "fdiv/s" { latency = 10; issue = 5; }
    instruction "fsqrt" { latency = 18; issue = 18; }
    instruction "fsqrt/s" { latency = 11; issue = 6; }
    instruction "fdiv/2s" { latency = 10; issue = 10; }
    instruction "fdiv/4s" { latency = 20; issue = 20; }
    instruction "fdiv/2d" { latency = 15; issue = 15; }
    instruction "add/v" { latency = 3; }
    instruction "sub/v" { latency = 3; }
    instruction "neg/v" { latency = 3; }
    instruction "urhadd" { latency = 3; }
    instruction "and/v" { latency = 3; }
    instruction "bic/v" { latency = 3; }
    instruction "eor/v" { latency = 3; }
    instruction "orr/v" { latency = 3; }
    instruction "orn/v" { latency = 3; }
    instruction "not" { latency = 3; }
    instruction "mov/v" { latency = 3; }
    instruction "bsl" { latency = 3; }
    instruction "bit" { latency = 3; }
    instruction "bif" { latency = 3; }
    instruction "cmeq" { latency = 3; }
    instruction "cmge" { latency = 3; }
    instruction "cmgt" { latency = 3; }
    instruction "cmhi" { latency = 3; }
    instruction "cmhs" { latency = 3; }
    instruction "cmle" { latency = 3; }
    instruction "cmlt" { latency = 3; }
    instruction "cmtst" { latency = 3; }
    instruction "clz/v" { latency = 3; }
    instruction "cnt" { latency = 3; }
    instruction "cls" { latency = 3; }
    instruction "abs" { latency = 3; }
    instruction "sqadd" { latency = 3; }
    instruction "uqadd" { latency = 3; }
    instruction "sqsub" { latency = 3; }
    instruction "uqsub" { latency = 3; }
    instruction "sabd" { latency = 3; }
    instruction "uabd" { latency = 3; }
    instruction "smax" { latency = 3; }
    instruction "smin" { latency = 3; }
    instruction "umax" { latency = 3; }
    instruction "umin" { latency = 3; }
    instruction "smaxp" { latency = 3; }
    instruction "sminp" { latency = 3; }
    instruction "umaxp" { latency = 3; }
    instruction "uminp" { latency = 3; }
    instruction "saddlp" { latency = 3; }
    instruction "uaddlp" { latency = 3; }
    instruction "addp" { latency = 3; }
    instruction "addv" { latency = 6; issue = 2; }
    instruction "sminv" { latency = 6; issue = 2; }
    instruction "smaxv" { latency = 6; issue = 2; }
    instruction "uminv" { latency = 6; issue = 2; }
    instruction "umaxv" { latency = 6; issue = 2; }
    instruction "reduce/4" { latency = 3; }
    instruction "reduce/8" { latency = 6; }
    instruction "mul/d" { latency = 4; }
    instruction "sqdmulh/d" { latency = 4; }
    instruction "sqrdmulh/d" { latency = 4; }
    instruction "mla/d" { latency = 4; }
    instruction "mls/d" { latency = 4; }
    instruction "mul/q" { latency = 5; issue = 2; }
    instruction "sqdmulh" { latency = 5; issue = 2; }
    instruction "sqrdmulh" { latency = 5; issue = 2; }
    instruction "mla" { latency = 5; issue = 2; }
    instruction "mls" { latency = 5; issue = 2; }
    instruction "smull/v" { latency = 4; }
    instruction "umull/v" { latency = 4; }
    instruction "smull2" { latency = 4; }
    instruction "umull2" { latency = 4; }
    instruction "smlal" { latency = 4; }
    instruction "umlal" { latency = 4; }
    instruction "smlsl" { latency = 4; }
    instruction "umlsl" { latency = 4; }
    instruction "smlal2" { latency = 4; }
    instruction "umlal2" { latency = 4; }
    instruction "smlsl2" { latency = 4; }
    instruction "umlsl2" { latency = 4; }
    instruction "sqdmull" { latency = 4; }
    instruction "sqdmull2" { latency = 4; }
    instruction "shl" { latency = 3; }
    instruction "sshr" { latency = 3; }
    instruction "ushr" { latency = 3; }
    instruction "shrn" { latency = 3; }
    instruction "shrn2" { latency = 3; }
    instruction "uxtl" { latency = 3; }
    instruction "uxtl2" { latency = 3; }
    instruction "sxtl" { latency = 3; }
    instruction "sxtl2" { latency = 3; }
    instruction "sshl/d" { latency = 3; }
    instruction "ushl/d" { latency = 3; }
    instruction "sshl" { latency = 4; issue = 2; }
    instruction "ushl" { latency = 4; issue = 2; }
    instruction "xtn" { latency = 3; }
    instruction "xtn2" { latency = 3; }
    instruction "rev16/v" { latency = 2; }
    instruction "rev32/v" { latency = 2; }
    instruction "rev64" { latency = 2; }
    instruction "rbit/v" { latency = 2; }
    instruction "ext" { latency = 2; }
    instruction "zip1" { latency = 2; }
    instruction "zip2" { latency = 2; }
    instruction "uzp1" { latency = 2; }
    instruction "uzp2" { latency = 2; }
    instruction "trn1" { latency = 2; }
    instruction "trn2" { latency = 2; }
    instruction "movi" { latency = 2; }
    instruction "dup" { latency = 8; }
    instruction "dup/lane" { latency = 2; }
    instruction "ins" { latency = 2; }
    instruction "ins/gpr" { latency = 7; }
    instruction "umov" { latency = 4; }
    instruction "tbl" { latency = 3; }
    instruction "tbx" { latency = 3; }
    instruction "tbl/q" { latency = 6; issue = 2; }
    instruction "fmla" { latency = 5; }
    instruction "fmls" { latency = 5; }
    instruction "fmla/d" { latency = 5; }
    instruction "fmls/d" { latency = 5; }
    instruction "fmla/acc" { latency = 3; }
    instruction "fcmeq" { latency = 3; }
    instruction "fcmge" { latency = 3; }
    instruction "fcmgt" { latency = 3; }
    instruction "fcmle" { latency = 3; }
    instruction "fcmlt" { latency = 3; }
    instruction "faddp/d" { latency = 3; }
    instruction "faddp" { latency = 5; }
    instruction "fcvtl" { latency = 3; }
    instruction "fcvtl2" { latency = 3; }
    instruction "fcvtn" { latency = 3; }
    instruction "fcvtn2" { latency = 3; }
    instruction "scvtf/v" { latency = 3; }
    instruction "ucvtf/v" { latency = 3; }
    instruction "fcvtzs/v" { latency = 3; }
    instruction "fcvtzu/v" { latency = 3; }
    instruction "scvtf/4s" { latency = 4; issue = 2; }
    instruction "ucvtf/4s" { latency = 4; issue = 2; }
    instruction "fcvtzs/4s" { latency = 4; issue = 2; }
    instruction "fcvtzu/4s" { latency = 4; issue = 2; }
    instruction "frint/4s" { latency = 4; issue = 2; }
}

# Arm Cortex-A55 Software Optimization Guide, issue 4.0, section 4.
cpu "cost-cortex-a55" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "lsl" { latency = 2; }
    instruction "lsr" { latency = 2; }
    instruction "asr" { latency = 2; }
    instruction "ror" { latency = 2; }
    instruction "sxtw" { latency = 2; }
    instruction "ubfx" { latency = 2; }
    instruction "sbfx" { latency = 2; }
    instruction "bfi" { latency = 2; }
    instruction "bfxil" { latency = 2; }
    instruction "mul" { latency = 5; }
    instruction "madd" { latency = 5; }
    instruction "msub" { latency = 5; }
    instruction "umulh" { latency = 6; }
    instruction "smulh" { latency = 6; }
    instruction "smull" { latency = 3; }
    instruction "umull" { latency = 3; }
    instruction "smaddl" { latency = 3; }
    instruction "umaddl" { latency = 3; }
    instruction "smsubl" { latency = 3; }
    instruction "umsubl" { latency = 3; }
    instruction "sxtb" { latency = 1; }
    instruction "sxth" { latency = 1; }
    instruction "uxtb" { latency = 1; }
    instruction "uxth" { latency = 1; }
    instruction "fadd" { latency = 4; }
    instruction "fsub" { latency = 4; }
    instruction "fmin" { latency = 4; }
    instruction "fmax" { latency = 4; }
    instruction "fminnm" { latency = 4; }
    instruction "fmaxnm" { latency = 4; }
    instruction "fmul" { latency = 4; }
    instruction "fnmul" { latency = 4; }
    instruction "fmulx" { latency = 4; }
    instruction "fmadd" { latency = 4; }
    instruction "fmsub" { latency = 4; }
    instruction "fnmadd" { latency = 4; }
    instruction "fnmsub" { latency = 4; }
    instruction "fmadd/acc" { latency = 4; }
    instruction "fabs" { latency = 4; }
    instruction "fneg" { latency = 4; }
    instruction "fmov" { latency = 1; }
    instruction "fmov/in" { latency = 2; }
    instruction "fmov/out" { latency = 1; }
    instruction "fcmp" { latency = 1; }
    instruction "fcmpe" { latency = 1; }
    instruction "fccmp" { latency = 1; }
    instruction "fccmpe" { latency = 1; }
    instruction "frintn" { latency = 4; }
    instruction "frinta" { latency = 4; }
    instruction "frintz" { latency = 4; }
    instruction "frintp" { latency = 4; }
    instruction "frintm" { latency = 4; }
    instruction "frinti" { latency = 4; }
    instruction "frintx" { latency = 4; }
    instruction "fcvt" { latency = 4; }
    instruction "scvtf" { latency = 5; }
    instruction "ucvtf" { latency = 5; }
    instruction "fcvtzs" { latency = 3; }
    instruction "fcvtzu" { latency = 3; }
    instruction "fcvtas" { latency = 3; }
    instruction "fcvtau" { latency = 3; }
    instruction "fcvtms" { latency = 3; }
    instruction "fcvtmu" { latency = 3; }
    instruction "fcvtps" { latency = 3; }
    instruction "fcvtpu" { latency = 3; }
    instruction "fcvtns" { latency = 3; }
    instruction "fcvtnu" { latency = 3; }
    instruction "fdiv" { latency = 22; issue = 19; }
    instruction "fdiv/s" { latency = 13; issue = 10; }
    instruction "fsqrt" { latency = 22; issue = 19; }
    instruction "fsqrt/s" { latency = 12; issue = 9; }
    instruction "fdiv/2s" { latency = 13; issue = 10; }
    instruction "fdiv/4s" { latency = 13; issue = 10; }
    instruction "fdiv/2d" { latency = 22; issue = 19; }
    instruction "and/v" { latency = 1; }
    instruction "bic/v" { latency = 1; }
    instruction "eor/v" { latency = 1; }
    instruction "orr/v" { latency = 1; }
    instruction "orn/v" { latency = 1; }
    instruction "not" { latency = 1; }
    instruction "cmtst" { latency = 3; }
    instruction "abs" { latency = 3; }
    instruction "sqadd" { latency = 3; }
    instruction "uqadd" { latency = 3; }
    instruction "sqsub" { latency = 3; }
    instruction "uqsub" { latency = 3; }
    instruction "sabd" { latency = 3; }
    instruction "uabd" { latency = 3; }
    instruction "saddlp" { latency = 3; }
    instruction "uaddlp" { latency = 3; }
    instruction "addp" { latency = 3; }
    instruction "sadalp" { latency = 4; issue = 2; }
    instruction "uadalp" { latency = 4; issue = 2; }
    instruction "uadalp/acc" { latency = 4; }
    instruction "addv" { latency = 3; }
    instruction "sminv" { latency = 4; }
    instruction "smaxv" { latency = 4; }
    instruction "uminv" { latency = 4; }
    instruction "umaxv" { latency = 4; }
    instruction "reduce/8" { latency = 3; }
    instruction "mul/q" { latency = 4; }
    instruction "sqdmulh" { latency = 4; }
    instruction "sqrdmulh" { latency = 4; }
    instruction "mla" { latency = 4; }
    instruction "mls" { latency = 4; }
    instruction "mla/acc" { latency = 1; }
    instruction "rshrn" { latency = 3; }
    instruction "rshrn2" { latency = 3; }
    instruction "movi" { latency = 1; }
    instruction "dup" { latency = 3; }
    instruction "ins/gpr" { latency = 2; }
    instruction "umov" { latency = 2; }
    instruction "fmla" { latency = 4; }
    instruction "fmls" { latency = 4; }
    instruction "fmla/d" { latency = 4; }
    instruction "fmls/d" { latency = 4; }
    instruction "fmla/acc" { latency = 4; }
    instruction "faddp/d" { latency = 4; }
    instruction "faddp" { latency = 4; }
    instruction "fcvtl" { latency = 4; }
    instruction "fcvtl2" { latency = 4; }
    instruction "fcvtn" { latency = 4; }
    instruction "fcvtn2" { latency = 4; }
    instruction "scvtf/v" { latency = 4; }
    instruction "ucvtf/v" { latency = 4; }
    instruction "fcvtzs/v" { latency = 4; }
    instruction "fcvtzu/v" { latency = 4; }
    instruction "scvtf/4s" { latency = 4; }
    instruction "ucvtf/4s" { latency = 4; }
    instruction "fcvtzs/4s" { latency = 4; }
    instruction "fcvtzu/4s" { latency = 4; }
    instruction "frint/4s" { latency = 4; }
}

# Cortex-A53, measured with dependent and independent instruction streams.
# Unmeasured integer cycles from the Cortex-A55.
cpu "cost-integer-a53" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "lsl" { latency = 2; }
    instruction "lsr" { latency = 2; }
    instruction "asr" { latency = 2; }
    instruction "ror" { latency = 2; }
    instruction "sxtb" { latency = 2; }
    instruction "sxth" { latency = 2; }
    instruction "sxtw" { latency = 2; }
    instruction "uxtb" { latency = 2; }
    instruction "uxth" { latency = 2; }
    instruction "ubfx" { latency = 2; }
    instruction "sbfx" { latency = 2; }
    instruction "bfi" { latency = 2; }
    instruction "bfxil" { latency = 2; }
    instruction "mul" { latency = 4; }
    instruction "madd" { latency = 4; }
    instruction "msub" { latency = 4; }
    instruction "umulh" { latency = 6; }
    instruction "smulh" { latency = 6; }
    instruction "smull" { latency = 3; }
    instruction "umull" { latency = 3; }
    instruction "smaddl" { latency = 3; }
    instruction "umaddl" { latency = 3; }
    instruction "smsubl" { latency = 3; }
    instruction "umsubl" { latency = 3; }
    instruction "sdiv" { latency = 20; }
    instruction "udiv" { latency = 20; }
}

cpu "cost-cortex-a53" {
    # With no intervening instructions the next accumulation can
    # take a product directly. A gap loses this forwarding path.
    instruction "smull/acc" { latency = 1; }
    instruction "fmul/acc" { latency = 1; }
    architecture = "aarch64";
    inherits = "cost-integer-a53";
    instruction "fadd" { latency = 4; }
    instruction "fsub" { latency = 4; }
    instruction "fmin" { latency = 4; }
    instruction "fmax" { latency = 4; }
    instruction "fminnm" { latency = 4; }
    instruction "fmaxnm" { latency = 4; }
    instruction "fmul" { latency = 4; }
    instruction "fnmul" { latency = 4; }
    instruction "fmulx" { latency = 4; }
    instruction "fmadd" { latency = 8; }
    instruction "fmsub" { latency = 8; }
    instruction "fnmadd" { latency = 8; }
    instruction "fnmsub" { latency = 8; }
    instruction "fmadd/acc" { latency = 5; }
    instruction "fabs" { latency = 4; }
    instruction "fneg" { latency = 4; }
    instruction "fmov" { latency = 1; }
    instruction "fmov/in" { latency = 2; }
    instruction "fmov/out" { latency = 1; }
    instruction "fcmp" { latency = 1; }
    instruction "fcmpe" { latency = 1; }
    instruction "fccmp" { latency = 1; }
    instruction "fccmpe" { latency = 1; }
    instruction "frintn" { latency = 4; }
    instruction "frinta" { latency = 4; }
    instruction "frintz" { latency = 4; }
    instruction "frintp" { latency = 4; }
    instruction "frintm" { latency = 4; }
    instruction "frinti" { latency = 4; }
    instruction "frintx" { latency = 4; }
    instruction "fcvt" { latency = 4; }
    instruction "scvtf" { latency = 4; }
    instruction "ucvtf" { latency = 4; }
    instruction "fcvtzs" { latency = 3; }
    instruction "fcvtzu" { latency = 3; }
    instruction "fcvtas" { latency = 3; }
    instruction "fcvtau" { latency = 3; }
    instruction "fcvtms" { latency = 3; }
    instruction "fcvtmu" { latency = 3; }
    instruction "fcvtps" { latency = 3; }
    instruction "fcvtpu" { latency = 3; }
    instruction "fcvtns" { latency = 3; }
    instruction "fcvtnu" { latency = 3; }
    instruction "fdiv" { latency = 23; issue = 20; }
    instruction "fdiv/s" { latency = 14; issue = 11; }
    instruction "fsqrt" { latency = 22; issue = 19; }
    instruction "fsqrt/s" { latency = 12; issue = 9; }
    instruction "fdiv/2s" { latency = 14; issue = 11; }
    instruction "fdiv/4s" { latency = 14; issue = 11; }
    instruction "fdiv/2d" { latency = 23; issue = 20; }
    instruction "and/v" { latency = 1; }
    instruction "bic/v" { latency = 1; }
    instruction "eor/v" { latency = 1; }
    instruction "orr/v" { latency = 1; }
    instruction "orn/v" { latency = 1; }
    instruction "not" { latency = 1; }
    instruction "cmtst" { latency = 3; }
    instruction "abs" { latency = 3; }
    instruction "sqadd" { latency = 3; }
    instruction "uqadd" { latency = 3; }
    instruction "sqsub" { latency = 3; }
    instruction "uqsub" { latency = 3; }
    instruction "sabd" { latency = 3; }
    instruction "uabd" { latency = 3; }
    instruction "saddlp" { latency = 3; }
    instruction "uaddlp" { latency = 3; }
    instruction "addp" { latency = 3; }
    instruction "sadalp" { latency = 4; issue = 2; }
    instruction "uadalp" { latency = 4; issue = 2; }
    instruction "uadalp/acc" { latency = 2; }
    instruction "addv" { latency = 3; }
    instruction "sminv" { latency = 4; }
    instruction "smaxv" { latency = 4; }
    instruction "uminv" { latency = 4; }
    instruction "umaxv" { latency = 4; }
    instruction "reduce/8" { latency = 3; }
    instruction "mul/q" { latency = 4; }
    instruction "sqdmulh" { latency = 4; }
    instruction "sqrdmulh" { latency = 4; }
    instruction "mla" { latency = 4; }
    instruction "mls" { latency = 4; }
    instruction "mla/acc" { latency = 1; }
    instruction "rshrn" { latency = 3; }
    instruction "rshrn2" { latency = 3; }
    instruction "movi" { latency = 1; }
    instruction "dup" { latency = 2; }
    instruction "ins/gpr" { latency = 2; }
    instruction "umov" { latency = 3; }
    instruction "fmla" { latency = 8; }
    instruction "fmls" { latency = 8; }
    instruction "fmla/d" { latency = 8; }
    instruction "fmls/d" { latency = 8; }
    instruction "fmla/acc" { latency = 5; }
    instruction "faddp/d" { latency = 4; }
    instruction "faddp" { latency = 4; }
    instruction "fcvtl" { latency = 4; }
    instruction "fcvtl2" { latency = 4; }
    instruction "fcvtn" { latency = 4; }
    instruction "fcvtn2" { latency = 4; }
    instruction "scvtf/v" { latency = 4; }
    instruction "ucvtf/v" { latency = 4; }
    instruction "fcvtzs/v" { latency = 4; }
    instruction "fcvtzu/v" { latency = 4; }
    instruction "scvtf/4s" { latency = 4; }
    instruction "ucvtf/4s" { latency = 4; }
    instruction "fcvtzs/4s" { latency = 4; }
    instruction "fcvtzu/4s" { latency = 4; }
    instruction "frint/4s" { latency = 4; }
}

# Dougall Johnson's measurements of the M1's Firestorm cores,
# dougallj.github.io/applecpu.
cpu "cost-apple-m1" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "bfi" { latency = 1; }
    instruction "bfxil" { latency = 1; }
    instruction "mul" { latency = 3; }
    instruction "madd" { latency = 3; }
    instruction "msub" { latency = 3; }
    instruction "umulh" { latency = 3; }
    instruction "smulh" { latency = 3; }
    instruction "smull" { latency = 3; }
    instruction "umull" { latency = 3; }
    instruction "smaddl" { latency = 3; }
    instruction "umaddl" { latency = 3; }
    instruction "smsubl" { latency = 3; }
    instruction "umsubl" { latency = 3; }
    instruction "sdiv" { latency = 9; }
    instruction "udiv" { latency = 9; }
    instruction "fdiv" { latency = 10; }
    instruction "fsqrt" { latency = 13; }
    instruction "fmul" { latency = 4; }
    instruction "fmadd" { latency = 4; }
    instruction "fmsub" { latency = 4; }
    instruction "fnmadd" { latency = 4; }
    instruction "fnmsub" { latency = 4; }
    instruction "fadd" { latency = 3; }
    instruction "fsub" { latency = 3; }
    instruction "fcvtzs" { latency = 13; }
    instruction "fcvtzu" { latency = 13; }
    instruction "scvtf" { latency = 13; }
    instruction "ucvtf" { latency = 13; }
    instruction "dup" { latency = 12; }
    instruction "umov" { latency = 10; }
    instruction "sdiv/w" { latency = 8; issue = 2; minimum_latency = 7; }
    instruction "sdiv/x" { latency = 9; issue = 2; minimum_latency = 7; }
    instruction "udiv/w" { latency = 8; issue = 2; minimum_latency = 7; }
    instruction "udiv/x" { latency = 9; issue = 2; minimum_latency = 7; }
}

# Fujitsu A64FX Microarchitecture Manual 1.6, tables 16-1 and 16-2.
cpu "cost-a64fx" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "lslv" { latency = 2; }
    instruction "lsrv" { latency = 2; }
    instruction "asrv" { latency = 2; }
    instruction "rorv" { latency = 2; }
    instruction "clz" { latency = 2; }
    instruction "bfi" { latency = 4; }
    instruction "bfxil" { latency = 4; }
    instruction "mul" { latency = 5; }
    instruction "madd" { latency = 5; }
    instruction "msub" { latency = 5; }
    instruction "umulh" { latency = 5; }
    instruction "smulh" { latency = 5; }
    instruction "smull" { latency = 5; }
    instruction "umull" { latency = 5; }
    instruction "smaddl" { latency = 5; }
    instruction "umaddl" { latency = 5; }
    instruction "smsubl" { latency = 5; }
    instruction "umsubl" { latency = 5; }
    instruction "sdiv" { latency = 42; }
    instruction "udiv" { latency = 42; }
    instruction "fdiv" { latency = 43; }
    instruction "fsqrt" { latency = 43; }
    instruction "fmul" { latency = 9; }
    instruction "fmadd" { latency = 9; }
    instruction "fmsub" { latency = 9; }
    instruction "fnmadd" { latency = 9; }
    instruction "fnmsub" { latency = 9; }
    instruction "fadd" { latency = 9; }
    instruction "fsub" { latency = 9; }
    instruction "fabs" { latency = 4; }
    instruction "fneg" { latency = 4; }
    instruction "fcmp" { latency = 4; }
    instruction "fcmpe" { latency = 4; }
    instruction "fccmp" { latency = 4; }
    instruction "fccmpe" { latency = 4; }
    instruction "fcvt" { latency = 9; }
    instruction "fcvtzs" { latency = 15; }
    instruction "fcvtzu" { latency = 15; }
    instruction "scvtf" { latency = 13; }
    instruction "ucvtf" { latency = 13; }
    instruction "movi" { latency = 4; }
    instruction "dup" { latency = 10; }
    instruction "umov" { latency = 25; }
    instruction "sdiv/w" { latency = 26; issue = 26; minimum_latency = 9; minimum_issue = 9; }
    instruction "sdiv/x" { latency = 42; issue = 42; minimum_latency = 9; minimum_issue = 9; }
    instruction "udiv/w" { latency = 25; issue = 25; minimum_latency = 9; minimum_issue = 9; }
    instruction "udiv/x" { latency = 41; issue = 41; minimum_latency = 9; minimum_issue = 9; }
}

# No published latencies: estimates, as GCC tunes for the Ampere-1.
cpu "cost-ampere1" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "bfi" { latency = 1; }
    instruction "bfxil" { latency = 1; }
    instruction "lslv" { latency = 2; }
    instruction "lsrv" { latency = 2; }
    instruction "asrv" { latency = 2; }
    instruction "rorv" { latency = 2; }
    instruction "dup" { latency = 2; }
    instruction "umulh" { latency = 4; }
    instruction "smulh" { latency = 4; }
    instruction "smull" { latency = 4; }
    instruction "umull" { latency = 4; }
    instruction "madd" { latency = 5; }
    instruction "msub" { latency = 5; }
    instruction "smaddl" { latency = 5; }
    instruction "umaddl" { latency = 5; }
    instruction "smsubl" { latency = 5; }
    instruction "umsubl" { latency = 5; }
    instruction "fmul" { latency = 6; }
    instruction "fmadd" { latency = 6; }
    instruction "fmsub" { latency = 6; }
    instruction "fnmadd" { latency = 6; }
    instruction "fnmsub" { latency = 6; }
    instruction "fadd" { latency = 6; }
    instruction "fsub" { latency = 6; }
    instruction "fabs" { latency = 6; }
    instruction "fneg" { latency = 6; }
    instruction "fcmp" { latency = 6; }
    instruction "fcmpe" { latency = 6; }
    instruction "fccmp" { latency = 6; }
    instruction "fccmpe" { latency = 6; }
    instruction "fcvt" { latency = 6; }
    instruction "fcvtzs" { latency = 7; }
    instruction "fcvtzu" { latency = 7; }
    instruction "scvtf" { latency = 7; }
    instruction "ucvtf" { latency = 7; }
    instruction "sdiv" { latency = 35; }
    instruction "udiv" { latency = 35; }
    instruction "fdiv" { latency = 35; }
    instruction "fsqrt" { latency = 35; }
}

# No published latencies: estimates, as GCC tunes for the Ampere-1A.
cpu "cost-ampere1a" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "bfi" { latency = 1; }
    instruction "bfxil" { latency = 1; }
    instruction "lslv" { latency = 2; }
    instruction "lsrv" { latency = 2; }
    instruction "asrv" { latency = 2; }
    instruction "rorv" { latency = 2; }
    instruction "dup" { latency = 2; }
    instruction "umulh" { latency = 4; }
    instruction "smulh" { latency = 4; }
    instruction "smull" { latency = 4; }
    instruction "umull" { latency = 4; }
    instruction "madd" { latency = 5; }
    instruction "msub" { latency = 5; }
    instruction "smaddl" { latency = 5; }
    instruction "umaddl" { latency = 5; }
    instruction "smsubl" { latency = 5; }
    instruction "umsubl" { latency = 5; }
    instruction "fmul" { latency = 6; }
    instruction "fmadd" { latency = 6; }
    instruction "fmsub" { latency = 6; }
    instruction "fnmadd" { latency = 6; }
    instruction "fnmsub" { latency = 6; }
    instruction "fadd" { latency = 6; }
    instruction "fsub" { latency = 6; }
    instruction "fabs" { latency = 6; }
    instruction "fneg" { latency = 6; }
    instruction "fcmp" { latency = 6; }
    instruction "fcmpe" { latency = 6; }
    instruction "fccmp" { latency = 6; }
    instruction "fccmpe" { latency = 6; }
    instruction "fcvt" { latency = 6; }
    instruction "fcvtzs" { latency = 7; }
    instruction "fcvtzu" { latency = 7; }
    instruction "scvtf" { latency = 7; }
    instruction "ucvtf" { latency = 7; }
    instruction "fdiv" { latency = 35; }
    instruction "fsqrt" { latency = 35; }
    instruction "sdiv" { latency = 36; }
    instruction "udiv" { latency = 36; }
}

# No published latencies: estimates, as GCC tunes for the Ampere-1B.
cpu "cost-ampere1b" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "bfi" { latency = 1; }
    instruction "bfxil" { latency = 1; }
    instruction "movi" { latency = 1; }
    instruction "dup" { latency = 1; }
    instruction "umov" { latency = 1; }
    instruction "lslv" { latency = 2; }
    instruction "lsrv" { latency = 2; }
    instruction "asrv" { latency = 2; }
    instruction "rorv" { latency = 2; }
    instruction "mul" { latency = 3; }
    instruction "umulh" { latency = 3; }
    instruction "smulh" { latency = 3; }
    instruction "smull" { latency = 3; }
    instruction "umull" { latency = 3; }
    instruction "fadd" { latency = 3; }
    instruction "fsub" { latency = 3; }
    instruction "fabs" { latency = 3; }
    instruction "fneg" { latency = 3; }
    instruction "fcmp" { latency = 3; }
    instruction "fcmpe" { latency = 3; }
    instruction "fccmp" { latency = 3; }
    instruction "fccmpe" { latency = 3; }
    instruction "smaddl" { latency = 4; }
    instruction "umaddl" { latency = 4; }
    instruction "smsubl" { latency = 4; }
    instruction "umsubl" { latency = 4; }
    instruction "fmul" { latency = 4; }
    instruction "scvtf" { latency = 5; }
    instruction "ucvtf" { latency = 5; }
    instruction "fcvtzs" { latency = 7; }
    instruction "fcvtzu" { latency = 7; }
    instruction "sdiv" { latency = 19; }
    instruction "udiv" { latency = 19; }
    instruction "fdiv" { latency = 19; }
    instruction "fsqrt" { latency = 19; }
}

# Floating-point sums and products from Samsung's slides for Hot Chips 28;
# the others are estimates, as GCC tunes for the Exynos M1.
cpu "cost-exynos-m1" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "bfi" { latency = 1; }
    instruction "bfxil" { latency = 1; }
    instruction "fabs" { latency = 1; }
    instruction "fneg" { latency = 1; }
    instruction "movi" { latency = 1; }
    instruction "dup" { latency = 2; }
    instruction "fadd" { latency = 3; }
    instruction "fsub" { latency = 3; }
    instruction "umulh" { latency = 4; }
    instruction "smulh" { latency = 4; }
    instruction "fmul" { latency = 4; }
    instruction "fcmp" { latency = 4; }
    instruction "fcmpe" { latency = 4; }
    instruction "fccmp" { latency = 4; }
    instruction "fccmpe" { latency = 4; }
    instruction "smull" { latency = 5; }
    instruction "umull" { latency = 5; }
    instruction "smaddl" { latency = 5; }
    instruction "umaddl" { latency = 5; }
    instruction "smsubl" { latency = 5; }
    instruction "umsubl" { latency = 5; }
    instruction "fmadd" { latency = 5; }
    instruction "fmsub" { latency = 5; }
    instruction "fnmadd" { latency = 5; }
    instruction "fnmsub" { latency = 5; }
    instruction "scvtf" { latency = 8; }
    instruction "ucvtf" { latency = 8; }
    instruction "fcvtzs" { latency = 13; }
    instruction "fcvtzu" { latency = 13; }
    instruction "fdiv" { latency = 35; }
    instruction "fsqrt" { latency = 35; }
    instruction "sdiv" { latency = 36; }
    instruction "udiv" { latency = 36; }
    instruction "mul" { latency = 4; }
    instruction "madd" { latency = 4; }
    instruction "msub" { latency = 4; }
}

# No published latencies: estimates, as GCC tunes for the Falkor.
cpu "cost-falkor" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "bfi" { latency = 1; }
    instruction "bfxil" { latency = 1; }
    instruction "movi" { latency = 1; }
    instruction "dup" { latency = 2; }
    instruction "smull" { latency = 3; }
    instruction "umull" { latency = 3; }
    instruction "smaddl" { latency = 3; }
    instruction "umaddl" { latency = 3; }
    instruction "smsubl" { latency = 3; }
    instruction "umsubl" { latency = 3; }
    instruction "fcmp" { latency = 3; }
    instruction "fcmpe" { latency = 3; }
    instruction "fccmp" { latency = 3; }
    instruction "fccmpe" { latency = 3; }
    instruction "umulh" { latency = 4; }
    instruction "smulh" { latency = 4; }
    instruction "fadd" { latency = 4; }
    instruction "fsub" { latency = 4; }
    instruction "fcvt" { latency = 5; }
    instruction "fcvtzs" { latency = 5; }
    instruction "fcvtzu" { latency = 5; }
    instruction "scvtf" { latency = 5; }
    instruction "ucvtf" { latency = 5; }
    instruction "fmul" { latency = 7; }
    instruction "fmadd" { latency = 7; }
    instruction "fmsub" { latency = 7; }
    instruction "fnmadd" { latency = 7; }
    instruction "fnmsub" { latency = 7; }
    instruction "sdiv" { latency = 10; }
    instruction "udiv" { latency = 10; }
    instruction "fdiv" { latency = 12; }
    instruction "fsqrt" { latency = 12; }
    instruction "mul" { latency = 4; }
    instruction "madd" { latency = 4; }
    instruction "msub" { latency = 4; }
}

# No published latencies: estimates, as GCC tunes for the HIP12.
cpu "cost-hip12" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "bfi" { latency = 1; }
    instruction "bfxil" { latency = 1; }
    instruction "fabs" { latency = 1; }
    instruction "fneg" { latency = 1; }
    instruction "dup" { latency = 2; }
    instruction "mul" { latency = 3; }
    instruction "umulh" { latency = 3; }
    instruction "smulh" { latency = 3; }
    instruction "smaddl" { latency = 3; }
    instruction "umaddl" { latency = 3; }
    instruction "smsubl" { latency = 3; }
    instruction "umsubl" { latency = 3; }
    instruction "fcvtzs" { latency = 3; }
    instruction "fcvtzu" { latency = 3; }
    instruction "scvtf" { latency = 4; }
    instruction "ucvtf" { latency = 4; }
    instruction "sdiv" { latency = 8; }
    instruction "udiv" { latency = 8; }
    instruction "fdiv" { latency = 8; }
    instruction "fsqrt" { latency = 8; }
}

# No published latencies: estimates, as GCC tunes for the Saphira.
cpu "cost-saphira" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "bfi" { latency = 1; }
    instruction "bfxil" { latency = 1; }
    instruction "mul" { latency = 1; }
    instruction "madd" { latency = 1; }
    instruction "msub" { latency = 1; }
    instruction "umulh" { latency = 1; }
    instruction "smulh" { latency = 1; }
    instruction "sdiv" { latency = 1; }
    instruction "udiv" { latency = 1; }
    instruction "fabs" { latency = 1; }
    instruction "fneg" { latency = 1; }
    instruction "fcmp" { latency = 1; }
    instruction "fcmpe" { latency = 1; }
    instruction "fccmp" { latency = 1; }
    instruction "fccmpe" { latency = 1; }
    instruction "fcvt" { latency = 1; }
    instruction "fcvtzs" { latency = 1; }
    instruction "fcvtzu" { latency = 1; }
    instruction "scvtf" { latency = 1; }
    instruction "ucvtf" { latency = 1; }
    instruction "movi" { latency = 1; }
    instruction "lslv" { latency = 2; }
    instruction "lsrv" { latency = 2; }
    instruction "asrv" { latency = 2; }
    instruction "rorv" { latency = 2; }
    instruction "dup" { latency = 2; }
    instruction "smull" { latency = 3; }
    instruction "umull" { latency = 3; }
    instruction "smaddl" { latency = 4; }
    instruction "umaddl" { latency = 4; }
    instruction "smsubl" { latency = 4; }
    instruction "umsubl" { latency = 4; }
    instruction "fadd" { latency = 4; }
    instruction "fsub" { latency = 4; }
    instruction "fmul" { latency = 6; }
    instruction "fmadd" { latency = 8; }
    instruction "fmsub" { latency = 8; }
    instruction "fnmadd" { latency = 8; }
    instruction "fnmsub" { latency = 8; }
    instruction "fdiv" { latency = 16; }
    instruction "fsqrt" { latency = 16; }
}

# No published latencies: estimates, as GCC tunes for the ThunderX.
cpu "cost-thunderx" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "bfi" { latency = 1; }
    instruction "bfxil" { latency = 1; }
    instruction "madd" { latency = 1; }
    instruction "msub" { latency = 1; }
    instruction "smull" { latency = 1; }
    instruction "umull" { latency = 1; }
    instruction "fcmp" { latency = 1; }
    instruction "fcmpe" { latency = 1; }
    instruction "fccmp" { latency = 1; }
    instruction "fccmpe" { latency = 1; }
    instruction "movi" { latency = 1; }
    instruction "dup" { latency = 2; }
    instruction "umulh" { latency = 4; }
    instruction "smulh" { latency = 4; }
    instruction "fadd" { latency = 4; }
    instruction "fsub" { latency = 4; }
    instruction "clz" { latency = 6; }
    instruction "fmul" { latency = 6; }
    instruction "fmadd" { latency = 6; }
    instruction "fmsub" { latency = 6; }
    instruction "fnmadd" { latency = 6; }
    instruction "fnmsub" { latency = 6; }
    instruction "fcvt" { latency = 6; }
    instruction "fcvtzs" { latency = 6; }
    instruction "fcvtzu" { latency = 6; }
    instruction "fdiv" { latency = 22; }
    instruction "fsqrt" { latency = 22; }
    instruction "sdiv" { latency = 38; }
    instruction "udiv" { latency = 38; }
    instruction "mul" { latency = 4; }
    instruction "smaddl" { latency = 2; }
    instruction "umaddl" { latency = 2; }
    instruction "smsubl" { latency = 2; }
    instruction "umsubl" { latency = 2; }
}

# No published latencies: estimates, as GCC tunes for the ThunderX2 and
# ThunderX3.
cpu "cost-thunderx2t99" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "bfi" { latency = 1; }
    instruction "bfxil" { latency = 1; }
    instruction "movi" { latency = 1; }
    instruction "fmul" { latency = 2; }
    instruction "fmadd" { latency = 2; }
    instruction "fmsub" { latency = 2; }
    instruction "fnmadd" { latency = 2; }
    instruction "fnmsub" { latency = 2; }
    instruction "dup" { latency = 2; }
    instruction "fcvtzs" { latency = 3; }
    instruction "fcvtzu" { latency = 3; }
    instruction "scvtf" { latency = 3; }
    instruction "ucvtf" { latency = 3; }
    instruction "clz" { latency = 4; }
    instruction "mul" { latency = 5; }
    instruction "smull" { latency = 5; }
    instruction "umull" { latency = 5; }
    instruction "madd" { latency = 6; }
    instruction "msub" { latency = 6; }
    instruction "smaddl" { latency = 6; }
    instruction "umaddl" { latency = 6; }
    instruction "smsubl" { latency = 6; }
    instruction "umsubl" { latency = 6; }
    instruction "fdiv" { latency = 7; }
    instruction "fsqrt" { latency = 7; }
    instruction "sdiv" { latency = 27; }
    instruction "udiv" { latency = 27; }
}

# Products and floating-point sums as Chips and Cheese measured them
# ("Huawei's Kunpeng 920 and TaiShan v110 CPU Architecture"); the others are
# estimates, as GCC tunes for the TSV110.
cpu "cost-tsv110" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "bfi" { latency = 1; }
    instruction "bfxil" { latency = 1; }
    instruction "movi" { latency = 1; }
    instruction "scvtf" { latency = 2; }
    instruction "ucvtf" { latency = 2; }
    instruction "dup" { latency = 2; }
    instruction "smull" { latency = 3; }
    instruction "umull" { latency = 3; }
    instruction "smaddl" { latency = 3; }
    instruction "umaddl" { latency = 3; }
    instruction "smsubl" { latency = 3; }
    instruction "umsubl" { latency = 3; }
    instruction "fcvtzs" { latency = 3; }
    instruction "fcvtzu" { latency = 3; }
    instruction "umulh" { latency = 4; }
    instruction "smulh" { latency = 4; }
    instruction "fmul" { latency = 5; }
    instruction "fadd" { latency = 5; }
    instruction "fsub" { latency = 5; }
    instruction "fmadd" { latency = 7; }
    instruction "fmsub" { latency = 7; }
    instruction "fnmadd" { latency = 7; }
    instruction "fnmsub" { latency = 7; }
    instruction "fdiv" { latency = 18; }
    instruction "fsqrt" { latency = 18; }
}

# No published latencies: estimates, as GCC tunes for the X-Gene 1.
cpu "cost-xgene1" {
    architecture = "aarch64";
    inherits = "cost-neoverse-n1";
    instruction "bfi" { latency = 1; }
    instruction "bfxil" { latency = 1; }
    instruction "movi" { latency = 1; }
    instruction "lsl" { latency = 2; }
    instruction "lsr" { latency = 2; }
    instruction "asr" { latency = 2; }
    instruction "ror" { latency = 2; }
    instruction "lslv" { latency = 2; }
    instruction "lsrv" { latency = 2; }
    instruction "asrv" { latency = 2; }
    instruction "rorv" { latency = 2; }
    instruction "dup" { latency = 2; }
    instruction "mul" { latency = 5; }
    instruction "smull" { latency = 5; }
    instruction "umull" { latency = 5; }
    instruction "smaddl" { latency = 5; }
    instruction "umaddl" { latency = 5; }
    instruction "smsubl" { latency = 5; }
    instruction "umsubl" { latency = 5; }
    instruction "fmul" { latency = 5; }
    instruction "fmadd" { latency = 5; }
    instruction "fmsub" { latency = 5; }
    instruction "fnmadd" { latency = 5; }
    instruction "fnmsub" { latency = 5; }
    instruction "fadd" { latency = 5; }
    instruction "fsub" { latency = 5; }
    instruction "fabs" { latency = 5; }
    instruction "fneg" { latency = 5; }
    instruction "fcvt" { latency = 5; }
    instruction "fcvtzs" { latency = 5; }
    instruction "fcvtzu" { latency = 5; }
    instruction "scvtf" { latency = 5; }
    instruction "ucvtf" { latency = 5; }
    instruction "madd" { latency = 6; }
    instruction "msub" { latency = 6; }
    instruction "fcmp" { latency = 10; }
    instruction "fcmpe" { latency = 10; }
    instruction "fccmp" { latency = 10; }
    instruction "fccmpe" { latency = 10; }
    instruction "sdiv" { latency = 22; }
    instruction "udiv" { latency = 22; }
    instruction "fdiv" { latency = 28; }
    instruction "fsqrt" { latency = 28; }
    instruction "umulh" { latency = 5; }
    instruction "smulh" { latency = 5; }
}

# Scheduling models: one pipeline- entry for each of LLVM's, with its issue
# width (AArch64Sched*.td). The CPUs that LLVM schedules with a model
# inherit its entry. The Cortex-A57 fetches 16 aligned bytes a cycle, and
# Arm's guides for it and the Cortex-A72 and A75 ask for subroutine entries
# on that boundary.
cpu "pipeline-a64fx" { architecture = "aarch64"; inherits = "cost-a64fx"; issue_width = 6; }
cpu "pipeline-ampere1" { architecture = "aarch64"; inherits = "cost-ampere1"; issue_width = 4; }
cpu "pipeline-ampere1b" { architecture = "aarch64"; inherits = "cost-ampere1b"; issue_width = 12; }
cpu "pipeline-c1-nano" { architecture = "aarch64"; inherits = "cost-cortex-a55"; issue_width = 3; }
cpu "pipeline-c1-premium" { architecture = "aarch64"; inherits = "cost-cortex-a78"; issue_width = 10; }
cpu "pipeline-c1-ultra" { architecture = "aarch64"; inherits = "cost-cortex-a78"; issue_width = 10; }
cpu "pipeline-cortex-a320" { architecture = "aarch64"; inherits = "cost-cortex-a55"; issue_width = 1; }
# The architecture levels share this generic pipeline. Model an indirect
# target predictor for them and the application cores inheriting them.
cpu "pipeline-cortex-a510" {
    architecture = "aarch64"; inherits = "cost-integer-a53"; issue_width = 3;
    per_site_indirect_prediction = true;
}
cpu "pipeline-cortex-a53" { architecture = "aarch64"; inherits = "cost-cortex-a53"; issue_width = 2; }
cpu "pipeline-cortex-a55" { architecture = "aarch64"; inherits = "cost-cortex-a55"; issue_width = 2; }
cpu "pipeline-cortex-a57" {
    architecture = "aarch64"; inherits = "cost-cortex-a57";
    issue_width = 3;
    function_alignment = 16;
}
cpu "pipeline-cyclone" { architecture = "aarch64"; inherits = "cost-armv8"; issue_width = 6; }
cpu "pipeline-exynos-m3" { architecture = "aarch64"; inherits = "cost-armv8"; issue_width = 6; }
cpu "pipeline-exynos-m4" { architecture = "aarch64"; inherits = "cost-armv8"; issue_width = 6; }
cpu "pipeline-exynos-m5" { architecture = "aarch64"; inherits = "cost-armv8"; issue_width = 6; }
cpu "pipeline-falkor" { architecture = "aarch64"; inherits = "cost-falkor"; issue_width = 8; }
cpu "pipeline-hip12" { architecture = "aarch64"; inherits = "cost-hip12"; issue_width = 8; }
cpu "pipeline-kryo" { architecture = "aarch64"; inherits = "cost-cortex-a57"; issue_width = 5; }
cpu "pipeline-neoverse-n1" { architecture = "aarch64"; inherits = "cost-neoverse-n1"; issue_width = 3; }
cpu "pipeline-neoverse-n2" { architecture = "aarch64"; inherits = "cost-cortex-a78"; issue_width = 5; }
cpu "pipeline-neoverse-n3" { architecture = "aarch64"; inherits = "cost-cortex-a78"; issue_width = 5; }
cpu "pipeline-neoverse-v1" { architecture = "aarch64"; inherits = "cost-cortex-a78"; issue_width = 8; }
cpu "pipeline-neoverse-v2" { architecture = "aarch64"; inherits = "cost-cortex-a78"; issue_width = 6; }
cpu "pipeline-neoverse-v3" { architecture = "aarch64"; inherits = "cost-cortex-a78"; issue_width = 10; }
cpu "pipeline-neoverse-v3ae" { architecture = "aarch64"; inherits = "cost-cortex-a78"; issue_width = 10; }
cpu "pipeline-olympus" { architecture = "aarch64"; inherits = "cost-cortex-a78"; issue_width = 10; }
cpu "pipeline-oryon" { architecture = "aarch64"; inherits = "cost-cortex-a57"; issue_width = 14; }
cpu "pipeline-thunderx" { architecture = "aarch64"; inherits = "cost-thunderx"; issue_width = 2; }
cpu "pipeline-thunderx2t99" { architecture = "aarch64"; inherits = "cost-thunderx2t99"; issue_width = 4; }
cpu "pipeline-thunderx3t110" { architecture = "aarch64"; inherits = "cost-thunderx2t99"; issue_width = 4; }
cpu "pipeline-tsv110" { architecture = "aarch64"; inherits = "cost-tsv110"; issue_width = 4; }

# Architecture levels, as -march names them. They tune like LLVM's generic
# CPU, whose model is the Cortex-A510's; GCC's generic tunings also issue
# three instructions per cycle.
cpu "armv8-a" {
    architecture = "aarch64";
    inherits = ["pipeline-cortex-a510", "cost-armv8"];
    features = ["armv8-a"];
}
cpu "armv8.1-a" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv8.1-a"];
}
cpu "armv8.2-a" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv8.2-a"];
}
cpu "armv8.3-a" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv8.3-a"];
}
cpu "armv8.4-a" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv8.4-a"];
}
cpu "armv8.5-a" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv8.5-a"];
}
cpu "armv8.6-a" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv8.6-a"];
}
cpu "armv8.7-a" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv8.7-a"];
}
cpu "armv8.8-a" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv8.8-a"];
}
cpu "armv8.9-a" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv8.9-a"];
}
cpu "armv8-r" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv8-r"];
}
cpu "armv9-a" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv9-a"];
}
cpu "armv9.1-a" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv9.1-a"];
}
cpu "armv9.2-a" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv9.2-a"];
}
cpu "armv9.3-a" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv9.3-a"];
}
cpu "armv9.4-a" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv9.4-a"];
}
cpu "armv9.5-a" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv9.5-a"];
}
cpu "armv9.6-a" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv9.6-a"];
}
cpu "armv9.7-a" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv9.7-a"];
}
cpu "armv9.8-a" {
    architecture = "aarch64";
    inherits = "pipeline-cortex-a510";
    features = ["armv9.8-a"];
}

# Arm Cortex-A75 Software Optimization Guide, table 3-7.
cpu "cost-arm-divide-4-12-20" {
    architecture = "aarch64";
    instruction "sdiv/w" { latency = 12; issue = 12; minimum_latency = 4; minimum_issue = 4; }
    instruction "sdiv/x" { latency = 20; issue = 20; minimum_latency = 4; minimum_issue = 4; }
    instruction "udiv/w" { latency = 12; issue = 12; minimum_latency = 4; minimum_issue = 4; }
    instruction "udiv/x" { latency = 20; issue = 20; minimum_latency = 4; minimum_issue = 4; }
}

# Arm software optimization guides for the Cortex-A76 through A78C,
# Cortex-A710 through A725, Cortex-X1 through X3 and X925, C1-Pro, and
# Neoverse N1 through N3, V2 and V3.
cpu "cost-arm-divide-5-12-20" {
    architecture = "aarch64";
    instruction "sdiv/w" { latency = 12; issue = 12; minimum_latency = 5; minimum_issue = 5; }
    instruction "sdiv/x" { latency = 20; issue = 20; minimum_latency = 5; minimum_issue = 5; }
    instruction "udiv/w" { latency = 12; issue = 12; minimum_latency = 5; minimum_issue = 5; }
    instruction "udiv/x" { latency = 20; issue = 20; minimum_latency = 5; minimum_issue = 5; }
}

# Arm Cortex-A55 and Cortex-R82 software optimization guides.
# Their parenthesized upper bounds apply to unsigned divide.
cpu "cost-arm-divide-3-12-20" {
    architecture = "aarch64";
    instruction "sdiv/w" { latency = 12; issue = 12; minimum_latency = 3; minimum_issue = 3; }
    instruction "sdiv/x" { latency = 20; issue = 20; minimum_latency = 3; minimum_issue = 3; }
    instruction "udiv/w" { latency = 11; issue = 11; minimum_latency = 3; minimum_issue = 3; }
    instruction "udiv/x" { latency = 19; issue = 19; minimum_latency = 3; minimum_issue = 3; }
}

# Arm Cortex-A320 and C1-Nano software optimization guides give
# worst-case latency and throughput with early termination.
cpu "cost-arm-divide-12-20" {
    architecture = "aarch64";
    instruction "sdiv/w" { latency = 12; issue = 12; }
    instruction "sdiv/x" { latency = 20; issue = 20; }
    instruction "udiv/w" { latency = 12; issue = 12; }
    instruction "udiv/x" { latency = 20; issue = 20; }
}

# Arm Cortex-A510 and A520 software optimization guides give the
# worst case and one cycle less for UDIV than for SDIV.
cpu "cost-arm-divide-signed-12-20" {
    architecture = "aarch64";
    instruction "sdiv/w" { latency = 12; issue = 12; }
    instruction "sdiv/x" { latency = 20; issue = 20; }
    instruction "udiv/w" { latency = 11; issue = 11; }
    instruction "udiv/x" { latency = 19; issue = 19; }
}

# Cross's Cortex-A53 scheduling measurements. The allocator also
# uses the load delay to price reloads across calls.
cpu "cost-cross-a53" {
    architecture = "aarch64";
    # W factors, including widening forms. Dependent multiply-add
    # streams through either factor and through the accumulator.
    instruction "madd/w" { latency = 3; issue = 1; }
    instruction "madd/x" { latency = 4; issue = 2; }
    instruction "madd/w-acc" { latency = 2; }
    instruction "madd/x-acc" { latency = 4; }
    # Independent streams on Cortex-A53.
    instruction "ld2/d" { issue = 2; }
    instruction "ld3/d" { issue = 4; }
    instruction "ld4/d" { issue = 5; }
    instruction "st2/d" { issue = 1; }
    instruction "st3/d" { issue = 3; }
    instruction "st4/d" { issue = 3; }
    instruction "ld2/q" { issue = 4; }
    instruction "ld3/q" { issue = 7; }
    instruction "ld4/q" { issue = 9; }
    instruction "st2/q" { issue = 2; }
    instruction "st3/q" { issue = 4; }
    instruction "st4/q" { issue = 5; }
    instruction "ld2/2d" { issue = 4; }
    instruction "ld3/2d" { issue = 6; }
    instruction "ld4/2d" { issue = 8; }
    instruction "st2/2d" { issue = 2; }
    instruction "st3/2d" { issue = 3; }
    instruction "st4/2d" { issue = 4; }
    instruction "ldp/d" { issue = 2; }
    instruction "ldp/q" { issue = 4; }
    instruction "stp/d" { issue = 1; }
    instruction "stp/q" { issue = 2; }
    schedule = ["alu=1", "shift=2", "rotate=2", "variable=1",
                "multiply=4", "multiply.issue=2", "fadd=4",
                "load=2", "load.address=3", "load.store=1", "address.extra=1",
                "pair.alu=1", "pair.memory=1", "pair.branch=1",
                "pair.compare=1", "pair.multiply=1"];
}

# A57 and A72 Software Optimization Guides, sections 3.17 and 3.18,
# ASIMD multiple structure transfers, cycles per instruction.
cpu "cost-cross-structures" {
    architecture = "aarch64";
    instruction "ld2/d" { issue = 1; }
    instruction "ld3/d" { issue = 2; }
    instruction "ld4/d" { issue = 2; }
    instruction "st2/d" { issue = 2; }
    instruction "st3/d" { issue = 3; }
    instruction "st4/d" { issue = 4; }
    instruction "ld2/q" { issue = 2; }
    instruction "ld3/q" { issue = 3; }
    instruction "ld4/q" { issue = 4; }
    instruction "st2/q" { issue = 4; }
    instruction "st3/q" { issue = 6; }
    instruction "st4/q" { issue = 8; }
    instruction "ld2/2d" { issue = 2; }
    instruction "ld3/2d" { issue = 4; }
    instruction "ld4/2d" { issue = 4; }
    instruction "st2/2d" { issue = 4; }
    instruction "st3/2d" { issue = 6; }
    instruction "st4/2d" { issue = 8; }
    instruction "ldp/d" { issue = 1; }
    instruction "ldp/q" { issue = 2; }
    instruction "stp/d" { issue = 2; }
    instruction "stp/q" { issue = 4; }
}
# Cross's Cortex-A57 scheduling measurements. Use the longer delay for
# classes covering shifted operands, X products and indexed loads.
# Store data gets the ordinary load delay.
cpu "cost-cross-a57" {
    architecture = "aarch64";
    inherits = ["cost-cross-structures"];
    # W factors, including widening forms. Dependent multiply-add
    # streams through either factor and through the accumulator.
    instruction "madd/w" { latency = 3; issue = 1; }
    instruction "madd/x" { latency = 5; issue = 3; }
    instruction "madd/w-acc" { latency = 1; }
    instruction "madd/x-acc" { latency = 3; }
    schedule = ["alu=1", "shift=2", "rotate=1", "variable=1",
                "multiply=5", "multiply.issue=3", "fadd=5",
                "load=4", "load.address=5", "load.store=4", "address.extra=0",
                "pair.alu=1", "pair.memory=1", "pair.branch=1",
                "pair.compare=1", "pair.multiply=1"];
}

# Arm Cortex-A little cores.
cpu "ext-cortex-a53" { architecture = "aarch64"; features = ["crc"]; }
cpu "cortex-a53" {
    architecture = "aarch64";
    in_order = true;
    # Estimate recovery with the branch penalty of LLVM's A53 model.
    indirect_miss_cost = 9;
    switch_dispatch_cost = 7;
    switch_dispatch_growth = 1024;
    inherits = ["armv8-a", "ext-cortex-a53", "pipeline-cortex-a53", "cost-cortex-a53", "cost-integer-a53",
                "cost-cross-a53"];
}
cpu "cortex-a35" { architecture = "aarch64"; inherits = ["cortex-a53", "cost-cortex-a53"]; schedule = []; }
cpu "cortex-a34" { architecture = "aarch64"; inherits = ["cortex-a53", "cost-cortex-a53"]; schedule = []; }
cpu "ext-cortex-a55" {
    architecture = "aarch64";
    features = ["dotprod", "fp16", "rcpc"];
}
cpu "cortex-a55" {
    architecture = "aarch64";
    in_order = true;
    inherits = ["armv8.2-a", "ext-cortex-a55", "pipeline-cortex-a55", "cost-cortex-a55", "cost-arm-divide-3-12-20"];
}
cpu "ext-cortex-a510" {
    architecture = "aarch64";
    features = ["i8mm", "bf16", "sve2-bitperm", "memtag"];
}
cpu "cortex-a510" {
    architecture = "aarch64";
    in_order = true;
    inherits = ["armv9-a", "ext-cortex-a510", "cost-cortex-a55", "cost-arm-divide-signed-12-20"];
}
cpu "ext-cortex-a520" { architecture = "aarch64"; features = ["armv9.2-a"]; }
cpu "cortex-a520" {
    architecture = "aarch64";
    in_order = true;
    inherits = ["cortex-a510", "ext-cortex-a520", "cost-cortex-a55", "cost-arm-divide-signed-12-20"];
}
cpu "cortex-a520ae" { architecture = "aarch64"; inherits = ["cortex-a520", "cost-cortex-a55"]; }
cpu "ext-cortex-a320" {
    architecture = "aarch64";
    features = ["sve2-bitperm", "memtag"];
}
cpu "cortex-a320" {
    architecture = "aarch64";
    inherits = ["armv9.2-a", "ext-cortex-a320", "pipeline-cortex-a320", "cost-cortex-a55", "cost-arm-divide-12-20"];
}
cpu "ext-c1-nano" {
    architecture = "aarch64";
    features = ["rcpc3", "sve2-bitperm", "memtag", "sme2"];
}
cpu "c1-nano" {
    architecture = "aarch64";
    inherits = ["armv9.3-a", "ext-c1-nano", "pipeline-c1-nano", "cost-cortex-a55", "cost-arm-divide-12-20"];
}

# Arm Cortex-A big cores.
cpu "ext-cortex-a57" { architecture = "aarch64"; features = ["crc"]; }
cpu "cortex-a57" {
    architecture = "aarch64";
    # Estimate recovery with the branch penalty of LLVM's A57 model.
    indirect_miss_cost = 14;
    switch_dispatch_cost = 10;
    switch_dispatch_growth = 1536;
    inherits = ["armv8-a", "ext-cortex-a57", "pipeline-cortex-a57", "cost-cortex-a57",
                "cost-cross-a57"];
    # Arm UAN0015, table 4-5.
    instruction "sdiv/w" { latency = 20; issue = 20; minimum_latency = 4; minimum_issue = 4; }
    instruction "sdiv/x" { latency = 36; issue = 36; minimum_latency = 4; minimum_issue = 4; }
    instruction "udiv/w" { latency = 20; issue = 20; minimum_latency = 4; minimum_issue = 4; }
    instruction "udiv/x" { latency = 36; issue = 36; minimum_latency = 4; minimum_issue = 4; }
    instruction "umulh" { latency = 6; issue = 4; }
}
# Arm Cortex-A72 Software Optimization Guide, UAN 0016A, section 3.
cpu "cost-cortex-a72" {
    architecture = "aarch64";
    inherits = "cost-cortex-a57";
    instruction "fadd" { latency = 4; }
    instruction "fsub" { latency = 4; }
    instruction "fmin" { latency = 3; }
    instruction "fmax" { latency = 3; }
    instruction "fminnm" { latency = 3; }
    instruction "fmaxnm" { latency = 3; }
    instruction "fmul" { latency = 4; }
    instruction "fnmul" { latency = 4; }
    instruction "fmulx" { latency = 4; }
    instruction "fmadd" { latency = 7; }
    instruction "fmsub" { latency = 7; }
    instruction "fnmadd" { latency = 7; }
    instruction "fnmsub" { latency = 7; }
    instruction "fmadd/acc" { latency = 3; }
    instruction "frintn" { latency = 3; }
    instruction "frinta" { latency = 3; }
    instruction "frintz" { latency = 3; }
    instruction "frintp" { latency = 3; }
    instruction "frintm" { latency = 3; }
    instruction "frinti" { latency = 3; }
    instruction "frintx" { latency = 3; }
    instruction "fcvt" { latency = 3; }
    instruction "scvtf" { latency = 8; }
    instruction "ucvtf" { latency = 8; }
    instruction "fcvtzs" { latency = 8; }
    instruction "fcvtzu" { latency = 8; }
    instruction "fcvtas" { latency = 8; }
    instruction "fcvtau" { latency = 8; }
    instruction "fcvtms" { latency = 8; }
    instruction "fcvtmu" { latency = 8; }
    instruction "fcvtps" { latency = 8; }
    instruction "fcvtpu" { latency = 8; }
    instruction "fcvtns" { latency = 8; }
    instruction "fcvtnu" { latency = 8; }
    instruction "fdiv" { latency = 18; issue = 16; }
    instruction "fdiv/s" { latency = 11; issue = 5; }
    instruction "fdiv/2s" { latency = 11; issue = 9; }
    instruction "fdiv/4s" { latency = 22; issue = 18; }
    instruction "fdiv/2d" { latency = 36; issue = 32; }
    instruction "addv" { latency = 6; issue = 2; }
    instruction "sminv" { latency = 6; issue = 2; }
    instruction "smaxv" { latency = 6; issue = 2; }
    instruction "uminv" { latency = 6; issue = 2; }
    instruction "umaxv" { latency = 6; issue = 2; }
    instruction "reduce/4" { latency = 3; }
    instruction "reduce/8" { latency = 6; }
    instruction "mul/d" { latency = 4; }
    instruction "sqdmulh/d" { latency = 4; }
    instruction "sqrdmulh/d" { latency = 4; }
    instruction "mla/d" { latency = 4; }
    instruction "mls/d" { latency = 4; }
    instruction "mul/q" { latency = 5; issue = 2; }
    instruction "sqdmulh" { latency = 5; issue = 2; }
    instruction "sqrdmulh" { latency = 5; issue = 2; }
    instruction "mla" { latency = 5; issue = 2; }
    instruction "mls" { latency = 5; issue = 2; }
    instruction "smull/v" { latency = 4; }
    instruction "umull/v" { latency = 4; }
    instruction "smull2" { latency = 4; }
    instruction "umull2" { latency = 4; }
    instruction "smlal" { latency = 4; }
    instruction "umlal" { latency = 4; }
    instruction "smlsl" { latency = 4; }
    instruction "umlsl" { latency = 4; }
    instruction "smlal2" { latency = 4; }
    instruction "umlal2" { latency = 4; }
    instruction "smlsl2" { latency = 4; }
    instruction "umlsl2" { latency = 4; }
    instruction "sqdmull" { latency = 4; }
    instruction "sqdmull2" { latency = 4; }
    instruction "fmla" { latency = 7; }
    instruction "fmls" { latency = 7; }
    instruction "fmla/d" { latency = 7; }
    instruction "fmls/d" { latency = 7; }
    instruction "fmla/acc" { latency = 3; }
    instruction "fcmeq" { latency = 3; }
    instruction "fcmge" { latency = 3; }
    instruction "fcmgt" { latency = 3; }
    instruction "fcmle" { latency = 3; }
    instruction "fcmlt" { latency = 3; }
    instruction "faddp/d" { latency = 4; }
    instruction "faddp" { latency = 7; issue = 2; }
    instruction "fcvtl" { latency = 3; }
    instruction "fcvtl2" { latency = 3; }
    instruction "fcvtn" { latency = 3; }
    instruction "fcvtn2" { latency = 3; }
    instruction "scvtf/v" { latency = 3; }
    instruction "ucvtf/v" { latency = 3; }
    instruction "fcvtzs/v" { latency = 3; }
    instruction "fcvtzu/v" { latency = 3; }
    instruction "scvtf/4s" { latency = 4; issue = 2; }
    instruction "ucvtf/4s" { latency = 4; issue = 2; }
    instruction "fcvtzs/4s" { latency = 4; issue = 2; }
    instruction "fcvtzu/4s" { latency = 4; issue = 2; }
    instruction "frint/4s" { latency = 4; issue = 2; }
}
cpu "cortex-a72" {
    architecture = "aarch64";
    inherits = ["armv8-a", "ext-cortex-a57", "pipeline-cortex-a57", "cost-cortex-a72",
                "cost-cross-structures"];
    # Arm Cortex-A72 Software Optimization Guide, table 4-5.
    instruction "sdiv/w" { latency = 12; issue = 12; minimum_latency = 4; minimum_issue = 4; }
    instruction "sdiv/x" { latency = 20; issue = 20; minimum_latency = 4; minimum_issue = 4; }
    instruction "udiv/w" { latency = 12; issue = 12; minimum_latency = 4; minimum_issue = 4; }
    instruction "udiv/x" { latency = 20; issue = 20; minimum_latency = 4; minimum_issue = 4; }
    instruction "umulh" { latency = 6; issue = 4; }
}
cpu "cortex-a73" { architecture = "aarch64"; inherits = ["armv8-a", "ext-cortex-a57", "pipeline-cortex-a57", "cost-cortex-a57"]; }
cpu "ext-cortex-a75" {
    architecture = "aarch64";
    features = ["armv8.2-a", "dotprod", "fp16", "rcpc"];
}
cpu "cortex-a75" {
    architecture = "aarch64";
    inherits = ["armv8-a", "ext-cortex-a57", "pipeline-cortex-a57", "ext-cortex-a75", "cost-cortex-a75", "cost-arm-divide-4-12-20"];
}
cpu "ext-cortex-a76" {
    architecture = "aarch64";
    features = ["dotprod", "fp16", "rcpc"];
}
cpu "cortex-a76" {
    architecture = "aarch64";
    # Arm Cortex-A76 TRM 100798_0401_00_en, A6.1 (fixed L1 geometry).
    cache "l1i" { level = 1; kind = "instruction"; size = 65536; line = 64; ways = 4; replacement = "pseudo-lru"; }
    cache "l1d" { level = 1; kind = "data"; size = 65536; line = 64; ways = 4; replacement = "pseudo-lru"; }
    inherits = ["armv8.2-a", "ext-cortex-a76", "pipeline-neoverse-n1", "cost-neoverse-n1", "cost-arm-divide-5-12-20"];
}
cpu "ext-cortex-a76ae" { architecture = "aarch64"; features = ["ssbs"]; }
cpu "cortex-a76ae" {
    architecture = "aarch64";
    inherits = ["cortex-a76", "ext-cortex-a76ae", "cost-neoverse-n1"];
}
cpu "ext-cortex-a77" {
    architecture = "aarch64";
    features = ["dotprod", "fp16", "rcpc", "ssbs"];
}
cpu "cortex-a77" {
    architecture = "aarch64";
    inherits = ["armv8.2-a", "ext-cortex-a77", "pipeline-neoverse-n2", "cost-cortex-a77", "cost-arm-divide-5-12-20"];
}
cpu "ext-cortex-a78" { architecture = "aarch64"; features = ["profile"]; }
cpu "cortex-a78" {
    architecture = "aarch64";
    inherits = ["cortex-a77", "ext-cortex-a78", "cost-cortex-a78", "cost-arm-divide-5-12-20"];
}
cpu "cortex-a78ae" { architecture = "aarch64"; inherits = ["cortex-a78", "cost-cortex-a78"]; }
cpu "ext-cortex-a78c" {
    architecture = "aarch64";
    features = ["flagm", "pauth"];
}
cpu "cortex-a78c" {
    architecture = "aarch64";
    inherits = ["cortex-a78", "ext-cortex-a78c", "cost-cortex-a78", "cost-arm-divide-5-12-20"];
}
cpu "ext-cortex-a710" {
    architecture = "aarch64";
    features = ["armv9-a", "i8mm", "bf16", "sve2-bitperm", "memtag"];
}
cpu "cortex-a710" {
    architecture = "aarch64";
    inherits = ["cortex-a77", "ext-cortex-a710", "cost-cortex-a78", "cost-arm-divide-5-12-20"];
}
cpu "cortex-a715" { architecture = "aarch64"; inherits = ["cortex-a710", "cost-cortex-a78", "cost-arm-divide-5-12-20"]; }
cpu "ext-cortex-a720" {
    architecture = "aarch64";
    features = ["armv9.2-a", "profile"];
}
cpu "cortex-a720" {
    architecture = "aarch64";
    inherits = ["cortex-a710", "ext-cortex-a720", "cost-cortex-a78", "cost-arm-divide-5-12-20"];
}
cpu "cortex-a720ae" { architecture = "aarch64"; inherits = ["cortex-a720", "cost-cortex-a78"]; }
cpu "ext-cortex-a725" {
    architecture = "aarch64";
    features = ["sve2-bitperm", "memtag", "profile"];
}
cpu "cortex-a725" {
    architecture = "aarch64";
    inherits = ["armv9.2-a", "ext-cortex-a725", "pipeline-neoverse-n3", "cost-cortex-a78", "cost-arm-divide-5-12-20"];
}
cpu "ext-c1-pro" {
    architecture = "aarch64";
    features = ["armv9.3-a", "rcpc3", "sme2"];
}
cpu "c1-pro" {
    architecture = "aarch64";
    inherits = ["cortex-a725", "ext-c1-pro", "cost-cortex-a78", "cost-arm-divide-5-12-20"];
}
cpu "c2-pro" { architecture = "aarch64"; inherits = "c1-pro"; }

# Arm Cortex-X and C1 cores, and NVIDIA GB10.
cpu "ext-cortex-x1" {
    architecture = "aarch64";
    features = ["dotprod", "fp16", "rcpc", "ssbs", "profile"];
}
cpu "cortex-x1" {
    architecture = "aarch64";
    # Arm Cortex-X1 TRM 101433_0102_06_en, A6.1 (fixed L1 geometry).
    cache "l1i" { level = 1; kind = "instruction"; size = 65536; line = 64; ways = 4; replacement = "pseudo-lru"; }
    cache "l1d" { level = 1; kind = "data"; size = 65536; line = 64; ways = 4; replacement = "pseudo-lru"; }
    inherits = ["armv8.2-a", "ext-cortex-x1", "pipeline-neoverse-v1", "cost-cortex-a78", "cost-arm-divide-5-12-20"];
}
cpu "ext-cortex-x1c" { architecture = "aarch64"; features = ["pauth"]; }
cpu "cortex-x1c" {
    architecture = "aarch64";
    inherits = ["cortex-x1", "ext-cortex-x1c", "cost-cortex-a78"];
}
cpu "ext-cortex-x2" {
    architecture = "aarch64";
    features = ["i8mm", "bf16", "sve2-bitperm", "memtag"];
}
cpu "cortex-x2" {
    architecture = "aarch64";
    inherits = ["armv9-a", "ext-cortex-x2", "pipeline-neoverse-v2", "cost-cortex-a78", "cost-arm-divide-5-12-20"];
}
cpu "cortex-x3" { architecture = "aarch64"; inherits = ["cortex-x2", "cost-cortex-a78", "cost-arm-divide-5-12-20"]; }
cpu "ext-cortex-x4" {
    architecture = "aarch64";
    features = ["sve2-bitperm", "memtag", "profile"];
}
cpu "cortex-x4" {
    architecture = "aarch64";
    inherits = ["armv9.2-a", "ext-cortex-x4", "pipeline-neoverse-v3", "cost-cortex-a78"];
}
cpu "cortex-x925" { architecture = "aarch64"; inherits = ["cortex-x4", "cost-cortex-a78", "cost-arm-divide-5-12-20"]; }
cpu "ext-gb10" {
    architecture = "aarch64";
    features = ["crypto", "sve2-aes", "sve2-sha3", "sve2-sm4"];
}
cpu "gb10" { architecture = "aarch64"; inherits = ["cortex-x4", "ext-gb10", "cost-cortex-a78"]; }
cpu "ext-c1-premium" {
    architecture = "aarch64";
    features = ["rcpc3", "sve2-bitperm", "memtag", "profile", "sme2"];
}
cpu "c1-premium" {
    architecture = "aarch64";
    inherits = ["armv9.3-a", "ext-c1-premium", "pipeline-c1-premium", "cost-cortex-a78"];
}
cpu "ext-c1-ultra" {
    architecture = "aarch64";
    features = ["rcpc3", "sve2-bitperm", "memtag", "profile", "sme2"];
}
cpu "c1-ultra" {
    architecture = "aarch64";
    inherits = ["armv9.3-a", "ext-c1-ultra", "pipeline-c1-ultra", "cost-cortex-a78"];
}
cpu "c2-ultra" { architecture = "aarch64"; inherits = "c1-ultra"; }

# Arm Cortex-A65 and Neoverse E1.
cpu "ext-cortex-a65" {
    architecture = "aarch64";
    features = ["dotprod", "fp16", "rcpc", "ssbs"];
}
cpu "cortex-a65" {
    architecture = "aarch64";
    inherits = ["armv8.2-a", "ext-cortex-a65", "pipeline-cortex-a53", "cost-cortex-a55"];
    # Arm Cortex-A65 Software Optimization Guide, table 3-8.
    instruction "sdiv/w" { latency = 11; issue = 14; minimum_latency = 5; minimum_issue = 8; }
    instruction "sdiv/x" { latency = 19; issue = 22; minimum_latency = 5; minimum_issue = 8; }
    instruction "udiv/w" { latency = 10; issue = 13; minimum_latency = 5; minimum_issue = 8; }
    instruction "udiv/x" { latency = 18; issue = 21; minimum_latency = 5; minimum_issue = 8; }
}
cpu "cortex-a65ae" { architecture = "aarch64"; inherits = ["cortex-a65", "cost-cortex-a55"]; }
cpu "neoverse-e1" { architecture = "aarch64"; inherits = ["cortex-a65", "cost-cortex-a55"]; }

# Arm Cortex-R82: Armv8-R.
cpu "cortex-r82" {
    architecture = "aarch64";
    inherits = ["armv8-r", "pipeline-cortex-a55", "cost-cortex-a55", "cost-arm-divide-3-12-20"];
}
cpu "cortex-r82ae" { architecture = "aarch64"; inherits = ["cortex-r82", "cost-cortex-a55"]; }

# Arm Neoverse N.
cpu "ext-neoverse-n1" {
    architecture = "aarch64";
    features = ["dotprod", "fp16", "rcpc", "profile"];
}
cpu "neoverse-n1" {
    architecture = "aarch64";
    inherits = ["armv8.2-a", "ext-neoverse-n1", "pipeline-neoverse-n1", "cost-neoverse-n1", "cost-arm-divide-5-12-20"];
}
cpu "ares" { architecture = "aarch64"; inherits = ["neoverse-n1", "cost-neoverse-n1"]; }
cpu "ext-neoverse-n2" {
    architecture = "aarch64";
    features = ["i8mm", "bf16", "sve2-bitperm", "memtag"];
}
cpu "neoverse-n2" {
    architecture = "aarch64";
    inherits = ["armv9-a", "ext-neoverse-n2", "pipeline-neoverse-n2", "cost-cortex-a78", "cost-arm-divide-5-12-20"];
}
cpu "cobalt-100" { architecture = "aarch64"; inherits = ["neoverse-n2", "cost-cortex-a78"]; }
cpu "ext-neoverse-n3" {
    architecture = "aarch64";
    features = ["rng", "sve2-bitperm", "memtag", "profile"];
}
cpu "neoverse-n3" {
    architecture = "aarch64";
    inherits = ["armv9.2-a", "ext-neoverse-n3", "pipeline-neoverse-n3", "cost-cortex-a78", "cost-arm-divide-5-12-20"];
}

# Arm Neoverse V and NVIDIA Grace.
cpu "ext-neoverse-v1" {
    architecture = "aarch64";
    features = ["rng", "i8mm", "bf16", "sve", "ssbs", "profile"];
}
cpu "neoverse-v1" {
    architecture = "aarch64";
    inherits = ["armv8.4-a", "ext-neoverse-v1", "pipeline-neoverse-v1", "cost-cortex-a78"];
}
cpu "zeus" { architecture = "aarch64"; inherits = ["neoverse-v1", "cost-cortex-a78"]; }
cpu "neoverse-512tvb" { architecture = "aarch64"; inherits = ["neoverse-v1", "cost-cortex-a78"]; }
cpu "ext-neoverse-v2" {
    architecture = "aarch64";
    features = ["rng", "i8mm", "bf16", "sve2-bitperm", "memtag", "profile"];
}
cpu "neoverse-v2" {
    architecture = "aarch64";
    inherits = ["armv9-a", "ext-neoverse-v2", "pipeline-neoverse-v2", "cost-cortex-a78", "cost-arm-divide-5-12-20"];
}
cpu "demeter" { architecture = "aarch64"; inherits = ["neoverse-v2", "cost-cortex-a78"]; }
cpu "ext-grace" {
    architecture = "aarch64";
    features = ["crypto", "i8mm", "bf16", "sve2-aes", "sve2-bitperm",
                "sve2-sha3", "sve2-sm4", "profile"];
}
cpu "grace" {
    architecture = "aarch64";
    inherits = ["armv9-a", "ext-grace", "pipeline-neoverse-v2", "cost-cortex-a78"];
}
cpu "ext-neoverse-v3" {
    architecture = "aarch64";
    features = ["rng", "sve2-bitperm", "memtag", "profile", "ls64"];
}
cpu "neoverse-v3" {
    architecture = "aarch64";
    inherits = ["armv9.2-a", "ext-neoverse-v3", "pipeline-neoverse-v3", "cost-cortex-a78", "cost-arm-divide-5-12-20"];
}
cpu "ext-neoverse-v3ae" {
    architecture = "aarch64";
    features = ["rng", "sve2-bitperm", "memtag", "profile", "ls64"];
}
cpu "neoverse-v3ae" {
    architecture = "aarch64";
    inherits = ["armv9.2-a", "ext-neoverse-v3ae", "pipeline-neoverse-v3ae", "cost-cortex-a78"];
}
cpu "armagicpu" { architecture = "aarch64"; inherits = ["neoverse-v3ae", "cost-cortex-a78"]; }

# Apple. GCC lists apple-a12 and the M series with their architecture levels
# only, so these entries, and those of the CPUs that LLVM names with them,
# lack the aes, sha2, sha3, and fp16 that LLVM gives them.
cpu "ext-apple-a7" { architecture = "aarch64"; features = ["crypto"]; }
cpu "apple-a7" {
    architecture = "aarch64";
    inherits = ["armv8-a", "ext-apple-a7", "pipeline-cyclone"];
}
cpu "cyclone" { architecture = "aarch64"; inherits = "apple-a7"; }
cpu "apple-a8" { architecture = "aarch64"; inherits = "apple-a7"; }
cpu "apple-a9" { architecture = "aarch64"; inherits = "apple-a7"; }
cpu "ext-apple-a10" { architecture = "aarch64"; features = ["rdma", "crc"]; }
cpu "apple-a10" {
    architecture = "aarch64";
    inherits = ["apple-a7", "ext-apple-a10"];
}
cpu "ext-apple-a11" {
    architecture = "aarch64";
    features = ["armv8.2-a", "fp16"];
}
cpu "apple-a11" {
    architecture = "aarch64";
    inherits = ["apple-a10", "ext-apple-a11"];
}
cpu "apple-a12" {
    architecture = "aarch64";
    inherits = ["armv8.3-a", "pipeline-cyclone", "cost-apple-m1"];
}
cpu "apple-s4" { architecture = "aarch64"; inherits = "apple-a12"; }
cpu "apple-s5" { architecture = "aarch64"; inherits = "apple-a12"; }
cpu "ext-apple-a13" {
    architecture = "aarch64";
    features = ["armv8.4-a", "crypto", "sha3", "fp16"];
}
cpu "apple-a13" {
    architecture = "aarch64";
    inherits = ["apple-a12", "ext-apple-a13"];
}
cpu "apple-s6" { architecture = "aarch64"; inherits = "apple-a13"; }
cpu "apple-s7" { architecture = "aarch64"; inherits = "apple-a13"; }
cpu "apple-s8" { architecture = "aarch64"; inherits = "apple-a13"; }
cpu "ext-apple-a14" {
    architecture = "aarch64";
    features = ["armv8.4-a", "flagm2", "frintts", "sb", "predres", "ssbs"];
}
cpu "apple-a14" {
    architecture = "aarch64";
    inherits = ["apple-a12", "ext-apple-a14"];
}
cpu "apple-m1" { architecture = "aarch64"; inherits = ["apple-a14", "cost-apple-m1"]; }
cpu "ext-apple-a15" { architecture = "aarch64"; features = ["armv8.6-a"]; }
cpu "apple-a15" {
    architecture = "aarch64";
    inherits = ["apple-a14", "ext-apple-a15"];
}
cpu "apple-m2" { architecture = "aarch64"; inherits = ["apple-a15", "cost-apple-m1"]; }
cpu "apple-a16" { architecture = "aarch64"; inherits = "apple-a15"; }
cpu "apple-m3" { architecture = "aarch64"; inherits = ["apple-a16", "cost-apple-m1"]; }
cpu "apple-s9" { architecture = "aarch64"; inherits = "apple-a16"; }
cpu "apple-s10" { architecture = "aarch64"; inherits = "apple-a16"; }
cpu "ext-apple-a17" {
    architecture = "aarch64";
    features = ["crypto", "sha3", "fp16"];
}
cpu "apple-a17" {
    architecture = "aarch64";
    inherits = ["apple-a15", "ext-apple-a17"];
}
cpu "ext-apple-m4" { architecture = "aarch64"; features = ["armv8.7-a"]; }
cpu "apple-m4" {
    architecture = "aarch64";
    inherits = ["apple-a15", "ext-apple-m4", "cost-apple-m1"];
}
cpu "apple-a18" { architecture = "aarch64"; inherits = "apple-m4"; }
cpu "apple-m5" { architecture = "aarch64"; inherits = ["apple-m4", "cost-apple-m1"]; }
cpu "apple-a19" { architecture = "aarch64"; inherits = "apple-m5"; }
cpu "apple-latest" { architecture = "aarch64"; inherits = "apple-m5"; }

# Applied Micro and Ampere.
cpu "xgene1" { architecture = "aarch64"; inherits = ["armv8-a", "cost-xgene1"]; }
cpu "ext-emag" { architecture = "aarch64"; features = ["crc", "crypto"]; }
cpu "emag" { architecture = "aarch64"; inherits = ["armv8-a", "ext-emag", "cost-xgene1"]; }
cpu "ext-ampere1" {
    architecture = "aarch64";
    features = ["rng", "crypto", "sha3", "fp16"];
}
cpu "ampere1" {
    architecture = "aarch64";
    inherits = ["armv8.6-a", "ext-ampere1", "pipeline-ampere1", "cost-ampere1"];
}
cpu "ext-ampere1a" { architecture = "aarch64"; features = ["sm4", "memtag"]; }
cpu "ampere1a" {
    architecture = "aarch64";
    inherits = ["ampere1", "ext-ampere1a", "cost-ampere1a"];
}
cpu "ext-ampere1b" {
    architecture = "aarch64";
    features = ["rng", "sm4", "crypto", "sha3", "fp16", "memtag", "cssc"];
}
cpu "ampere1b" {
    architecture = "aarch64";
    inherits = ["armv8.7-a", "ext-ampere1b", "pipeline-ampere1b", "cost-ampere1b"];
}
cpu "ext-ampere1c" {
    architecture = "aarch64";
    features = ["crypto", "sve-b16b16", "sve2-aes", "sve2-sha3", "sve2-sm4",
                "cssc", "fp8fma", "faminmax", "lut"];
}
cpu "ampere1c" {
    architecture = "aarch64";
    inherits = ["armv9.2-a", "ext-ampere1c", "pipeline-neoverse-n3", "cost-cortex-a78"];
}

# Cavium and Marvell.
cpu "ext-thunderx" { architecture = "aarch64"; features = ["crc", "crypto"]; }
cpu "thunderx" {
    architecture = "aarch64";
    inherits = ["armv8-a", "ext-thunderx", "pipeline-thunderx", "cost-thunderx"];
}
cpu "octeontx" { architecture = "aarch64"; inherits = ["thunderx", "cost-thunderx"]; }
cpu "thunderxt88" { architecture = "aarch64"; inherits = ["thunderx", "cost-thunderx"]; }
cpu "thunderxt88p1" { architecture = "aarch64"; inherits = ["thunderxt88", "cost-thunderx"]; }
cpu "thunderxt81" { architecture = "aarch64"; inherits = ["thunderx", "cost-thunderx"]; }
cpu "octeontx81" { architecture = "aarch64"; inherits = ["thunderxt81", "cost-thunderx"]; }
cpu "thunderxt83" { architecture = "aarch64"; inherits = ["thunderx", "cost-thunderx"]; }
cpu "octeontx83" { architecture = "aarch64"; inherits = ["thunderxt83", "cost-thunderx"]; }
cpu "ext-thunderx2t99p1" { architecture = "aarch64"; features = ["crypto"]; }
cpu "thunderx2t99p1" {
    architecture = "aarch64";
    inherits = ["armv8.1-a", "ext-thunderx2t99p1", "cost-thunderx2t99"];
}
cpu "vulcan" { architecture = "aarch64"; inherits = ["thunderx2t99p1", "cost-thunderx2t99"]; }
cpu "ext-thunderx2t99" { architecture = "aarch64"; features = ["crypto"]; }
cpu "thunderx2t99" {
    architecture = "aarch64";
    inherits = ["armv8.1-a", "ext-thunderx2t99", "pipeline-thunderx2t99", "cost-thunderx2t99"];
}
cpu "ext-thunderx3t110" { architecture = "aarch64"; features = ["crypto"]; }
cpu "thunderx3t110" {
    architecture = "aarch64";
    inherits = ["armv8.3-a", "ext-thunderx3t110", "pipeline-thunderx3t110", "cost-thunderx2t99"];
}
cpu "ext-octeontx2" {
    architecture = "aarch64";
    features = ["crypto", "profile"];
}
cpu "octeontx2" {
    architecture = "aarch64";
    inherits = ["armv8.2-a", "ext-octeontx2", "cost-cortex-a57"];
}
cpu "octeontx2t98" { architecture = "aarch64"; inherits = ["octeontx2", "cost-cortex-a57"]; }
cpu "octeontx2t96" { architecture = "aarch64"; inherits = ["octeontx2", "cost-cortex-a57"]; }
cpu "octeontx2t93" { architecture = "aarch64"; inherits = ["octeontx2t96", "cost-cortex-a57"]; }
cpu "octeontx2f95" { architecture = "aarch64"; inherits = ["octeontx2", "cost-cortex-a57"]; }
cpu "octeontx2f95n" { architecture = "aarch64"; inherits = ["octeontx2", "cost-cortex-a57"]; }
cpu "octeontx2f95mm" { architecture = "aarch64"; inherits = ["octeontx2", "cost-cortex-a57"]; }

# Qualcomm.
cpu "ext-falkor" {
    architecture = "aarch64";
    features = ["rdma", "crc", "crypto"];
}
cpu "falkor" {
    architecture = "aarch64";
    inherits = ["armv8-a", "ext-falkor", "pipeline-falkor", "cost-falkor"];
}
cpu "qdf24xx" { architecture = "aarch64"; inherits = ["falkor", "cost-falkor"]; }
cpu "ext-saphira" { architecture = "aarch64"; features = ["armv8.4-a"]; }
cpu "saphira" {
    architecture = "aarch64";
    inherits = ["falkor", "ext-saphira", "cost-saphira"];
}
cpu "ext-kryo" { architecture = "aarch64"; features = ["crc", "crypto"]; }
cpu "kryo" {
    architecture = "aarch64";
    inherits = ["armv8-a", "ext-kryo", "pipeline-kryo"];
}
cpu "ext-oryon-1" {
    architecture = "aarch64";
    features = ["sm4", "crypto", "sha3"];
}
cpu "oryon-1" {
    architecture = "aarch64";
    inherits = ["armv8.6-a", "ext-oryon-1", "pipeline-oryon", "cost-cortex-a57"];
}

# Samsung.
cpu "ext-exynos-m1" { architecture = "aarch64"; features = ["crc", "crypto"]; }
cpu "exynos-m1" {
    architecture = "aarch64";
    inherits = ["armv8-a", "ext-exynos-m1", "cost-exynos-m1"];
}
cpu "ext-exynos-m3" { architecture = "aarch64"; features = ["crc", "crypto"]; }
cpu "exynos-m3" {
    architecture = "aarch64";
    inherits = ["armv8-a", "ext-exynos-m3", "pipeline-exynos-m3"];
}
cpu "ext-exynos-m4" {
    architecture = "aarch64";
    features = ["dotprod", "crypto", "fp16"];
}
cpu "exynos-m4" {
    architecture = "aarch64";
    inherits = ["armv8.2-a", "ext-exynos-m4", "pipeline-exynos-m4"];
}
cpu "ext-exynos-m5" {
    architecture = "aarch64";
    features = ["dotprod", "crypto", "fp16"];
}
cpu "exynos-m5" {
    architecture = "aarch64";
    inherits = ["armv8.2-a", "ext-exynos-m5", "pipeline-exynos-m5"];
}

# Fujitsu.
cpu "ext-a64fx" { architecture = "aarch64"; features = ["sve"]; }
cpu "a64fx" {
    architecture = "aarch64";
    inherits = ["armv8.2-a", "ext-a64fx", "pipeline-a64fx", "cost-a64fx"];
}
cpu "ext-fujitsu-monaka" {
    architecture = "aarch64";
    features = ["armv9.3-a", "rng", "crypto", "sve2-aes", "sve2-bitperm",
                "sve2-sha3", "sve2-sm4", "ls64", "fp8fma", "faminmax",
                "fp8dot4", "fp8dot2", "lut"];
}
cpu "fujitsu-monaka" {
    architecture = "aarch64";
    inherits = ["armv8.2-a", "ext-a64fx", "ext-fujitsu-monaka", "cost-cortex-a78"];
    issue_width = 6;
}

# HiSilicon.
cpu "ext-tsv110" { architecture = "aarch64"; features = ["crypto", "fp16"]; }
cpu "tsv110" {
    architecture = "aarch64";
    inherits = ["armv8.2-a", "ext-tsv110", "pipeline-tsv110", "cost-tsv110"];
}
cpu "ext-hip12" {
    architecture = "aarch64";
    features = ["rng", "crypto", "rcpc3", "sve2-aes", "sve2-bitperm",
                "sve2-sha3", "sve2-sm4", "profile", "ls64"];
}
cpu "hip12" {
    architecture = "aarch64";
    inherits = ["armv8.7-a", "ext-hip12", "pipeline-hip12", "cost-hip12"];
}

# NVIDIA.
cpu "ext-carmel" { architecture = "aarch64"; features = ["crypto", "fp16"]; }
cpu "carmel" {
    architecture = "aarch64";
    inherits = ["armv8.2-a", "ext-carmel"];
}
cpu "ext-olympus" {
    architecture = "aarch64";
    features = ["rng", "crypto", "sve2-aes", "sve2-bitperm", "sve2-sha3",
                "sve2-sm4", "memtag", "profile", "ls64", "fp8fma", "faminmax",
                "fp8dot4", "fp8dot2", "lut"];
}
cpu "olympus" {
    architecture = "aarch64";
    inherits = ["armv9.2-a", "ext-olympus", "pipeline-olympus", "cost-cortex-a78"];
}
cpu "rigel" { architecture = "aarch64"; inherits = "olympus"; }

# Phytium.
cpu "ext-phecda" { architecture = "aarch64"; features = ["crc", "crypto"]; }
cpu "phecda" {
    architecture = "aarch64";
    inherits = ["armv8-a", "ext-phecda", "cost-falkor"];
}

# GCC's big.LITTLE pairs, tuned for their big core.
cpu "cortex-a57.cortex-a53" {
    architecture = "aarch64";
    in_order = true;
    inherits = "cortex-a57";
}
cpu "cortex-a72.cortex-a53" {
    architecture = "aarch64";
    in_order = true;
    inherits = "cortex-a72";
}
cpu "cortex-a73.cortex-a35" {
    architecture = "aarch64";
    in_order = true;
    inherits = ["cortex-a73", "cost-cortex-a57"];
}
cpu "cortex-a73.cortex-a53" {
    architecture = "aarch64";
    in_order = true;
    inherits = ["cortex-a73", "cost-cortex-a57"];
}
cpu "cortex-a75.cortex-a55" {
    architecture = "aarch64";
    in_order = true;
    inherits = ["cortex-a75", "cost-cortex-a75"];
}
cpu "cortex-a76.cortex-a55" {
    architecture = "aarch64";
    in_order = true;
    inherits = ["cortex-a76", "cost-neoverse-n1"];
}

# Generic CPUs.
# Use the measured dual-issue costs for local scheduling. Keep the
# three-wide pipeline for tuning, including loop address dependencies.
cpu "generic" {
    architecture = "aarch64";
    in_order = true;
    # Fifteen programs take 0.989 of the time on the Cortex-A57 with aligned
    # entries, 1.004 on the A53.
    function_alignment = 16;
    inherits = ["armv8-a", "cost-cortex-a53", "cost-cross-a53"];
    # A57 scalar integer costs and A53 SIMD and FP costs except FDIV.
    # On A57 a packed divide occupies the divider for as long as
    # the individual lanes together. Charge that interval so that
    # packing must also save work outside the divide.
    instruction "fdiv/s" { latency = 18; issue = 8; }
    instruction "fdiv/2s" { latency = 18; issue = 16; }
    instruction "fdiv/4s" { latency = 32; issue = 32; }
    instruction "fdiv" { latency = 32; issue = 30; }
    instruction "fdiv/2d" { latency = 60; issue = 60; }
    instruction "mul" { latency = 5; }
    instruction "madd" { latency = 5; }
    instruction "msub" { latency = 5; }
    instruction "sdiv" { latency = 36; }
    instruction "udiv" { latency = 36; }
    instruction "lsl" { latency = 1; }
    instruction "lsr" { latency = 1; }
    instruction "asr" { latency = 1; }
    instruction "ror" { latency = 1; }
    instruction "sxtb" { latency = 1; }
    instruction "sxth" { latency = 1; }
    instruction "sxtw" { latency = 1; }
    instruction "uxtb" { latency = 1; }
    instruction "uxth" { latency = 1; }
    instruction "ubfx" { latency = 1; }
    instruction "sbfx" { latency = 1; }
    # Midpoint of the small and large cores, rounded up.
    instruction "sshl" { latency = 2; issue = 2; }
    instruction "ushl" { latency = 2; issue = 2; }
    instruction "ld2/d" { issue = 2; }
    instruction "ld3/d" { issue = 3; }
    instruction "ld4/d" { issue = 4; }
    instruction "st2/d" { issue = 2; }
    instruction "st3/d" { issue = 3; }
    instruction "st4/d" { issue = 4; }
    instruction "ld2/q" { issue = 3; }
    instruction "ld3/q" { issue = 5; }
    instruction "ld4/q" { issue = 7; }
    instruction "st2/q" { issue = 3; }
    instruction "st3/q" { issue = 5; }
    instruction "st4/q" { issue = 7; }
    instruction "ld2/2d" { issue = 3; }
    instruction "ld3/2d" { issue = 5; }
    instruction "ld4/2d" { issue = 6; }
    instruction "st2/2d" { issue = 3; }
    instruction "st3/2d" { issue = 5; }
    instruction "st4/2d" { issue = 6; }
    instruction "ldp/d" { issue = 2; }
    instruction "ldp/q" { issue = 3; }
    instruction "stp/d" { issue = 2; }
    instruction "stp/q" { issue = 3; }
    per_site_indirect_prediction = true;
    switch_dispatch_cost = 10;
    switch_dispatch_growth = 1536;
}
cpu "generic-armv8-a" {
    architecture = "aarch64";
    inherits = ["armv8-a", "cost-neoverse-n1"];
    per_site_indirect_prediction = true;
}
cpu "generic-armv9-a" {
    architecture = "aarch64";
    inherits = ["armv9-a", "cost-cortex-a78"];
    per_site_indirect_prediction = true;
}

# The ELF initializer tables. glibc and newlib, which libnx uses, call the
# entries as C functions; a function without parameters or result has the
# same contract under x and aapcs64, so startup code may call it with either.
init_table "aarch64-elf-init" {
    section = ".init_array";
    priority_section = ".init_array.";
    abi = "aapcs64";
}

init_table "aarch64-elf-fini" {
    section = ".fini_array";
    priority_section = ".fini_array.";
    abi = "aapcs64";
}

# An LDP of Q registers brings in two full vectors. Allow two such
# pairs in a speed loop that interleaves independent vector operations.

# AArch64 GNU/Linux. C interfaces select aapcs64 explicitly.
profile "aarch64-linux" {
    minimum_protection_unit = 4096;
    default_for = ["aarch64-*-linux*", "aarch64-linux*"];
    target = "aarch64-unknown-linux-gnu";
    abi = "x";
    mangling = "cross";
    constructors = "aarch64-elf-init";
    destructors = "aarch64-elf-fini";
    m.risc-cisc-balance = 0;
    f.unroll-factor = 6;
    f.vector-interleave = 4;
}

abi "aapcs64_darwin" {
    inherits = "aapcs64";
    aliases = ["darwinpcs", "apple"];
    reserved_registers = ["x18"];
    natural_alignment_limit = 16;
    vector_alignment_limit = 16;
    type.char = "i8";
    type.short = "i16";
    type.int = "i32";
    type.long = "i64";
    type.long_long = "i64";
    type.size_t = "u64";
    type.ptrdiff_t = "i64";
    type.intmax_t = "i64";
    type.wchar_t = "i32";
    type.wint_t = "i32";
    type.float = "f32";
    type.double = "f64";
    type.long_double = "f64";

    stack_slot_bytes = 1;
    promote_stack = false;
    variadic_stack_slot_bytes = 8;

    # Small vector arguments use a core register. Standalone results
    # occupy the low 64 bits of v0 with evenly spaced lanes.
    rule "small-vector-argument" {
        match = ["vector"];
        applies_to = ["arguments"];
        action = "direct";
        bank = "integer";
        min_bits = 1;
        max_bits = 32;
        carrier_bits = 32;
        stack_alignment = 4;
        stack_size = 4;
    }
    rule "small-vector-result" {
        match = ["vector"];
        members = "none";
        applies_to = ["results"];
        action = "direct";
        bank = "floating";
        min_bits = 1;
        max_bits = 32;
        carrier_bits = 64;
        requires_features = ["simd"];
    }

    remove variadic_save_banks;
    remove variadic_save_alignment;
    variadic_va_list_bytes = 8;
    remove variadic_state "__stack";
    remove variadic_state "__gr_top";
    remove variadic_state "__vr_top";
    remove variadic_state "__gr_offs";
    remove variadic_state "__vr_offs";
    variadic_state "va_list" {
        type = "void*";
        kind = "stack_address";
        alignment = 8;
        llvm_va_list_offset = 0;
    }

    rule "integer" {
        match = ["integer", "pointer"];
        action = "direct";
        bank = "integer";
        min_bits = 1;
        max_bits = 64;
        carrier_bits = 32;
        promotion = "type";
    }
    rule "integer-wide" {
        match = ["integer"];
        action = "split";
        bank = "integer";
        min_bits = 65;
        max_bits = 128;
        unit_bits = 64;
        carrier_bits = 64;
    }
    # C lowers an ordinary small record to one or two whole words
    # before packing the arguments. Preserve double-word alignment.
    rule "composite-aligned" {
        after = "homogeneous";
        match = ["aggregate", "array"];
        action = "coerce";
        bank = "integer";
        min_alignment = 16;
        min_bits = 1;
        max_bits = 128;
        unit_bits = 64;
        carrier_bits = 64;
        stack_alignment = 16;
    }
    rule "composite" {
        match = ["aggregate", "array", "vector"];
        action = "coerce";
        bank = "integer";
        min_bits = 1;
        max_bits = 64;
        unit_bits = 64;
        carrier_bits = 64;
        stack_alignment = 8;
        stack_size = 8;
    }
    rule "composite-pair" {
        before = "composite-reference";
        match = ["aggregate", "array", "vector"];
        action = "coerce";
        bank = "integer";
        min_bits = 65;
        max_bits = 128;
        unit_bits = 64;
        carrier_bits = 64;
        stack_alignment = 8;
        stack_size = 16;
    }
}

init_table "aarch64-darwin-init" {
    section = "__DATA,__mod_init_func,mod_init_funcs";
    abi = "aapcs64_darwin";
}

init_table "aarch64-darwin-fini" {
    section = "__DATA,__mod_term_func,mod_term_funcs";
    abi = "aapcs64_darwin";
}

profile "aarch64-darwin" {
    inherits = "aarch64-linux";
    default_for = [
        "aarch64-apple-*", "aarch64-*-darwin*", "aarch64-*-macos*", "aarch64-macos*",
        "arm64-apple-*", "arm64-*-darwin*", "arm64-*-macos*", "arm64-macos*"
    ];
    target = "aarch64-apple-darwin";
    reserved_registers = ["x18"];
    minimum_protection_unit = 16384;
    m.red-zone = true;
    m.stack-probe-interval = "16384";
    f.elide-noreturn-saves = false;
    f.pie = true;
    f.omit-frame-pointer = false;
    constructors = "aarch64-darwin-init";
    destructors = "aarch64-darwin-fini";
}

# Bare-metal AArch64 ELF.
profile "aarch64-elf" {
    inherits = "aarch64-linux";
    remove minimum_protection_unit;
    default_for = ["aarch64-*"];
    target = "aarch64-none-elf";
}

# Nintendo Switch homebrew: devkitA64's -march=armv8-a+crc+crypto and
# -mtune=cortex-a57 for the Tegra X1's Cortex-A57, and position-independent
# executables. Whether Horizon reserves x18, and where code finds the
# thread pointer, are not settled: the profile reserves x18 until then and
# describes no thread-local storage model.
profile "switch" {
    inherits = "aarch64-elf";
    minimum_protection_unit = 4096;
    default_for = [];
    reserved_registers = ["x18"];
    tls_models = [];
    f.pie = true;
    m.arch = "armv8-a+crc+crypto";
    m.tune = "cortex-a57";
}

abi "linux-start" {
    architecture = "aarch64";
    address_bits = 64;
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
