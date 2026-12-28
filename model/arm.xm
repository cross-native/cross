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
        match = ["aggregate", "array"];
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
        requires_features = ["v6k", "vfpv2"];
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
        requires_features = ["v6k", "vfpv2"];
        variadic_functions = false;
    }
    rule "single" {
        match = ["floating"];
        min_bits = 32;
        max_bits = 32;
        bank = "single";
        action = "direct";
        variadic_functions = false;
        requires_features = ["v6k", "vfpv2"];
    }
    rule "double" {
        match = ["floating"];
        min_bits = 64;
        max_bits = 64;
        bank = "double";
        action = "direct";
        variadic_functions = false;
        requires_features = ["v6k", "vfpv2"];
    }
    rule "homogeneous" {
        match = ["aggregate", "array"];
        action = "flatten";
        uniform_members = true;
        variadic_functions = false;
        requires_features = ["v6k", "vfpv2"];
        max_members = 4;
        member_banks = ["single", "double"];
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
    schedule = ["alu=1", "load=3", "multiply=5", "branch-penalty=3", "multiple-setup=3"];
}
cpu "armv5t" { architecture = "arm"; inherits = "generic"; features = ["a32", "v5t"]; }
cpu "armv5te" {
    architecture = "arm";
    inherits = "generic";
    features = ["a32", "v5te"];
    schedule = ["alu=1", "load=2", "multiply=3", "branch-penalty=3", "multiple-setup=2"];
}
cpu "arm946e-s" { architecture = "arm"; inherits = "armv5te"; }
cpu "arm926ej-s" {
    architecture = "arm";
    inherits = "armv5te";
    instruction "mul" { latency = 3; }
    instruction "mla" { latency = 3; }
}
cpu "arm9e" { architecture = "arm"; inherits = "armv5te"; }
cpu "armv6" { architecture = "arm"; inherits = "armv5te"; features = ["a32", "v6"]; }
cpu "armv6t2" { architecture = "arm"; inherits = "armv6"; features = ["a32", "v6t2"]; }
cpu "armv6k" {
    architecture = "arm";
    inherits = "armv6";
    features = ["a32", "v6k"];
    schedule = ["alu=1", "load=3", "multiply=3", "branch-penalty=6", "multiple-setup=1"];
}
cpu "arm11mpcore" { architecture = "arm"; inherits = "armv6k"; features = ["a32", "v6k", "vfpv2"]; }
cpu "arm1176jzf-s" {
    architecture = "arm";
    inherits = "armv6k";
    features = ["a32", "v6k", "vfpv2", "sec"];
    schedule = ["alu=1", "load=3", "multiply=4", "branch-penalty=6", "multiple-setup=1"];
    instruction "mul" { latency = 4; }
    instruction "mla" { latency = 4; }
    instruction "umull" { latency = 5; }
    instruction "smull" { latency = 5; }
}
cpu "mpcore" { architecture = "arm"; inherits = "arm11mpcore"; }
cpu "armv7-a" {
    architecture = "arm";
    inherits = "armv6k";
    features = ["a32", "v7-a"];
}
cpu "cortex-a9" {
    architecture = "arm";
    inherits = "armv7-a";
    features = ["a32", "v7-a", "vfpv3-d16", "mp", "sec"];
    issue_width = 2;
    schedule = ["alu=1", "load=3", "multiply=3", "branch-penalty=8", "multiple-setup=1"];
}

# Advanced SIMD is optional on the A9. Preserve the base CPU's D16
# configuration unless the extension is requested.
cpu "cortex-a9-neon" {
    architecture = "arm";
    inherits = "cortex-a9";
    features = ["neon"];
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
}
cpu "cortex-a8" {
    architecture = "arm";
    inherits = "armv7-a";
    features = ["a32", "v7-a", "vfpv3-d16", "sec"];
    issue_width = 2;
    schedule = ["alu=1", "load=3", "multiply=5", "branch-penalty=13", "multiple-setup=1"];
    instruction "mul" { latency = 5; }
    instruction "mla" { latency = 5; }
    instruction "umull" { latency = 5; }
    instruction "smull" { latency = 5; }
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
